// SPDX-License-Identifier: MIT
#include "extract/client/Mpq.h"

#include <cm/bytes/Reader.h>
#include <cm/paths/Paths.h>

#include <bzlib.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <fstream>
#include <mutex>
#include <utility>

namespace cm::extract
{

namespace mpq_crypt
{

namespace
{

// Five tables of 256 words (a kind of hash each, the fifth for the cipher), drawn from a fixed seed.
consteval std::array<std::uint32_t, 0x500> make_table()
{
    std::array<std::uint32_t, 0x500> table{};
    std::uint32_t seed = 0x00100001;
    auto const draw = [&seed] {
        seed = (seed * 125 + 3) % 0x2AAAAB;
        return seed & 0xFFFF;
    };
    for (std::uint32_t i = 0; i < 0x100; ++i)
        for (std::uint32_t t = 0; t < 5; ++t)
        {
            auto const high = draw() << 16;
            table[t * 0x100 + i] = high | draw();
        }
    return table;
}

constexpr auto table = make_table();

std::uint32_t load(std::uint8_t const* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
           static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}

void store(std::uint8_t* p, std::uint32_t value) noexcept
{
    for (int b = 0; b < 4; ++b)
        p[b] = static_cast<std::uint8_t>(value >> (8 * b));
}

template <bool encrypting>
void cipher(std::span<std::uint8_t> data, std::uint32_t key) noexcept
{
    std::uint32_t seed = 0xEEEEEEEE;
    for (std::size_t at = 0; at + 4 <= data.size(); at += 4)
    {
        seed += table[0x400 + (key & 0xFF)];
        auto const in = load(data.data() + at);
        auto const out = in ^ (key + seed);
        key = ((~key << 21) + 0x11111111) | (key >> 11);
        seed = (encrypting ? in : out) + seed + (seed << 5) + 3;
        store(data.data() + at, out);
    }
}

} // namespace

std::uint32_t hash(std::string_view name, Hash kind) noexcept
{
    std::uint32_t a = 0x7FED7FED;
    std::uint32_t b = 0xEEEEEEEE;
    for (char const c : name)
    {
        std::uint32_t u = static_cast<std::uint8_t>(c);
        if (u >= 'a' && u <= 'z')
            u -= 'a' - 'A';
        if (u == '/')
            u = '\\';
        a = table[static_cast<std::uint32_t>(kind) * 0x100 + u] ^ (a + b);
        b = u + a + b + (b << 5) + 3;
    }
    return a;
}

void decrypt(std::span<std::uint8_t> data, std::uint32_t key) noexcept
{
    cipher<false>(data, key);
}

void encrypt(std::span<std::uint8_t> data, std::uint32_t key) noexcept
{
    cipher<true>(data, key);
}

} // namespace mpq_crypt

namespace
{

using mpq_crypt::Hash;

constexpr std::uint32_t magic = 0x1A51504D; // "MPQ\x1A"
constexpr std::size_t header_v2 = 44;
constexpr std::uint32_t slot_empty = 0xFFFFFFFF; // never used: ends a search
constexpr std::uint8_t codec_zlib = 0x02;
constexpr std::uint8_t codec_bzip2 = 0x10;

struct Slot
{
    std::uint32_t name_a = 0;
    std::uint32_t name_b = 0;
    std::uint32_t language = 0; // and the platform: 0, the neutral ones
    std::uint32_t block = 0;
};

struct Block
{
    std::uint64_t at = 0;
    std::uint32_t stored = 0;
    std::uint32_t size = 0;
    std::uint32_t flags = 0;
};

// `out` exactly filled, or an error.
cm::expected<void, std::string> inflate_into(std::span<const std::uint8_t> in, std::span<std::uint8_t> out)
{
    if (in.empty())
        return cm::unexpected(std::string{"an empty compressed sector"});
    auto const codec = in[0];
    in = in.subspan(1);
    if (codec == codec_bzip2)
    {
        auto size = static_cast<unsigned>(out.size());
        auto const done = BZ2_bzBuffToBuffDecompress(reinterpret_cast<char*>(out.data()), &size,
            const_cast<char*>(reinterpret_cast<char const*>(in.data())), static_cast<unsigned>(in.size()), 0, 0); // it does not write in it
        if (done != BZ_OK || size != out.size())
            return cm::unexpected(std::string{"a damaged compressed sector"});
        return {};
    }
    if (codec != codec_zlib)
        return cm::unexpected(std::format("compressed in a way we do not read ({:#04x}; zlib and bzip2 only)", codec));
    z_stream z{};
    z.next_in = const_cast<Bytef*>(in.data()); // zlib does not write in it
    z.avail_in = static_cast<uInt>(in.size());
    z.next_out = out.data();
    z.avail_out = static_cast<uInt>(out.size());
    if (inflateInit(&z) != Z_OK)
        return cm::unexpected(std::string{"zlib does not start"});
    // To the end of the stream, where its checksum is: a sector may be damaged and still have its size.
    auto const done = inflate(&z, Z_FINISH);
    auto const left = z.avail_out;
    inflateEnd(&z);
    if (done != Z_STREAM_END || left != 0)
        return cm::unexpected(std::string{"a damaged compressed sector"});
    return {};
}

} // namespace

struct Mpq::Impl
{
    // The file, or its bytes. A file is read by one thread at a time; what costs, the decompression, is not held.
    mutable std::mutex mutex;
    mutable std::ifstream file;
    Bytes memory;
    std::uint64_t size = 0;

