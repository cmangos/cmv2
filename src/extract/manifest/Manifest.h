// SPDX-License-Identifier: MIT
// What cm_extract made, for who reads it. A directory for all the versions of the game:
//
//   <root>/client.db                          the part "database", common to the versions
//   <root>/<classic|tbc|wotlk>/database.txt   its manifest, for this version
//                              icons/         "icons", with its manifest.txt
//                              worldmap/      "maps", the same
//                              terrain/       "terrain", the same
//                              objects/       "objects", the same
//
// A part has its own manifest: what it was made from, by which format of it, its files with their size and SHA-256. It is
// written last: a part without one is not whole. No dependency but the paths: a program that only reads needs nothing else.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract
{

struct PartInfo
{
    std::string_view name;    // as --only has it
    std::uint32_t format = 1; // changes when the same client would give other files, or others would be read
    std::string_view place;   // its directory, in that of the version
    bool shared = false;      // `place` is then one file, in the root, common to the versions
};

// All the parts there are; the format each has now.
namespace parts
{
inline constexpr PartInfo database{.name = "database", .format = 4, .place = "client.db", .shared = true};
inline constexpr PartInfo icons{.name = "icons", .format = 2, .place = "icons"};
inline constexpr PartInfo maps{.name = "maps", .format = 2, .place = "worldmap"};
inline constexpr PartInfo terrain{.name = "terrain", .format = 3, .place = "terrain"};
inline constexpr PartInfo objects{.name = "objects", .format = 1, .place = "objects"};
} // namespace parts

struct FileMark
{
    std::string hash; // SHA-256
    std::uint64_t size = 0;
};

struct Manifest
{
    std::string part;
    std::uint32_t format = 0;
    std::string version; // "classic", "tbc", "wotlk"
    std::uint32_t build = 0;
    std::string locale;                    // empty: a client without one
    std::string client;                    // the print of the client, of the part and of its format
    std::vector<std::string> archives;     // "<size> <name>", the first read first
    std::vector<std::string> notes;        // what lacked or was left aside
    std::map<std::string, FileMark> files; // by their path in the directory of the version, with '/'
    bool whole = false;                    // its last line is there
};

[[nodiscard]] std::filesystem::path manifest_path(std::filesystem::path const& root, link::Expansion version, PartInfo const& part);
// None: not there, or not a manifest. Lines that are cut or unknown are passed over; `whole` says if it is all there.
[[nodiscard]] std::optional<Manifest> read_manifest(std::filesystem::path const& path);
[[nodiscard]] std::string to_text(Manifest const& manifest);

// For a program about to read a part: its manifest when it is whole, of this version of the game and of the format this
// program knows; else a sentence for the user, with what to do. The files themselves are not read.
[[nodiscard]] cm::expected<Manifest, std::string> find_part(std::filesystem::path const& root, link::Expansion version,
                                                            PartInfo const& part);

// What the user types to make a part: cm_extract --client "..." --out "<root>" --only database
[[nodiscard]] std::string command_for(std::filesystem::path const& root, link::Expansion version, PartInfo const& part);

// The list of a run at work, line by line, which the next one takes up: the same lines under another first one.
[[nodiscard]] std::string progress_head(std::string_view client);
[[nodiscard]] std::string file_line(std::string_view path, FileMark const& file);
[[nodiscard]] std::optional<Manifest> read_progress(std::filesystem::path const& path);

// "icons/a.png": it stays in its directory, has no hidden file, and can be a name on every system.
[[nodiscard]] bool good_name(std::string_view path) noexcept;

} // namespace cm::extract
