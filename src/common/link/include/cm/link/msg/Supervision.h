// SPDX-License-Identifier: MIT
// Family 0x01xx: supervision and processes.
//
// The same messages on three kinds of links:
//   - node → the login service: NodeHello → NodeWelcome (resync), then ProcessStart and ProcessStop from the login service (commands),
//     and ProcessStatus from the node for every process it runs (state);
//   - process → its node, and centre service → the supervisor (lib/supervise): ProcessStatus from the process (its own
//     state), ProcessStop from its supervisor.
// Commands carry a command id and are acknowledged by CommandAck (msg/Control.h): for ProcessStart its `value` is the
// pid, and its `code` a ProcessOrderCode when the result is `refused` or `stale`.
//
// Also here, because a node's profiles carry them: the map types and a map process's capabilities; and the expansion
// (its own header, cm/link/Expansion.h).
#pragma once

#include <cm/link/Expansion.h>
#include <cm/link/Keys.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/msg/Control.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace limits
{
inline constexpr std::size_t identities = 2;  // key pairs of one process (a relay and a map in one process)
inline constexpr std::size_t processes = 256; // processes of one node, in NodeHello
// Following a process's lines (LogLines): the text of one line (longer: cut by the process), the lines of one batch and
// their text all together.
inline constexpr std::size_t log_line = 4096;
inline constexpr std::size_t log_lines = 512;
inline constexpr std::size_t log_batch = std::size_t{64} * 1024;
} // namespace limits

// Bits of Capabilities::map_types (MapTypes of the game data).
namespace map_types
{
inline constexpr std::uint8_t continent = 0x01;
inline constexpr std::uint8_t dungeon = 0x02;
inline constexpr std::uint8_t raid = 0x04;
inline constexpr std::uint8_t battleground = 0x08;
inline constexpr std::uint8_t arena = 0x10;
} // namespace map_types

// What a supervised process is: the centre's services (launched by the supervisor) and the game processes (launched by a
// node). Its kind is also the role each of its keys gets, with its supervisor and with the centre.
enum class ProcessKind : std::uint8_t
{
    login,  // the login service
    store,  // the store
    social, // the social service
    relay,  // a relay (game side)
    map,    // a map process (game side)
    web,    // the administration page
};

// What a process is told to do when stopped.
enum class StopMode : std::uint8_t
{
    graceful, // stop cleanly within grace_ms; killed after that
    kill,     // killed at once (last resort)
};

enum class ProcessState : std::uint8_t
{
    launching, // started by its supervisor, not yet connected to it
    loading,   // connected, getting ready
    ready,
    not_ready, // running, but refuses work: see the cause
    stopping,
    stopped, // ended after an ordered stop
    crashed, // ended otherwise (exit code), or frozen and killed: a confirmed death when a node reports it
};

// Why a process is not ready.
enum class NotReadyCause : std::uint8_t
{
    none,
    database,  // a database is missing, unreachable, or of another revision
    game_data, // maps, vmaps, mmaps or client data missing or of another version
    settings,  // a setting it cannot honour
    stuck,     // one of its working threads stopped showing life: its supervisor treats it as frozen
    failed,    // anything else: see the detail
};

// CommandAck::code for ProcessStart and ProcessStop, with the result `refused` (or `stale` for unknown_process).
enum class ProcessOrderCode : std::uint16_t
{
    none = 0,
    not_allowed = 1,     // the profile is not allowed on this machine, or not for this kind of supervisor
    conflict = 2,        // this process id is already here, with another profile or realm
    unavailable = 3,     // the supervisor is stopping, or has too many processes: try again later
    launch_failed = 4,   // the program could not be started
    unknown_process = 5, // ProcessStop: no such process here (result `stale`)
    ended = 6,           // ProcessStart: this process id ended here; ids are never reused (result `stale`)
};

// The role each key of a process of this kind gets.
[[nodiscard]] constexpr PeerRole peer_role(ProcessKind kind) noexcept
{
    switch (kind)
    {
    case ProcessKind::login: return PeerRole::login;
    case ProcessKind::store: return PeerRole::store;
    case ProcessKind::social: return PeerRole::social;
    case ProcessKind::relay: return PeerRole::relay;
    case ProcessKind::map: return PeerRole::map;
    case ProcessKind::web: return PeerRole::web;
    }
    return PeerRole::map;
}