    std::uint32_t sector = 0;
    Bytes tables;
    std::vector<Slot> slots;
    std::vector<Block> blocks;

    cm::expected<Bytes, std::string> bytes(std::uint64_t at, std::uint64_t count) const
    {
        if (at > size || count > size - at)
            return cm::unexpected(std::format("{} bytes at {} are past its end ({})", count, at, size));
        if (!file.is_open())
            return Bytes(memory.begin() + static_cast<std::ptrdiff_t>(at),
                         memory.begin() + static_cast<std::ptrdiff_t>(at + count));
        Bytes out(static_cast<std::size_t>(count));
        std::scoped_lock const lock{mutex};
        file.clear();
        file.seekg(static_cast<std::streamoff>(at));
        if (!file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(count)))
            return cm::unexpected(std::format("cannot read {} bytes at {}", count, at));
        return out;
    }

    cm::expected<void, std::string> load();
    cm::expected<void, std::string> sectors(Block const& b, std::uint32_t key, Bytes& raw, Bytes& out) const;
};

cm::expected<void, std::string> Mpq::Impl::load()
{
    auto header = bytes(0, std::min<std::uint64_t>(size, header_v2));
    if (!header)
        return cm::unexpected(header.error());
    bytes::Reader r{*header};
    auto const found = r.u32();
    r.skip(8); // the header's and the archive's sizes: not to be trusted, not needed
    auto const format = r.u16();
    auto const shift = r.u16();
    std::uint64_t slots_at = r.u32();
    std::uint64_t blocks_at = r.u32();
    auto const slot_count = r.u32();
    auto const block_count = r.u32();
    if (!r.ok() || found != magic)
        return cm::unexpected(std::string{"not an MPQ archive"});
    if (format > 1)
        return cm::unexpected(std::format("MPQ version {}, the three clients have 1 and 2", format + 1));
    std::uint64_t high_at = 0;
    if (format == 1)
    {
        high_at = r.u64();
        slots_at |= std::uint64_t{r.u16()} << 32;
        blocks_at |= std::uint64_t{r.u16()} << 32;
        if (!r.ok())
            return cm::unexpected(std::string{"its header is truncated"});
    }
    if (shift > 15 || slot_count == 0 || !std::has_single_bit(slot_count))
        return cm::unexpected(std::string{"its header is damaged"});
    sector = 512U << shift;

    // bytes() bounds each table by the file's size before any memory is taken.
    auto raw_slots = bytes(slots_at, std::uint64_t{slot_count} * 16);
    if (!raw_slots)
        return cm::unexpected("its table of names: " + raw_slots.error());
    auto raw_blocks = bytes(blocks_at, std::uint64_t{block_count} * 16);
    if (!raw_blocks)
        return cm::unexpected("its table of files: " + raw_blocks.error());
    Bytes raw_high;
    if (high_at != 0)
    {
        auto read = bytes(high_at, std::uint64_t{block_count} * 2);
        if (!read)
            return cm::unexpected("its table of places: " + read.error());
        raw_high = std::move(*read);
    }
    tables = std::move(*header);
    for (auto const* part : {&*raw_slots, &*raw_blocks, &raw_high})
        tables.insert(tables.end(), part->begin(), part->end());

    mpq_crypt::decrypt(*raw_slots, mpq_crypt::hash("(hash table)", Hash::key));
    mpq_crypt::decrypt(*raw_blocks, mpq_crypt::hash("(block table)", Hash::key));
    bytes::Reader names{*raw_slots};
    slots.resize(slot_count);
    for (auto& s : slots)
        s = {names.u32(), names.u32(), names.u32(), names.u32()};
    bytes::Reader files{*raw_blocks};
    bytes::Reader high{raw_high};
    blocks.resize(block_count);
    for (auto& b : blocks)
    {
        b = {files.u32(), files.u32(), files.u32(), files.u32()};
        if (high_at != 0)
            b.at |= std::uint64_t{high.u16()} << 32;
    }
    return {};
}

