// SPDX-License-Identifier: MIT
#include "game/client/packets/Compress.h"

#include <zlib.h>

#include <algorithm>
#include <limits>

namespace cm::client
{

namespace
{

constexpr std::size_t size_length = 4;             // the plain size, before the stream
constexpr std::size_t keep_capacity = std::size_t{256} * 1024;  // a buffer above this is given back at the next smaller packet
constexpr int official_level = 1;

} // namespace

struct UpdateCompressor::State
{
    z_stream stream{};
    bool made = false;

    ~State()
    {
        if (made)
            static_cast<void>(::deflateEnd(&stream));
    }
};

UpdateCompressor::UpdateCompressor()
    : m_state(std::make_unique<State>())
{
}

UpdateCompressor::~UpdateCompressor() = default;

cm::expected<std::span<const std::uint8_t>, std::string> UpdateCompressor::compress(std::span<const std::uint8_t> body)
{
    if (body.size() > std::numeric_limits<std::uint32_t>::max() / 2)
        return cm::unexpected("an update of " + std::to_string(body.size()) + " bytes: too large to compress");
    auto const started = std::chrono::steady_clock::now();
    auto& stream = m_state->stream;
    if (!m_state->made)
    {
        if (::deflateInit(&stream, official_level) != Z_OK)
            return cm::unexpected(std::string{"zlib: deflateInit failed"});
        m_state->made = true;
    }
    else if (::deflateReset(&stream) != Z_OK)
        return cm::unexpected(std::string{"zlib: deflateReset failed"});

    // Room for the worst case: one call always ends the stream.
    auto const needed = size_length + ::deflateBound(&stream, static_cast<uLong>(body.size()));
    if (needed > m_capacity || (m_capacity > keep_capacity && needed <= keep_capacity))
    {
        m_buffer = std::make_unique_for_overwrite<std::uint8_t[]>(needed);
        m_capacity = needed;
    }
    for (std::size_t i = 0; i < size_length; ++i)
        m_buffer[i] = static_cast<std::uint8_t>(body.size() >> (8 * i));
    stream.next_in = const_cast<Bytef*>(body.data()); // zlib only reads it
    stream.avail_in = static_cast<uInt>(body.size());
    stream.next_out = m_buffer.get() + size_length;
    stream.avail_out = static_cast<uInt>(m_capacity - size_length);
    if (::deflate(&stream, Z_FINISH) != Z_STREAM_END)
        return cm::unexpected(std::string{"zlib: deflate failed"});
    auto const size = size_length + static_cast<std::size_t>(stream.total_out);

    auto const took = std::chrono::steady_clock::now() - started;
    ++m_counters.packets;
    m_counters.bytes_in += body.size();
    m_counters.bytes_out += size;
    m_counters.time += took;
    m_counters.longest = std::max<std::chrono::nanoseconds>(m_counters.longest, took);
    return std::span<const std::uint8_t>{m_buffer.get(), size};
}

cm::expected<std::vector<std::uint8_t>, std::string> read_compressed_update(std::span<const std::uint8_t> body,
                                                                            std::size_t max_size)
{
    if (body.size() < size_length)
        return cm::unexpected(std::string{"a compressed update: too short"});
    std::size_t size = 0;
    for (std::size_t i = 0; i < size_length; ++i)
        size |= std::size_t{body[i]} << (8 * i);
    if (size == 0 || size > max_size)
        return cm::unexpected("a compressed update: a plain size of " + std::to_string(size) + " bytes");
    auto const packed = body.subspan(size_length);
    std::vector<std::uint8_t> plain(size);
    uLongf length = static_cast<uLongf>(size);
    uLong read = static_cast<uLong>(packed.size());
    if (::uncompress2(plain.data(), &length, packed.data(), &read) != Z_OK || length != size || read != packed.size())
        return cm::unexpected(std::string{"a compressed update: not one zlib stream of its size"});
    return plain;
}

} // namespace cm::client
