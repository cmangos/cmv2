// SPDX-License-Identifier: MIT
// The client's archives (MPQ, versions 1 and 2), read only and bounded: whatever the bytes, nothing is read out of the
// file, and what is asked of the memory is bounded by the file's real size and max_file. Files stored or compressed with
// zlib or bzip2, encrypted or not. Another compression (sounds, some models) is said, never guessed.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract
{

using Bytes = std::vector<std::uint8_t>;

// Names hashes and the cipher of the archives; encrypt() is for the tests' archives.
namespace mpq_crypt
{
enum class Hash : std::uint32_t
{
    place = 0,
    name_a = 1,
    name_b = 2,
    key = 3,
};
// Whatever the case; '/' as '\'.
[[nodiscard]] std::uint32_t hash(std::string_view name, Hash kind) noexcept;
// Whole little-endian u32 words in place; the bytes left over untouched.
void decrypt(std::span<std::uint8_t> data, std::uint32_t key) noexcept;
void encrypt(std::span<std::uint8_t> data, std::uint32_t key) noexcept;
} // namespace mpq_crypt

namespace mpq_flag
{
inline constexpr std::uint32_t imploded = 0x00000100;
inline constexpr std::uint32_t compressed = 0x00000200;
inline constexpr std::uint32_t encrypted = 0x00010000;
inline constexpr std::uint32_t fixed_key = 0x00020000;   // the key hangs on the place and the size
inline constexpr std::uint32_t patch_file = 0x00100000;  // a difference (later clients)
inline constexpr std::uint32_t single_unit = 0x01000000; // one piece, no table of sectors
inline constexpr std::uint32_t deleted = 0x02000000;     // hides the file in the archives below
inline constexpr std::uint32_t sector_crc = 0x04000000;
inline constexpr std::uint32_t exists = 0x80000000;
} // namespace mpq_flag

class Mpq
{
public:
    static constexpr std::uint32_t max_file = 256U << 20; // the largest we read, Spell.dbc, is under 64 MiB

    [[nodiscard]] static cm::expected<Mpq, std::string> open(std::filesystem::path const& path);
    [[nodiscard]] static cm::expected<Mpq, std::string> parse(Bytes bytes); // the same in memory
    ~Mpq();
    Mpq(Mpq&&) noexcept;
    Mpq& operator=(Mpq&&) noexcept;

    // Where a file is; none: this archive does not speak of it. The entry of the neutral language, the only ones the
    // clients seen have (the client looks for no other); without it, the first of another language, as cmangos's
    // libmpq, which does not look at the languages: a client whose archives mark their own.
    [[nodiscard]] std::optional<std::uint32_t> find(std::string_view name) const noexcept;
    // This archive says the file is no more.
    [[nodiscard]] bool deleted(std::uint32_t block) const noexcept;
    [[nodiscard]] cm::expected<Bytes, std::string> read(std::uint32_t block, std::string_view name) const;
    // The names it lists, which may lack some and have others it has not; empty without a list.
    [[nodiscard]] std::vector<std::string> names() const;

    [[nodiscard]] std::uint64_t size() const noexcept;
    // Its header and tables, as they are in the file: what tells an archive from another.
    [[nodiscard]] std::span<const std::uint8_t> tables() const noexcept;

private:
    struct Impl;
    explicit Mpq(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> m_impl;
};

} // namespace cm::extract
