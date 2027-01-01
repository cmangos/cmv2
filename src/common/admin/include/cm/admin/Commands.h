// SPDX-License-Identifier: MIT
// The commands of the local API: their names ("domain.verb"), arguments and types. A service's table is the
// contract shared by the service (whose dispatcher checks every request against it), the command line (which builds
// requests and its help from it) and the future administration page (`api.commands` returns it).
//
// Each service compiles its own table: its own commands, then the generic ones every service answers (below), with
// with_generic_commands(). Which service answers which domain is in Services.h.
//
//     constexpr std::array<cm::admin::CommandSpec, 2> own{{{"account.create", ...}, {"account.show", ...}}};
//     constexpr auto table = cm::admin::with_generic_commands(own);
//     cm::admin::Dispatcher dispatcher{"the login service", table};
//
// Argument types, as JSON:
//   text      a string (no control characters), at most max_length bytes
//   password  the same; the command line asks for it, or reads stdin, when it is not given
//   integer   an integer in [min, max]
//   boolean   true or false
//   choice    one of the names of `choices`, or its number; the server works on the number
//   duration  seconds (a positive integer), a text such as "90m", "12h", "7d", "1w2d", or "permanent"
#pragma once

#include <boost/json/value.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cm::admin
{

enum class ArgType : std::uint8_t
{
    text,
    password,
    integer,
    boolean,
    choice,
    duration,
};

[[nodiscard]] std::string_view to_string(ArgType type) noexcept;

struct Choice
{
    std::string_view name;
    std::int64_t value = 0;
};

struct ArgSpec
{
    std::string_view name;
    ArgType type = ArgType::text;
    std::string_view help;
    bool required = false;
    bool positional = false; // command line: given in order, without --name
    bool rest = false;       // command line: the last positional, taking every remaining word
    std::int64_t min = std::numeric_limits<std::int64_t>::min(); // integer, choice given as a number
    std::int64_t max = std::numeric_limits<std::int64_t>::max();
    std::size_t max_length = 255; // text, password
    bool lines = false;           // text: may have several, apart by a line feed; a command line writes it \n
    // (Explicit {}: GCC wants every member initialised.)
    std::span<const Choice> choices{}; // NOLINT(readability-redundant-member-init)
};

// What a command that cannot be undone takes: without it, or without `true`, nothing is done. The command line asks who types it, and
// takes --yes from a script.
inline constexpr ArgSpec confirmation{.name = "yes", .type = ArgType::boolean, .help = "go on without being asked: this cannot be undone", .required = true};
[[nodiscard]] constexpr bool is_confirmation(ArgSpec const& spec) noexcept
{
    return spec.name == confirmation.name && spec.type == confirmation.type && spec.required;
}
inline constexpr char const* not_confirmed = "yes: this cannot be undone, it must be true";

struct CommandSpec
{
    std::string_view name; // "domain.verb" or "domain.sub.verb"
    std::string_view summary;
    std::span<const ArgSpec> args;
    bool writes = false; // changes something (logged at info level)
};

// --- The generic commands, answered by every service --------------------------------------------------------
// api.commands and api.ping by the dispatcher itself; setting.* and status through Generic.h.

namespace generic
{

inline constexpr ArgSpec setting_key{
    .name = "key", .type = ArgType::text, .help = "setting name, e.g. login.port", .required = true, .positional = true};
inline constexpr std::array setting_key_args{setting_key};
inline constexpr std::array setting_set_args{setting_key,
    ArgSpec{.name = "value",
        .type = ArgType::text,
        .help = "new value",
        .required = true,
        .positional = true,
        .rest = true,
        .max_length = 1024}};

inline constexpr std::array status_args{ArgSpec{.name = "brief",
    .type = ArgType::boolean,
    .help = "what it has in memory only, its database not read: for who asks often"}};

inline constexpr std::array<CommandSpec, 7> commands{{
    {"setting.get", "show a setting of the service", setting_key_args, false},
    {"setting.set", "change a setting of the service", setting_set_args, true},
    {"setting.reset", "put a setting of the service back to its default", setting_key_args, true},
    {"setting.list", "list the settings of the service", {}, false},
    {"status", "the service's state: version, uptime, connections, counters, database", status_args, false},
    {"api.commands", "the commands of this API and their arguments", {}, false},
    {"api.ping", "check that the service answers", {}, false},
}};

} // namespace generic

// A service's whole table: its own commands, then the generic ones (in the order of the help).
template <std::size_t N>
[[nodiscard]] consteval std::array<CommandSpec, N + generic::commands.size()> with_generic_commands(
    std::array<CommandSpec, N> const& own)
{
    std::array<CommandSpec, N + generic::commands.size()> out{};
    std::size_t at = 0;
    for (auto const& command : own)
        out[at++] = command;
    for (auto const& command : generic::commands)
        out[at++] = command;
    return out;
}

[[nodiscard]] CommandSpec const* find_command(std::span<const CommandSpec> commands, std::string_view name) noexcept;
[[nodiscard]] ArgSpec const* find_arg(CommandSpec const& command, std::string_view name) noexcept;

// "realm.setting.set" → "realm"; "status" → "status".
[[nodiscard]] std::string_view domain_of(std::string_view command) noexcept;

// A table as JSON (`api.commands`).
[[nodiscard]] boost::json::value describe_commands(std::span<const CommandSpec> commands);

// "permanent" → nothing; "90", "90s", "15m", "12h", "7d", "2w", "1w2d3h" → seconds (at most 100 years). Nothing
// else is a duration.
struct Duration
{
    std::optional<std::int64_t> seconds; // nothing: permanent
};
[[nodiscard]] std::optional<Duration> parse_duration(std::string_view text) noexcept;

// "3d 4h 5m" (for people).
[[nodiscard]] std::string format_duration(std::int64_t seconds);

} // namespace cm::admin