Mpq::Mpq(std::unique_ptr<Impl> impl) noexcept : m_impl{std::move(impl)} {}
Mpq::~Mpq() = default;
Mpq::Mpq(Mpq&&) noexcept = default;
Mpq& Mpq::operator=(Mpq&&) noexcept = default;

cm::expected<Mpq, std::string> Mpq::open(std::filesystem::path const& path)
{
    auto impl = std::make_unique<Impl>();
    std::error_code error;
    impl->size = std::filesystem::file_size(path, error);
    if (error)
        return cm::unexpected(cm::paths::to_utf8(path) + ": " + error.message());
    impl->file.open(path, std::ios::binary);
    if (!impl->file.is_open())
        return cm::unexpected(cm::paths::to_utf8(path) + ": cannot open it");
    if (auto const loaded = impl->load(); !loaded)
        return cm::unexpected(cm::paths::to_utf8(path) + ": " + loaded.error());
    return Mpq{std::move(impl)};
}

cm::expected<Mpq, std::string> Mpq::parse(Bytes bytes)
{
    auto impl = std::make_unique<Impl>();
    impl->memory = std::move(bytes);
    impl->size = impl->memory.size();
    if (auto const loaded = impl->load(); !loaded)
        return cm::unexpected(loaded.error());
    return Mpq{std::move(impl)};
}

std::uint64_t Mpq::size() const noexcept
{
    return m_impl->size;
}

std::span<const std::uint8_t> Mpq::tables() const noexcept
{
    return m_impl->tables;
}

std::optional<std::uint32_t> Mpq::find(std::string_view name) const noexcept
{
    auto const& slots = m_impl->slots;
    auto const mask = static_cast<std::uint32_t>(slots.size()) - 1;
    auto const from = mpq_crypt::hash(name, Hash::place);
    auto const a = mpq_crypt::hash(name, Hash::name_a);
    auto const b = mpq_crypt::hash(name, Hash::name_b);
    std::optional<std::uint32_t> other;
    for (std::uint32_t i = 0; i <= mask; ++i)
    {
        auto const& s = slots[(from + i) & mask];
        if (s.block == slot_empty)
            break;
        // A freed slot has no block of the table either: passed over.
        if (s.name_a != a || s.name_b != b || s.block >= m_impl->blocks.size())
            continue;
        if (s.language == 0)
            return s.block;
        if (!other)
            other = s.block;
    }
    return other;
}

bool Mpq::deleted(std::uint32_t block) const noexcept
{
    return block < m_impl->blocks.size() && (m_impl->blocks[block].flags & mpq_flag::deleted) != 0;
}

