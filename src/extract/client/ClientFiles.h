// SPDX-License-Identifier: MIT
// A client on the disk, opened as it opens itself: its version told by its own program (WoW.exe), its archives in the
// order it reads them (the patches first), what a patch deletes gone. Only read; nothing is ever written in it.
#pragma once

#include "extract/client/Mpq.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract
{

// The version of a program of Windows (its VS_FIXEDFILEINFO).
struct ProgramVersion
{
    std::uint16_t major = 0;
    std::uint16_t minor = 0;
    std::uint16_t patch = 0;
    std::uint16_t build = 0;
};
[[nodiscard]] std::optional<ProgramVersion> program_version(std::span<const std::uint8_t> program) noexcept;

class ClientFiles
{
public:
    struct Archive
    {
        std::string name; // "Data/enUS/patch-enUS.MPQ", as the client calls it
        Mpq mpq;
    };

    // `root`: the client's directory (WoW.exe and Data). `locale`: which of its languages ("enUS"); empty: its only one.
    // Fails, with what lacks, when it is not one of the three clients we know, or when an archive it always has is
    // missing or damaged.
    [[nodiscard]] static cm::expected<ClientFiles, std::string> open(std::filesystem::path const& root,
                                                                     std::string const& locale = {});

    [[nodiscard]] link::Expansion expansion() const noexcept { return m_expansion; }
    [[nodiscard]] std::uint32_t build() const noexcept { return m_build; }
    [[nodiscard]] std::string const& locale() const noexcept { return m_locale; } // empty: 1.12.1 has none
    [[nodiscard]] std::vector<Archive> const& archives() const noexcept { return m_archives; } // the first read first
    // The archives there that its version does not have (a private server's, another language's): not read.
    [[nodiscard]] std::vector<std::string> const& ignored() const noexcept { return m_ignored; }

    // Its directory, and where its program, its data and the archives read really are, links followed.
    [[nodiscard]] std::vector<std::filesystem::path> const& places() const noexcept { return m_places; }

    [[nodiscard]] bool has(std::string_view name) const noexcept { return find(name).has_value(); }
    // The file's bytes; an error names the file and its archive.
    [[nodiscard]] cm::expected<Bytes, std::string> read(std::string_view name) const;
    // The names its archives list that begin with `prefix` (whatever the case) and are still there; sorted, each once.
    [[nodiscard]] std::vector<std::string> names(std::string_view prefix) const;

private:
    struct Place
    {
        std::size_t archive = 0;
        std::uint32_t block = 0;
    };
    [[nodiscard]] std::optional<Place> find(std::string_view name) const noexcept;

    link::Expansion m_expansion = link::Expansion::classic;
    std::uint32_t m_build = 0;
    std::string m_locale;
    std::vector<Archive> m_archives;
    std::vector<std::string> m_ignored;
    std::vector<std::filesystem::path> m_places;
};

[[nodiscard]] std::string lower(std::string_view text); // ASCII

} // namespace cm::extract
