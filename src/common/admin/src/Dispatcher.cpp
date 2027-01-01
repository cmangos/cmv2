// SPDX-License-Identifier: MIT
#include <cm/admin/Dispatcher.h>

#include <boost/json/string.hpp>

#include <algorithm>
#include <exception>
#include <format>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <utility>

namespace cm::admin
{

namespace json = boost::json;

namespace
{

ApiError invalid(std::string message)
{
    return make_error(code::invalid_argument, std::move(message));
}

std::string accepted_names(CommandSpec const& command)
{
    if (command.args.empty())
        return "none";
    std::string out;
    for (auto const& arg : command.args)
    {
        if (!out.empty())
            out += ", ";
        out += arg.name;
    }
    return out;
}

std::optional<std::int64_t> as_int64(json::value const& value) noexcept
{
    if (auto const* number = value.if_int64())
        return *number;
    if (auto const* number = value.if_uint64();
        number != nullptr && *number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        return static_cast<std::int64_t>(*number);
    return std::nullopt;
}

bool has_control_character(std::string_view text, bool but_lines) noexcept
{
    return std::ranges::any_of(text, [but_lines](char c) {
        auto const byte = static_cast<unsigned char>(c);
        return (byte < 0x20 || byte == 0x7F) && !(but_lines && (c == '\n' || c == '\r'));
    });
}

bool same_ignoring_case(std::string_view a, std::string_view b) noexcept
{
    return std::ranges::equal(a, b, [](char x, char y) {
        auto const lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        return lower(x) == lower(y);
    });
}

std::string choice_names(ArgSpec const& spec)
{
    std::string out;
    for (auto const& choice : spec.choices)
    {
        if (!out.empty())
            out += ", ";
        out += choice.name;
    }
    return out;
}

cm::expected<json::value, ApiError> check_value(ArgSpec const& spec, json::value const& value)
{
    switch (spec.type)
    {
    case ArgType::text:
    case ArgType::password:
    {
        auto const* text = value.if_string();
        if (text == nullptr)
            return cm::unexpected(invalid(std::format("{}: a text", spec.name)));
        if (text->size() > spec.max_length)
            return cm::unexpected(invalid(std::format("{}: at most {} bytes", spec.name, spec.max_length)));
        if (has_control_character(*text, spec.lines))
            return cm::unexpected(invalid(std::format("{}: no control characters", spec.name)));
        return value;
    }
    case ArgType::integer:
    {
        auto const number = as_int64(value);
        if (!number)
            return cm::unexpected(invalid(std::format("{}: an integer", spec.name)));
        if (*number < spec.min || *number > spec.max)
            return cm::unexpected(invalid(std::format("{}: from {} to {}", spec.name, spec.min, spec.max)));
        return *number;
    }
    case ArgType::boolean:
        if (!value.is_bool())
            return cm::unexpected(invalid(std::format("{}: true or false", spec.name)));
        return value;
    case ArgType::choice:
    {
        if (auto const* text = value.if_string())
        {
            for (auto const& choice : spec.choices)
            {
                if (same_ignoring_case(choice.name, *text))
                    return choice.value;
            }
        }
        else if (auto const number = as_int64(value); number && *number >= spec.min && *number <= spec.max)
        {
            return *number;
        }
        return cm::unexpected(
            invalid(std::format("{}: {} (or a number from {} to {})", spec.name, choice_names(spec), spec.min, spec.max)));
    }
    case ArgType::duration:
    {
        std::optional<Duration> parsed;
        if (auto const* text = value.if_string())
            parsed = parse_duration(*text);
        else if (auto const number = as_int64(value))
            parsed = parse_duration(std::to_string(*number));
        if (!parsed)
            return cm::unexpected(
                invalid(std::format("{}: seconds, a duration such as 90m, 12h, 7d, 1w2d, or permanent", spec.name)));
        if (!parsed->seconds)
            return json::value(nullptr);
        return *parsed->seconds;
    }
    }
    return cm::unexpected(invalid(std::format("{}: unknown type", spec.name)));
}

Result run_safely(Dispatcher::Handler const& handler, Args const& args, Caller const& caller) noexcept
{
    try
    {
        return handler(args, caller);
    }
    catch (std::bad_alloc const&)
    {
        return cm::unexpected(ApiError{std::string{code::internal}, "out of memory"});
    }
    catch (std::exception const& e)
    {
        try
        {
            return cm::unexpected(make_error(code::internal, std::format("unexpected failure: {}", e.what())));
        }
        catch (...)
        {
            return cm::unexpected(ApiError{std::string{code::internal}, {}}); // short: no allocation
        }
    }
    catch (...)
    {
        return cm::unexpected(ApiError{std::string{code::internal}, {}});
    }
}

} // namespace

std::optional<std::string_view> Args::text(std::string_view name) const noexcept
{
    auto const* value = m_values.if_contains(name);
    if (value == nullptr || !value->is_string())
        return std::nullopt;
    return std::string_view{value->get_string()};
}

std::optional<std::int64_t> Args::integer(std::string_view name) const noexcept
{
    auto const* value = m_values.if_contains(name);
    if (value == nullptr)
        return std::nullopt;
    return as_int64(*value);
}

std::optional<bool> Args::boolean(std::string_view name) const noexcept
{
    auto const* value = m_values.if_contains(name);
    if (value == nullptr || !value->is_bool())
        return std::nullopt;
    return value->get_bool();
}

std::string_view Args::required_text(std::string_view name) const noexcept
{
    return text(name).value_or(std::string_view{});
}

std::int64_t Args::required_integer(std::string_view name) const noexcept
{
    return integer(name).value_or(0);
}

bool Args::required_boolean(std::string_view name) const noexcept
{
    return boolean(name).value_or(false);
}

Duration Args::duration(std::string_view name) const noexcept
{
    return Duration{integer(name)};
}

cm::expected<Args, ApiError> check_args(CommandSpec const& command, json::object const& args)
{
    json::object out;
    for (auto const& member : args)
    {
        auto const* spec = find_arg(command, member.key());
        if (spec == nullptr)
            return cm::unexpected(invalid(std::format("{}: unknown argument '{}' (accepted: {})", command.name,
                std::string_view{member.key()}, accepted_names(command))));
        auto checked = check_value(*spec, member.value());
        if (!checked)
            return cm::unexpected(std::move(checked).error());
        out[spec->name] = std::move(*checked);
    }
    for (auto const& spec : command.args)
    {
        if (spec.required && !out.contains(spec.name))
            return cm::unexpected(invalid(std::format("{}: missing argument '{}'", command.name, spec.name)));
    }
    return Args{std::move(out)};
}

Dispatcher::Dispatcher(std::string_view service, std::span<const CommandSpec> commands)
    : m_service(service), m_commands(commands)
{
    // By value: a dispatcher may be moved.
    add("api.commands", [service = m_service, commands](Args const&, Caller const&) -> Result {
        auto described = describe_commands(commands);
        described.as_object()["service"] = service;
        return described;
    });
    add("api.ping", [service = m_service](Args const&, Caller const&) -> Result {
        return json::object{{"pong", true}, {"service", service}};
    });
}

void Dispatcher::add(std::string_view name, Handler handler)
{
    m_handlers.insert_or_assign(std::string{name}, std::move(handler));
}

void Dispatcher::add_async(std::string_view name, AsyncHandler handler)
{
    m_async.insert_or_assign(std::string{name}, std::move(handler));
}

void Dispatcher::add_subscription(std::string_view name, SubscribeHandler handler)
{
    m_subs.insert_or_assign(std::string{name}, std::move(handler));
}

bool Dispatcher::handles(std::string_view name) const noexcept
{
    return find_command(m_commands, name) != nullptr &&
           (m_handlers.contains(name) || m_async.contains(name) || m_subs.contains(name));
}

cm::expected<std::pair<CommandSpec const*, Args>, ApiError> Dispatcher::check(Request const& request) const
{
    auto const* command = find_command(m_commands, request.name);
    if (command == nullptr ||
        (!m_handlers.contains(request.name) && !m_async.contains(request.name) && !m_subs.contains(request.name)))
        return cm::unexpected(make_error(code::unknown_command,
            std::format("unknown command '{}' (api.commands lists them)", request.name)));
    if (m_subs.contains(request.name) != (request.op == Op::sub))
        return cm::unexpected(make_error(request.op == Op::sub ? code::unknown_command : code::invalid_argument,
            request.op == Op::sub ? std::format("'{}' is not a subscription (op cmd)", request.name)
                                  : std::format("'{}' is a subscription (op sub)", request.name)));
    auto args = check_args(*command, request.args);
    if (!args)
        return cm::unexpected(std::move(args).error());
    return std::pair<CommandSpec const*, Args>{command, std::move(*args)};
}

void Dispatcher::observe(CommandSpec const& command, Args const& args, Caller const& caller, Result const& result) const
{
    if (!m_observer)
        return;
    auto shown = args.values();
    for (auto const& spec : command.args)
    {
        if (spec.type == ArgType::password)
            shown.erase(spec.name);
    }
    m_observer(command, Args{std::move(shown)}, caller, result);
}

Result Dispatcher::dispatch(Request const& request, Caller const& caller) const
{
    // A subscription lives on a connection: only the API's socket starts and ends one.
    if (request.op != Op::cmd)
        return cm::unexpected(make_error(code::invalid_argument, "sub and unsub: through the API's socket"));
    // A command answered later cannot be waited for here: refused before anything is done (nothing is sent).
    if (m_async.contains(request.name))
        return cm::unexpected(make_error(code::unavailable,
            std::format("{} is answered later: through the API's socket (dispatch_async)", request.name)));
    auto checked = check(request);
    if (!checked)
        return cm::unexpected(std::move(checked).error());
    auto const& [command, args] = *checked;
    auto result = run_safely(m_handlers.find(request.name)->second, args, caller);
    observe(*command, args, caller, result);
    return result;
}

void Dispatcher::dispatch_async(Request const& request, Caller const& caller, Done done) const
{
    auto const async = m_async.find(request.name);
    if (async == m_async.end())
        return done(dispatch(request, caller));
    auto checked = check(request);
    if (!checked)
        return done(cm::unexpected(std::move(checked).error()));
    auto const* command = checked->first;
    auto shared_done = std::make_shared<Done>(std::move(done));
    auto finish = [this, command, args = checked->second, caller, shared_done](Result result) {
        if (!*shared_done)
            return; // answered already: once only
        observe(*command, args, caller, result);
        std::exchange(*shared_done, nullptr)(std::move(result));
    };
    try
    {
        async->second(checked->second, caller, finish);
    }
    catch (...) // a handler that throws (it should not): answered at once, if it did not answer
    {
        finish(cm::unexpected(ApiError{std::string{code::internal}, "unexpected failure"}));
    }
}

void Dispatcher::subscribe(Request const& request, Caller const& caller, Emit emit, Subscribed subscribed) const
{
    auto checked = check(request);
    if (!checked)
        return subscribed(cm::unexpected(std::move(checked).error()), nullptr);
    auto const* command = checked->first;
    auto shared = std::make_shared<Subscribed>(std::move(subscribed));
    auto finish = [this, command, args = checked->second, caller, shared](Result result, Cancel cancel) {
        if (!*shared)
        {
            if (cancel)
                cancel(); // answered already: this one is not kept
            return;
        }
        observe(*command, args, caller, result);
        std::exchange(*shared, nullptr)(std::move(result), std::move(cancel));
    };
    try
    {
        m_subs.find(request.name)->second(checked->second, caller, std::move(emit), finish);
    }
    catch (...) // a handler that throws (it should not): answered at once, if it did not answer
    {
        finish(cm::unexpected(ApiError{std::string{code::internal}, "unexpected failure"}), nullptr);
    }
}

std::string Dispatcher::handle_line(std::string_view line, Caller const& caller) const
{
    auto request = parse_request(line);
    if (!request)
        return encode_reply(request.error().id, cm::unexpected(request.error().error));
    return encode_reply(request->id, dispatch(*request, caller));
}

void Dispatcher::handle_line_async(std::string_view line, Caller const& caller,
    std::function<void(std::string)> done) const
{
    auto request = parse_request(line);
    if (!request)
        return done(encode_reply(request.error().id, cm::unexpected(request.error().error)));
    dispatch_async(*request, caller, [id = request->id, done = std::move(done)](Result result) {
        done(encode_reply(id, result));
    });
}

} // namespace cm::admin
