// SPDX-License-Identifier: MIT
// The local API without its transport: requests in, replies out. The socket server (ApiServer.h), the tests, the
// fuzzer and the future administration page all go through it. One per service, over the service's table
// (Commands.h): the service adds a handler for each of its commands; api.commands and api.ping are answered here.
//
// Before a handler runs, its arguments are checked against the command's table (Commands.h) and normalised: no
// unknown argument, required ones present, types and ranges right, choices turned into their numbers, durations
// into seconds (null: permanent). A handler sees only valid arguments.
#pragma once

#include <cm/admin/Commands.h>
#include <cm/admin/Envelope.h>

#include <boost/json/object.hpp>
#include <boost/json/value.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <string>
#include <string_view>

namespace cm::admin
{

// Who runs a command: the local user (the login service names it as the author of the bans it makes).
struct Caller
{
    std::string name;
};

// Checked arguments. Getters take the name of an argument of the command; one that was not given yields the
// fallback (or nothing).
class Args
{
public:
    explicit Args(boost::json::object values) noexcept : m_values(std::move(values)) {}

    [[nodiscard]] bool has(std::string_view name) const noexcept { return m_values.contains(name); }
    // A required argument (present once checked): its value, or empty / 0 / false for a name the command lacks.
    [[nodiscard]] std::string_view required_text(std::string_view name) const noexcept;
    [[nodiscard]] std::int64_t required_integer(std::string_view name) const noexcept;
    [[nodiscard]] bool required_boolean(std::string_view name) const noexcept;
    [[nodiscard]] std::optional<std::string_view> text(std::string_view name) const noexcept;
    [[nodiscard]] std::optional<std::int64_t> integer(std::string_view name) const noexcept;
    [[nodiscard]] std::optional<bool> boolean(std::string_view name) const noexcept;
    // A duration argument that was given: seconds, or nothing for "permanent".
    [[nodiscard]] Duration duration(std::string_view name) const noexcept;
    [[nodiscard]] boost::json::object const& values() const noexcept { return m_values; }

private:
    boost::json::object m_values;
};

// Checks and normalises the arguments of a request (see the top of this file).
[[nodiscard]] cm::expected<Args, ApiError> check_args(CommandSpec const& command, boost::json::object const& args);

class Dispatcher
{
public:
    using Handler = std::function<Result(Args const&, Caller const&)>;
    // Told after each command: its name, its arguments (passwords removed), its outcome.
    using Observer = std::function<void(CommandSpec const&, Args const&, Caller const&, Result const&)>;

    // `service`: the program's name ("the login service"), told by api.ping and api.commands. `commands`: its table (with the
    // generic commands, see with_generic_commands), which must outlive the dispatcher.
    Dispatcher(std::string_view service, std::span<const CommandSpec> commands);

    // A command answered later (it waits for other processes: the log level orders): its handler calls `done` once, at
    // once or later. Under ApiServer, on the server's thread (its io_context's): the server answers each connection's
    // requests in order, the next one read once this one is answered.
    using Done = std::function<void(Result)>;
    using AsyncHandler = std::function<void(Args const&, Caller const&, Done done)>;

    // A subscription (op "sub", Envelope.h: following the lines of the processes): its handler answers once
    // (`subscribed`, at once or later, on the server's thread); when it accepts, it gives with its answer how to end it
    // (`cancel`), and sends its events with `emit` until then. `emit` is called on the server's thread; it returns false
    // when the event was not sent (the client does not read fast enough, or is gone): the subscription tells the loss
    // in a later event. `cancel` runs on the server's thread when the client unsubscribes or leaves, or the server
    // stops; never after that, `emit` sends nothing.
    using Emit = std::function<bool(std::string_view name, boost::json::value data)>;
    using Cancel = std::function<void()>;
    using Subscribed = std::function<void(Result, Cancel)>;
    using SubscribeHandler = std::function<void(Args const&, Caller const&, Emit emit, Subscribed subscribed)>;

    // `name` must be in the table: a handler for any other name is never called (unknown_command).
    void add(std::string_view name, Handler handler);
    void add_async(std::string_view name, AsyncHandler handler);
    void add_subscription(std::string_view name, SubscribeHandler handler);
    // Whether a command of the table has a handler (the tests check every one has).
    [[nodiscard]] bool handles(std::string_view name) const noexcept;
    void set_observer(Observer observer) { m_observer = std::move(observer); }

    // Checks the arguments and runs the command. A handler that throws (it should not) gives an `internal` error.
    // A command answered later is refused here (`unavailable`), before its handler runs: use dispatch_async.
    [[nodiscard]] Result dispatch(Request const& request, Caller const& caller) const;
    // Any command; `done` gets its result, at once or later (a command answered later).
    void dispatch_async(Request const& request, Caller const& caller, Done done) const;
    // One request line (without its newline) → one reply line (with it).
    [[nodiscard]] std::string handle_line(std::string_view line, Caller const& caller) const;
    // The same, for any command: `done` gets the reply line, at once or later.
    void handle_line_async(std::string_view line, Caller const& caller, std::function<void(std::string)> done) const;
    // A subscription's request (op "sub"): its arguments checked, then its handler. Refused (unknown_command) for a
    // name that is not a subscription; a subscription asked with op "cmd" is refused too (invalid_argument).
    void subscribe(Request const& request, Caller const& caller, Emit emit, Subscribed subscribed) const;
    [[nodiscard]] bool is_subscription(std::string_view name) const noexcept { return m_subs.contains(name); }

    [[nodiscard]] std::string_view service() const noexcept { return m_service; }
    [[nodiscard]] std::span<const CommandSpec> commands() const noexcept { return m_commands; }

private:
    std::string m_service;
    std::span<const CommandSpec> m_commands;
    // Checks the request; its command and arguments, or the error to answer.
    [[nodiscard]] cm::expected<std::pair<CommandSpec const*, Args>, ApiError> check(Request const& request) const;
    void observe(CommandSpec const& command, Args const& args, Caller const& caller, Result const& result) const;

    std::map<std::string, Handler, std::less<>> m_handlers;
    std::map<std::string, AsyncHandler, std::less<>> m_async;
    std::map<std::string, SubscribeHandler, std::less<>> m_subs;
    Observer m_observer;
};

} // namespace cm::admin