// The kind of process a role is, if it is one (supervisor and node are not).
[[nodiscard]] constexpr std::optional<ProcessKind> process_kind(PeerRole role) noexcept
{
    switch (role)
    {
    case PeerRole::login: return ProcessKind::login;
    case PeerRole::store: return ProcessKind::store;
    case PeerRole::social: return ProcessKind::social;
    case PeerRole::relay: return ProcessKind::relay;
    case PeerRole::map: return ProcessKind::map;
    case PeerRole::web: return ProcessKind::web;
    case PeerRole::supervisor:
    case PeerRole::node: return std::nullopt;
    }
    return std::nullopt;
}

// Relays and maps run on game machines, under a node, each for one realm.
[[nodiscard]] constexpr bool is_game_kind(ProcessKind kind) noexcept
{
    return kind == ProcessKind::relay || kind == ProcessKind::map;
}

// The centre's services run under the supervisor. The relay and the map are of them too: there, each serves every realm.
[[nodiscard]] constexpr bool is_centre_kind(ProcessKind kind) noexcept
{
    return kind <= ProcessKind::web; // all of them today
}

[[nodiscard]] constexpr std::string_view to_string(ProcessKind kind) noexcept
{
    switch (kind)
    {
    case ProcessKind::login: return "login";
    case ProcessKind::store: return "store";
    case ProcessKind::social: return "social";
    case ProcessKind::relay: return "relay";
    case ProcessKind::map: return "map";
    case ProcessKind::web: return "web";
    }
    return "unknown";
}

// "login", "store", "social", "relay", "map".
[[nodiscard]] constexpr std::optional<ProcessKind> parse_process_kind(std::string_view text) noexcept
{
    for (auto const kind : {ProcessKind::login, ProcessKind::store, ProcessKind::social, ProcessKind::relay,
                            ProcessKind::map, ProcessKind::web})
        if (text == to_string(kind))
            return kind;
    return std::nullopt;
}

[[nodiscard]] constexpr std::string_view to_string(ProcessState state) noexcept
{
    switch (state)
    {
    case ProcessState::launching: return "launching";
    case ProcessState::loading: return "loading";
    case ProcessState::ready: return "ready";
    case ProcessState::not_ready: return "not ready";
    case ProcessState::stopping: return "stopping";
    case ProcessState::stopped: return "stopped";
    case ProcessState::crashed: return "crashed";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(NotReadyCause cause) noexcept
{
    switch (cause)
    {
    case NotReadyCause::none: return "none";
    case NotReadyCause::database: return "database";
    case NotReadyCause::game_data: return "game data";
    case NotReadyCause::settings: return "settings";
    case NotReadyCause::stuck: return "stuck";
    case NotReadyCause::failed: return "failed";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(StopMode mode) noexcept
{
    return mode == StopMode::kill ? "kill" : "graceful";
}

// A log level on the wire (LogLevelSet, LogLevelState): the levels of lib/log, with the same numbers, but 0 is not
// `off` (an order never silences a process): it names the process's configured level.
enum class LogLevel : std::uint8_t
{
    configured = 0, // LogLevelSet: back to the configured level (the setting, or the launch block's line)
    error = 1,
    warning = 2,
    info = 3,
    basic = 4,
    detail = 5,
    debug = 6,
};

// LogLevelSet::seconds: 1 to max_log_order_s (7 days), or one of these two.
inline constexpr std::uint32_t max_log_order_s = 7 * 24 * 3600;
inline constexpr std::uint32_t log_order_kept = 0; // until the next order or a restart (--keep)
// No time said: the process decides ("a level raised comes down by itself"): log_order_default_s when the
// level is above its configured level; kept, like log_order_kept, when it is the same or below.
inline constexpr std::uint32_t log_order_default = 0xFFFFFFFF;
inline constexpr std::uint32_t log_order_default_s = 600;

[[nodiscard]] constexpr std::string_view to_string(LogLevel level) noexcept
{
    switch (level)
    {
    case LogLevel::configured: return "configured";
    case LogLevel::error: return "error";
    case LogLevel::warning: return "warning";
    case LogLevel::info: return "info";
    case LogLevel::basic: return "basic";
    case LogLevel::detail: return "detail";
    case LogLevel::debug: return "debug";
    }
    return "unknown";
}

// "configured", "error", "warning", "info", "basic", "detail", "debug".
[[nodiscard]] constexpr std::optional<LogLevel> parse_log_level(std::string_view text) noexcept
{
    for (auto const level : {LogLevel::configured, LogLevel::error, LogLevel::warning, LogLevel::info, LogLevel::basic, LogLevel::detail,
             LogLevel::debug})
        if (text == to_string(level))
            return level;
    return std::nullopt;
}

[[nodiscard]] constexpr std::string_view to_string(ProcessOrderCode code) noexcept
{
    switch (code)
    {
    case ProcessOrderCode::none: return "none";
    case ProcessOrderCode::not_allowed: return "not allowed";
    case ProcessOrderCode::conflict: return "conflict";
    case ProcessOrderCode::unavailable: return "unavailable";
    case ProcessOrderCode::launch_failed: return "launch failed";
    case ProcessOrderCode::unknown_process: return "unknown process";
    case ProcessOrderCode::ended: return "ended";
    }
    return "unknown";
}

namespace msg
{

struct Resources
{
    std::uint32_t cpu_threads = 0;
    std::uint64_t memory_total_mb = 0;
    std::uint64_t memory_available_mb = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.cpu_threads);
        io.u64(self.memory_total_mb);
        io.u64(self.memory_available_mb);
    }
    bool operator==(const Resources&) const = default;
};

// Game data installed on the node's machine, for one expansion.
struct InstalledData
{
    Expansion expansion = Expansion::classic;
    std::string version; // e.g. the map DB set version "2026103101-B000.0002.0001"

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.expansion, Expansion::wotlk);
        io.string(self.version, limits::name);
    }
    bool operator==(const InstalledData&) const = default;
};

// What a map process can host: everything, whole map types, or listed maps (any combination).
struct Capabilities
{
    bool all = false;
    std::uint8_t map_types = 0; // map_types bits
    std::vector<std::uint32_t> maps;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.all);
        io.u8(self.map_types);
        io.list(self.maps, limits::maps);
    }
    bool operator==(const Capabilities&) const = default;
};

