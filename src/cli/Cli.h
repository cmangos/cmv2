// SPDX-License-Identifier: MIT
// The commands of `cm`: `cm <domain> <verb> [arguments...] [--json] [--service <name>] [--data <dir>]`.
//
// Each goes straight to the socket of the service that answers its domain (cm/admin/Services.h), never through the supervisor,
// so that the accounts can be administered while it is stopped:
//
//     cm service restart store           service.* -> the supervisor, <data>/supervisor.sock
//     cm stop                            service.shutdown to the supervisor, then waits until it has ended
//     cm log level store debug           log.* -> the supervisor, for itself and its services
//     cm status                          every service, then one view
//     cm setting list --service login    setting.*, api.*: every service has its own, --service names one
//
// A service's commands are its own table (cm/admin/Commands.h). The command line asks the service for it (api.commands) before
// building the request: the service has to run for its commands to run anyway, the table it gives is the one its dispatcher
// checks against, and a new command needs nothing here. The generic commands (setting.*, status, api.*) are compiled in. The help
// lists the commands of the services that run, and the domains of those that do not.
//
// Arguments follow the table: positional ones in order, the others as --name value (--name=value; '-' or '_' alike; a boolean
// alone means true). Passwords are never taken from the arguments (the other programs of the machine see them): they are asked on
// the terminal without being shown, or read as one line from stdin when it is not a terminal.
//
// Output: for people by default; with --json, the service's reply as one JSON line.
#pragma once

#include "cli/Table.h"

#include <cm/admin/Services.h>
#include <cm/bytes/Expected.h>

#include <boost/json/object.hpp>
#include <boost/json/value.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace cm::cli
{

inline constexpr int exit_ok = 0;
inline constexpr int exit_refused = 1;     // the service refused: the reason is printed
inline constexpr int exit_usage = 2;
inline constexpr int exit_unreachable = 3; // the service does not answer (status: none answers)

struct Options
{
    std::filesystem::path data_dir;        // where the sockets of the services are
    std::optional<admin::Service> service; // --service
    bool json = false;
};

// Whether a first word is one of a command: a domain, "stop", "help".
[[nodiscard]] bool is_command(std::string_view word) noexcept;
[[nodiscard]] bool is_help(std::string_view word) noexcept; // "help", "--help", "-h"

// Runs `cm <words...>`, the global options already taken out; its exit code.
[[nodiscard]] int run(std::span<const std::string> words, Options const& options);

// --- Where a command goes ---

struct Route
{
    bool every = false;                                // status: every service, one view
    admin::Service service = admin::Service::supervisor;
    bool generic = false;                              // its table is the compiled one: not asked
};

// Refused: an unknown domain, a domain every service answers without --service, --service naming another service than the domain's.
[[nodiscard]] cm::expected<Route, std::string> route(std::span<const std::string> words, std::optional<admin::Service> service);

// --- Arguments and output ---

// "cm service stop <service>"
[[nodiscard]] std::string usage_line(admin::CommandSpec const& command);

// The data of a reply, for people.
[[nodiscard]] std::string render(admin::CommandSpec const& command, boost::json::value const& data);
// "2026-12-28 10:53:21", local time.
[[nodiscard]] std::string local_time(std::int64_t unix_time);

// --- status: every service, one view (Status.cpp) ---

struct ServiceState
{
    enum class State : std::uint8_t
    {
        running,     // answered its status
        not_running, // no socket, or one nobody listens on
        unreachable, // a socket of another user, or a file that is not a socket
        no_answer,   // connected, but no reply in time (frozen?), or the connection closed
        error,       // answered with an error
    };
    admin::Service service = admin::Service::supervisor;
    State state = State::not_running;
    std::filesystem::path socket;
    boost::json::object status; // running: its reply
    std::string detail;         // otherwise: why
};

[[nodiscard]] std::string_view to_string(ServiceState::State state) noexcept;

// Asks every service at once, all within `timeout`.
[[nodiscard]] std::array<ServiceState, admin::all_services.size()> gather_status(
    std::filesystem::path const& data_dir, std::chrono::milliseconds timeout);
// {"data_dir":..., "services":{"login":{"state":"running","socket":...,"status":{...}},...}}
[[nodiscard]] boost::json::object status_json(std::filesystem::path const& data_dir, std::span<const ServiceState> states);
[[nodiscard]] std::string render_status(std::filesystem::path const& data_dir, std::span<const ServiceState> states);

// --- The logs (Log.cpp, LogFollow.cpp) ---

// `cm log level <target> <level> [--for <duration> | --keep]`, `cm log status [<target>]`, `cm log follow <target>`.
[[nodiscard]] int run_log(std::span<const std::string> words, Options const& options);
[[nodiscard]] std::string_view log_help() noexcept;

// The arguments that name a target to the supervisor: "all", or one process.
[[nodiscard]] cm::expected<boost::json::object, std::string> parse_log_target(std::string_view word);

// `cm log follow`: the words after "follow".
[[nodiscard]] int run_log_follow(std::span<const std::string> words, Options const& options);

// What the console shows of the events of a subscription, one at a time: each line with its process in front, what the supervisor
// says of a process after "--". Control characters are escaped: a line never fakes another one, nor drives the terminal.
class LogFollowPrinter
{
public:
    [[nodiscard]] std::string render(boost::json::object const& event);

private:
    [[nodiscard]] std::string note(std::string_view process, std::string_view text);
    std::size_t width(std::string_view process);

    std::size_t m_width = 10; // "supervisor"
    std::set<std::string> m_followed;
};

} // namespace cm::cli
