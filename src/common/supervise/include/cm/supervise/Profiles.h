// SPDX-License-Identifier: MIT
// Profiles: what this machine allows its supervisor to start. Declared on the machine only (`the node allow`, or
// the supervisor's own), never received from the network: whoever sends the orders chooses among them, and cannot make a
// machine run anything else.
//
// A profile starts one kind of process: at the centre, the supervisor starts login, store and social (the centre's
// services, without expansion); on a game machine, a node starts map and relay processes (each for an expansion).
// The program is started as `<binary> <kind> --data <data_dir> <flag>` in <data_dir> (Supervisor.h).
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/Supervision.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cm::supervise
{

struct Profile
{
    std::string name;                        // see is_valid_profile_name
    link::ProcessKind kind = link::ProcessKind::map;
    std::filesystem::path binary;            // absolute
    std::filesystem::path data_dir;          // absolute; the process's working directory and its --data
    std::optional<link::Expansion> expansion; // a game process's; none for the centre's services
    std::uint16_t game_port = 0;             // a relay's: where its clients connect (0: not set)

    bool operator==(const Profile&) const = default;
};

// A profile name: 1 to 64 characters among letters, digits, '.', '_' and '-'.
[[nodiscard]] bool is_valid_profile_name(std::string_view name) noexcept;

// "classic" (or "vanilla"), "tbc", "wotlk": the link's names of the expansion (cm/link/Expansion.h), here too for the
// callers of this library.
using link::parse_expansion;
using link::to_string;

// Checks a profile before it is allowed: a valid name, an executable binary, an existing data directory (both made
// absolute; symbolic links are kept, so that a link to the current build is followed at each launch). A game process
// (map, relay) needs an expansion: given, or the profile's name ("tbc"...). A centre service has none. A game port is
// for a relay only.
[[nodiscard]] cm::expected<Profile, std::string> make_profile(std::string_view name, link::ProcessKind kind,
                                                              const std::filesystem::path& binary,
                                                              const std::filesystem::path& data_dir,
                                                              std::optional<link::Expansion> expansion = std::nullopt,
                                                              std::uint16_t game_port = 0);

// What a node announces of a game profile in NodeHello: a map process hosts every map of its expansion (for now).
[[nodiscard]] link::msg::NodeProfile announce(const Profile& profile);

} // namespace cm::supervise
