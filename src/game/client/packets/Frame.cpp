// SPDX-License-Identifier: MIT
#include "game/client/packets/Frame.h"

namespace cm::client
{

namespace
{

constexpr std::size_t max_large_size = 0x7FFFFF; // three bytes, the high bit marking the form
constexpr std::size_t compact_after = std::size_t{64} * 1024; // consumed bytes kept before the buffer is compacted

} // namespace

void Decoder::feed(std::span<const std::uint8_t> bytes)
{
    if (m_pos > compact_after || (m_pos > 0 && m_pos == m_buffer.size()))
    {
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(m_pos));
        m_pos = 0;
    }
    m_buffer.insert(m_buffer.end(), bytes.begin(), bytes.end());
}

cm::expected<std::optional<Packet>, std::string> Decoder::next()
{
    auto view = next_view();
    if (!view)
        return cm::unexpected(std::move(view.error()));
    auto const& found = *view;
    if (!found)
        return std::nullopt;
    Packet packet;
    packet.opcode = found->opcode;
    packet.body.assign(found->body.begin(), found->body.end());
    return packet;
}

cm::expected<std::optional<PacketView>, std::string> Decoder::next_view()
{
    auto const available = m_buffer.size() - m_pos;
    if (available == 0)
        return std::nullopt;
    auto* const header = m_buffer.data() + m_pos;
    auto decrypt_to = [&](std::size_t count) {
        if (m_crypt && count > m_decrypted)
            m_crypt->decrypt(std::span{header + m_decrypted, count - m_decrypted});
        if (count > m_decrypted)
            m_decrypted = count;
    };
    decrypt_to(1);
    std::size_t const size_length = (header[0] & 0x80) != 0 ? 3 : 2;
    std::size_t const opcode_length = m_from == Sender::client ? 4 : 2;
    std::size_t const header_length = size_length + opcode_length;
    if (available < header_length)
    {
        decrypt_to(available);
        return std::nullopt;
    }
    decrypt_to(header_length);
    std::size_t size = 0;
    if (size_length == 3)
        size = (std::size_t{header[0] & 0x7Fu} << 16) | (std::size_t{header[1]} << 8) | header[2];
    else
        size = (std::size_t{header[0]} << 8) | header[1];
    if (size < opcode_length)
        return cm::unexpected("a packet's size " + std::to_string(size) + " is below its opcode's");
    auto const body_length = size - opcode_length;
    if (body_length > m_max_body)
        return cm::unexpected("a packet of " + std::to_string(body_length) + " bytes, above the bound " +
                              std::to_string(m_max_body));
    if (available < header_length + body_length)
        return std::nullopt;
    PacketView packet;
    auto const* const opcode = header + size_length;
    packet.opcode = std::uint32_t{opcode[0]} | (std::uint32_t{opcode[1]} << 8);
    if (opcode_length == 4)
        packet.opcode |= (std::uint32_t{opcode[2]} << 16) | (std::uint32_t{opcode[3]} << 24);
    packet.body = std::span<const std::uint8_t>{header + header_length, body_length};
    m_pos += header_length + body_length;
    m_decrypted = 0;
    return packet;
}

namespace
{

cm::expected<std::vector<std::uint8_t>, std::string> packet_of(Opcode opcode, std::span<const std::uint8_t> body,
                                                               HeaderCrypt* crypt, std::size_t opcode_length)
{
    auto const number = wire(opcode);
    if (!number)
        return cm::unexpected(std::string{to_string(opcode)} + " is not in this version");
    auto const size = body.size() + opcode_length;
    // The header apart (three size bytes and four opcode bytes at most), then the packet in one piece. Not byte by
    // byte into a reserved vector: GCC 14 at -O3 sees a false -Wfree-nonheap-object there (GCC bug 115180).
    std::array<std::uint8_t, 7> header{};
    std::size_t length = 0;
    if (size > 0x7FFF)
    {
        if (size > max_large_size)
            return cm::unexpected(std::string{to_string(opcode)} + ": " + std::to_string(body.size()) +
                                  " bytes, too large for a header");
        header[length++] = static_cast<std::uint8_t>(0x80 | (size >> 16));
    }
    header[length++] = static_cast<std::uint8_t>(size >> 8);
    header[length++] = static_cast<std::uint8_t>(size);
    for (std::size_t i = 0; i < opcode_length; ++i)
        header[length++] = static_cast<std::uint8_t>(std::uint32_t{*number} >> (8 * i));
    auto const head = std::span{header}.first(length);
    if (crypt)
        crypt->encrypt(head);
    std::vector<std::uint8_t> out;
    out.reserve(head.size() + body.size());
    out.insert(out.end(), head.begin(), head.end());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

} // namespace

cm::expected<std::vector<std::uint8_t>, std::string> server_packet(Opcode opcode, std::span<const std::uint8_t> body,
                                                                   HeaderCrypt* crypt)
{
    return packet_of(opcode, body, crypt, 2);
}

cm::expected<ServerHeader, std::string> server_header(Opcode opcode, std::size_t body_size, HeaderCrypt* crypt)
{
    auto const number = wire(opcode);
    if (!number)
        return cm::unexpected(std::string{to_string(opcode)} + " is not in this version");
    auto const size = body_size + 2;
    ServerHeader h;
    if (size > 0x7FFF)
    {
        if (size > max_large_size)
            return cm::unexpected(std::string{to_string(opcode)} + ": " + std::to_string(body_size) +
                                  " bytes, too large for a header");
        h.bytes[h.size++] = static_cast<std::uint8_t>(0x80 | (size >> 16));
    }
    h.bytes[h.size++] = static_cast<std::uint8_t>(size >> 8);
    h.bytes[h.size++] = static_cast<std::uint8_t>(size);
    h.bytes[h.size++] = static_cast<std::uint8_t>(*number);
    h.bytes[h.size++] = static_cast<std::uint8_t>(*number >> 8);
    if (crypt)
        crypt->encrypt(std::span{h.bytes}.first(h.size));
    return h;
}

cm::expected<std::vector<std::uint8_t>, std::string> client_packet(Opcode opcode, std::span<const std::uint8_t> body,
                                                                   HeaderCrypt* crypt)
{
    return packet_of(opcode, body, crypt, 4);
}

} // namespace cm::client