// A program the node may start, as its machine declares it (the node allow): a map process with its capabilities, or a
// relay with its game port.
struct NodeProfile
{
    std::string name;
    ProcessKind kind = ProcessKind::map; // map or relay
    Expansion expansion = Expansion::classic;
    Capabilities capabilities; // a map's
    std::uint16_t game_port = 0; // a relay's: where its clients connect (0: not set)

    static void fields(auto& self, auto& io)
    {
        io.string(self.name, limits::name);
        io.enumeration(self.kind, ProcessKind::map);
        io.enumeration(self.expansion, Expansion::wotlk);
        io.object(self.capabilities);
        io.u16(self.game_port);
    }
    bool operator==(const NodeProfile&) const = default;
};

// One key of a process, with the kind of identity it is (its role).
struct ProcessKey
{
    ProcessKind kind = ProcessKind::map;
    Sha256 key{}; // the fingerprint (Fingerprint::digest)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.kind, ProcessKind::map);
        io.array(self.key);
    }
    bool operator==(const ProcessKey&) const = default;
};

// A process the node runs, in NodeHello (after a restart of the node or of its link, the login service keeps or stops it).
struct RunningProcess
{
    std::uint64_t process_id = 0;
    std::string profile;
    std::uint32_t realm = limits::min_realm_id;
    std::uint32_t pid = 0;
    std::vector<ProcessKey> keys; // once known

    static void fields(auto& self, auto& io)
    {
        io.u64(self.process_id);
        io.string(self.profile, limits::name);
        io.u32(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.pid);
        io.list(self.keys, limits::identities);
    }
    bool operator==(const RunningProcess&) const = default;
};

// Where a service listens. An empty host: the host the node reached the login service at.
struct ServiceAddress
{
    std::string host;
    std::uint16_t port = 0;

    static void fields(auto& self, auto& io)
    {
        io.string(self.host, limits::host);
        io.u16(self.port);
    }
    bool operator==(const ServiceAddress&) const = default;
};

// Where the centre's services listen, and the centre's server key: written in every launch block.
struct Directory
{
    ServiceAddress login;
    ServiceAddress store;
    ServiceAddress social;
    Sha256 centre_key{}; // the one key of the three services as servers

    static void fields(auto& self, auto& io)
    {
        io.object(self.login);
        io.object(self.store);
        io.object(self.social);
        io.array(self.centre_key);
    }
    bool operator==(const Directory&) const = default;
};

struct NodeWelcome
{
    std::uint64_t node_id = 0;
    Directory directory;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.node_id);
        io.object(self.directory);
    }
    bool operator==(const NodeWelcome&) const = default;
};