cm::expected<Bytes, std::string> Mpq::read(std::uint32_t block, std::string_view name) const
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(std::string{name} + ": " + what); };
    if (block >= m_impl->blocks.size())
        return fail("no such file");
    auto const& b = m_impl->blocks[block];
    if ((b.flags & mpq_flag::exists) == 0 || (b.flags & mpq_flag::deleted) != 0)
        return fail("no such file");
    if ((b.flags & (mpq_flag::patch_file | mpq_flag::imploded)) != 0)
        return fail("stored in a way the three clients' data files are not");
    if (b.size > max_file)
        return fail(std::format("{} bytes, more than we read ({})", b.size, max_file));
    if (b.size == 0)
        return Bytes{};
    bool const encrypted = (b.flags & mpq_flag::encrypted) != 0;
    bool const compressed = (b.flags & mpq_flag::compressed) != 0;
    bool const single = (b.flags & mpq_flag::single_unit) != 0;
    // Never stored much larger than it is: a sector is compressed only when it gains (and the tables of 512 bytes'
    // sectors take 8 for each).
    if ((compressed || single) && b.stored > std::uint64_t{b.size} + b.size / 32 + 65536)
        return fail("its stored size is damaged");
    std::uint32_t key = 0;
    if (encrypted)
    {
        key = mpq_crypt::hash(name.substr(name.find_last_of("\\/") + 1), Hash::key);
        if ((b.flags & mpq_flag::fixed_key) != 0)
            key = (key + static_cast<std::uint32_t>(b.at)) ^ b.size;
    }
    auto raw = m_impl->bytes(b.at, compressed || single ? b.stored : b.size);
    if (!raw)
        return fail(raw.error());
    // A compressed file is never this much larger than what is stored (zlib: 1032 at most; bzip2 may gain more, on what is
    // all the same, but no file of a client comes near this): no memory for a size that is a lie.
    if (compressed && b.size / 8192 > raw->size())
        return fail("its size is damaged");
    Bytes out(b.size);
    cm::expected<void, std::string> done;
    if (single)
    {
        if (encrypted)
            mpq_crypt::decrypt(*raw, key);
        if (compressed && raw->size() < out.size())
            done = inflate_into(*raw, out);
        else if (raw->size() < out.size())
            done = cm::unexpected(std::string{"truncated"});
        else
            std::copy_n(raw->begin(), out.size(), out.begin());
    }
    else if (compressed)
        done = m_impl->sectors(b, key, *raw, out);
    else
    {
        for (std::size_t at = 0, i = 0; encrypted && at < raw->size(); at += m_impl->sector, ++i)
            mpq_crypt::decrypt(std::span{*raw}.subspan(at, std::min<std::size_t>(m_impl->sector, raw->size() - at)),
                               key + static_cast<std::uint32_t>(i));
        out = std::move(*raw);
    }
    if (!done)
        return fail(done.error());
    return out;
}

// A table of where each sector starts, and the last ends; then the sectors, one compressed only when it gains.
cm::expected<void, std::string> Mpq::Impl::sectors(Block const& b, std::uint32_t key, Bytes& raw, Bytes& out) const
{
    bool const encrypted = (b.flags & mpq_flag::encrypted) != 0;
    auto const count = (std::size_t{b.size} + sector - 1) / sector;
    auto const table_size = (count + 1 + ((b.flags & mpq_flag::sector_crc) != 0 ? 1 : 0)) * 4;
    if (raw.size() < table_size)
        return cm::unexpected(std::string{"its table of sectors is truncated"});
    if (encrypted)
        mpq_crypt::decrypt(std::span{raw}.first(table_size), key - 1);
    bytes::Reader starts{std::span<const std::uint8_t>{raw}.first(table_size)};
    std::size_t from = starts.u32();
    for (std::size_t i = 0; i < count; ++i)
    {
        std::size_t const to = starts.u32();
        auto const target = std::span{out}.subspan(i * sector, std::min<std::size_t>(sector, out.size() - i * sector));
        if (from < table_size || to < from || to > raw.size() || to - from > target.size())
            return cm::unexpected(std::string{"its table of sectors is damaged"});
        auto const in = std::span{raw}.subspan(from, to - from);
        if (encrypted)
            mpq_crypt::decrypt(in, key + static_cast<std::uint32_t>(i));
        if (in.size() == target.size())
            std::ranges::copy(in, target.begin());
        else if (auto const done = inflate_into(in, target); !done)
            return done;
        from = to;
    }
    return {};
}

std::vector<std::string> Mpq::names() const
{
    std::vector<std::string> out;
    auto const block = find("(listfile)");
    auto const list = block ? read(*block, "(listfile)") : cm::unexpected(std::string{});
    if (!list)
        return out;
    std::string line;
    auto const end_line = [&] {
        if (!line.empty())
            out.push_back(std::exchange(line, {}));
    };
    for (auto const c : *list)
        if (c == '\r' || c == '\n' || c == ';')
            end_line();
        else
            line.push_back(static_cast<char>(c));
    end_line();
    return out;
}

} // namespace cm::extract