// node → the login service, the first message after Welcome, in full on every connection.
struct NodeHello
{
    static constexpr Opcode opcode{0x0102};
    static constexpr MessageClass message_class = MessageClass::resync;
    using Reply = NodeWelcome;

    std::string hostname;
    std::string os;
    // Where clients reach this machine's relays (host name or address); empty: the address the login service sees.
    std::string public_address;
    Resources resources;
    std::vector<InstalledData> data;
    std::vector<NodeProfile> profiles;
    std::vector<RunningProcess> running;

    static void fields(auto& self, auto& io)
    {
        io.string(self.hostname, limits::host);
        io.string(self.os, limits::name);
        io.string(self.public_address, limits::host);
        io.object(self.resources);
        io.list(self.data, limits::data);
        io.list(self.profiles, limits::profiles);
        io.list(self.running, limits::processes);
    }
    bool operator==(const NodeHello&) const = default;
};

// the login service → node: start a process from one of the node's profiles. Idempotent: the same process id already there
// (same profile and realm) is acknowledged `done` with its pid. Refusals: CommandAck `refused` with a
// ProcessOrderCode.
struct ProcessStart
{
    static constexpr Opcode opcode{0x0103};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint64_t process_id = 0; // given by the login service: unique in the install, never reused
    std::string profile;
    std::uint32_t realm = limits::min_realm_id;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u64(self.process_id);
        io.string(self.profile, limits::name);
        io.u32(self.realm, limits::min_realm_id, limits::max_realm_id);
    }
    bool operator==(const ProcessStart&) const = default;
};

// the login service → node, node → process, the supervisor → service: stop. `grace_ms`: the time the receiver gives the process to
// stop cleanly before it is killed; 0 = the receiver's default (a supervisor's process.stop_grace_ms). A supervisor
// passes on to its process the time that is left, at least 1 ms. An ordered stop is never followed by a restart.
struct ProcessStop
{
    static constexpr Opcode opcode{0x0104};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint64_t process_id = 0;
    StopMode mode = StopMode::graceful;
    std::uint32_t grace_ms = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u64(self.process_id);
        io.enumeration(self.mode, StopMode::kill);
        io.u32(self.grace_ms);
    }
    bool operator==(const ProcessStop&) const = default;
};

// A process's state: from the process to its supervisor (state, cause, detail: the rest is the supervisor's to
// fill), and from a supervisor upwards, at each change and in full after each reconnection. `stopped` and `crashed`
// reported by a node are confirmed deaths.
struct ProcessStatus
{
    static constexpr Opcode opcode{0x0105};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint64_t process_id = 0;
    ProcessState state = ProcessState::launching;
    NotReadyCause cause = NotReadyCause::none; // with not_ready
    std::uint32_t pid = 0;                     // 0 once ended
    std::int32_t exit_code = 0;                // with stopped and crashed: >= 0 the exit status, < 0 minus the signal
    std::uint64_t memory_mb = 0;               // what it took in RAM when the status was sent
    bool memory_alarm = false;                 // above the supervisor's threshold
    std::vector<ProcessKey> keys;              // once the process has connected to its supervisor
    std::string detail;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.process_id);
        io.enumeration(self.state, ProcessState::crashed);
        io.enumeration(self.cause, NotReadyCause::failed);
        io.u32(self.pid);
        io.i32(self.exit_code);
        io.u64(self.memory_mb);
        io.boolean(self.memory_alarm);
        io.list(self.keys, limits::identities);
        io.string(self.detail, limits::text);
    }
    bool operator==(const ProcessStatus&) const = default;
};

// The state of a process's log level, the reply to LogLevelSet and LogLevelQuery.
struct LogLevelState
{
    LogLevel configured = LogLevel::info; // its setting (log.level), or its launch block's line: never `configured`
    LogLevel effective = LogLevel::info;  // the level it logs at now: never `configured`
    bool ordered = false;                 // an order holds `effective` (false: effective is the configured level)
    std::uint32_t remaining_s = 0;        // ordered: seconds until it goes back to `configured`; 0 = no deadline

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.configured, LogLevel::debug);
        io.enumeration(self.effective, LogLevel::debug);
        io.require(self.configured != LogLevel::configured && self.effective != LogLevel::configured); // 1-6
        io.boolean(self.ordered);
        io.u32(self.remaining_s, 0, max_log_order_s);
    }
    bool operator==(const LogLevelState&) const = default;
};

// the login service → node, relay, map; the supervisor → service: log at `level` from now on, without a restart, for `seconds` (1 to 7
// days; log_order_kept: until the next order or a restart; log_order_default: the process decides, 600 s for a level
// above its configured one, kept otherwise), then go back to the configured level by itself. `configured`: back to it
// now. An order at the configured level ends the one before. A restart always starts at the configured level.
struct LogLevelSet
{
    static constexpr Opcode opcode{0x0106};
    static constexpr MessageClass message_class = MessageClass::command;
    using Reply = LogLevelState;

    LogLevel level = LogLevel::configured;
    std::uint32_t seconds = log_order_default;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.level, LogLevel::debug);
        io.u32(self.seconds);
        io.require(self.seconds <= max_log_order_s || self.seconds == log_order_default);
    }
    bool operator==(const LogLevelSet&) const = default;
};

// the login service → node, relay, map; the supervisor → service: the state of its log level (`log status`), nothing changed.
struct LogLevelQuery
{
    static constexpr Opcode opcode{0x0107};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = LogLevelState;

    static void fields(auto&, auto&) {}
    bool operator==(const LogLevelQuery&) const = default;
};

// the login service → node, relay, map; the supervisor → service: follow this process's lines, or stop. While
// followed, the process sends the lines of its log at `level` or more important (and enabled by its own level: following
// never changes it) in LogLines on the same link, about every 250 ms. One follower per process (the centre): a new
// LogFollow replaces the one before. The link that carried it closing ends it. Of class command for its priority only,
// like LogLevelSet: a request whose reply is its ack, never replayed; the centre sends it
// again on every new link of a process it follows. The reply: the process's log level now.
struct LogFollow
{
    static constexpr Opcode opcode{0x0108};
    static constexpr MessageClass message_class = MessageClass::command;
    using Reply = LogLevelState;

    bool follow = false;              // false: stop following (level is then ignored, but still 1-6)
    LogLevel level = LogLevel::info;  // the least important level sent: 1-6 (never `configured`)

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.follow);
        io.enumeration(self.level, LogLevel::debug);
        io.require(self.level != LogLevel::configured);
    }
    bool operator==(const LogFollow&) const = default;
};

// One line of a process's log, in LogLines.
struct LogLine
{
    std::int64_t time_ms = 0;        // when it was logged: milliseconds since 1970-01-01 00:00 UTC
    LogLevel level = LogLevel::info; // 1-6
    std::string text;                // the message, without its time and level: at most limits::log_line bytes

    static void fields(auto& self, auto& io)
    {
        io.i64(self.time_ms);
        io.enumeration(self.level, LogLevel::debug);
        io.require(self.level != LogLevel::configured);
        io.string(self.text, limits::log_line);
    }
    bool operator==(const LogLine&) const = default;
};

// The text of a batch's lines, all together (LogLines is bounded by limits::log_batch).
[[nodiscard]] inline std::size_t log_text_size(const std::vector<LogLine>& lines) noexcept
{
    std::size_t size = 0;
    for (auto const& line : lines)
        size += line.text.size();
    return size;
}

// process → the login service (node, relay, map) or the supervisor (service): the lines of a followed process since its previous
// batch, in the order logged, about every 250 ms (none: nothing sent). A stream: never acknowledged nor replayed; a
// batch the link drops (its queue full) is counted in the next one's `lost`, like the lines the process could not keep
// (its buffer full: a follower slower than the log). The process never waits for its follower.
struct LogLines
{
    static constexpr Opcode opcode{0x0109};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint32_t lost = 0;     // lines lost since the previous batch (saturates)
    std::vector<LogLine> lines; // at most limits::log_lines, with at most limits::log_batch bytes of text in all

    static void fields(auto& self, auto& io)
    {
        io.u32(self.lost);
        io.list(self.lines, limits::log_lines);
        io.require(log_text_size(self.lines) <= limits::log_batch);
    }
    bool operator==(const LogLines&) const = default;
};

// The family, for Registry.h.
using SupervisionFamily = TypeList<Resources, InstalledData, Capabilities, NodeProfile, ProcessKey, RunningProcess,
                                   ServiceAddress, Directory, NodeWelcome, NodeHello, ProcessStart, ProcessStop,
                                   ProcessStatus, LogLevelState, LogLevelSet, LogLevelQuery, LogFollow, LogLine,
                                   LogLines>;

} // namespace msg

} // namespace cm::link
