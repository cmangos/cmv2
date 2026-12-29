// SPDX-License-Identifier: MIT
// `cm status`: every service asked at once, then one view. One that does not answer is shown so, without hiding the others.
#include "cli/Cli.h"

#include <cm/admin/Client.h>
#include <cm/admin/Socket.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>

#include <boost/json/array.hpp>

#include <algorithm>
#include <format>
#include <vector>

namespace cm::cli
{

namespace json = boost::json;
using State = ServiceState::State;

namespace
{

std::string text_in(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    return value != nullptr && value->is_string() ? link::printable_text(std::string_view{value->get_string()}) : std::string{};
}

bool flag_in(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    return value != nullptr && value->is_bool() && value->get_bool();
}

std::string summary(ServiceState const& state)
{
    if (state.state != State::running)
        return std::format("{} ({})", to_string(state.state), state.detail);
    std::string out = "running";
    if (auto const version = text_in(state.status, "version"); !version.empty())
        out += std::format(", {}", version); // "cm 0.0.1"
    if (auto const* pid = state.status.if_contains("pid"); pid != nullptr && pid->is_int64())
        out += std::format(", pid {}", pid->get_int64());
    if (auto const* uptime = state.status.if_contains("uptime"); uptime != nullptr && uptime->is_int64())
        out += std::format(", up {}", admin::format_duration(uptime->get_int64()));
    return out;
}

// What the supervisor knows of a service, when it is not simply ready: held, crashed, starting...
std::string known_of(json::object const& supervisor, std::string_view service)
{
    auto const* services = supervisor.if_contains("services");
    if (services == nullptr || !services->is_array())
        return {};
    for (auto const& one : services->get_array())
        if (auto const* entry = one.if_object(); entry != nullptr && text_in(*entry, "service") == service)
        {
            if (flag_in(*entry, "held"))
                return std::format("held stopped: cm service start {}", service);
            auto const state = text_in(*entry, "state");
            auto const detail = text_in(*entry, "detail");
            if (state == "ready")
                return {};
            return detail.empty() || detail == state ? state : std::format("{}: {}", state, detail);
        }
    return {};
}

// The server runs without the data of a client, and players see their characters: it must be said that no more is possible.
std::string what_lacks(json::array const& lacks)
{
    std::string out;
    for (auto const& one : lacks)
        if (auto const* entry = one.if_object())
            out += std::format("No character can be created on the realms of {}: {}\n", text_in(*entry, "version"), text_in(*entry, "why_not"));
    return out;
}

} // namespace

std::string_view to_string(State state) noexcept
{
    switch (state)
    {
    case State::running:
        return "running";
    case State::not_running:
        return "not running";
    case State::unreachable:
        return "unreachable";
    case State::no_answer:
        return "no answer";
    case State::error:
        return "error";
    }
    return "?";
}

std::array<ServiceState, admin::all_services.size()> gather_status(
    std::filesystem::path const& data_dir, std::chrono::milliseconds timeout)
{
    std::array<ServiceState, admin::all_services.size()> states{};
    std::vector<admin::Exchange> exchanges;
    std::vector<ServiceState*> asked; // of each exchange
    for (std::size_t i = 0; i < states.size(); ++i)
    {
        auto& state = states[i];
        state.service = admin::all_services[i];
        state.socket = admin::socket_path(data_dir, state.service);
        auto const shown = cm::paths::to_utf8(state.socket);
        switch (admin::probe_socket(state.socket))
        {
        case admin::SocketState::answers:
            exchanges.push_back({state.socket, admin::to_string(state.service), admin::encode_request(admin::Request{1, "status", {}})});
            asked.push_back(&state);
            break;
        case admin::SocketState::absent:
            state.detail = std::format("no socket {}", shown);
            break;
        case admin::SocketState::stale:
            state.detail = std::format("nobody listens on {}: it stopped", shown);
            break;
        case admin::SocketState::refused:
            state.state = State::unreachable;
            state.detail = std::format("{} cannot be reached: run this as the user of the server", shown);
            break;
        case admin::SocketState::not_socket:
            state.state = State::unreachable;
            state.detail = std::format("{} is not a socket", shown);
            break;
        }
    }
    admin::exchange_all(exchanges, timeout);
    for (std::size_t i = 0; i < exchanges.size(); ++i)
    {
        auto& state = *asked[i];
        auto const& exchange = exchanges[i];
        if (!exchange.reply)
        {
            // It answered a moment ago: it stopped in between, or it is stuck.
            state.state = exchange.connected ? State::no_answer : State::not_running;
            state.detail = exchange.reply.error();
            continue;
        }
        auto const reply = admin::parse_reply(*exchange.reply);
        if (!reply || !reply->result)
        {
            state.state = State::error;
            state.detail = !reply ? std::format("unreadable reply: {}", reply.error())
                                  : std::format("{} ({})", reply->result.error().message, reply->result.error().code);
            continue;
        }
        if (auto const* object = reply->result->if_object())
            state.status = *object;
        state.state = State::running;
    }
    return states;
}

json::object status_json(std::filesystem::path const& data_dir, std::span<const ServiceState> states)
{
    json::object services;
    for (auto const& state : states)
    {
        std::string name{to_string(state.state)};
        std::ranges::replace(name, ' ', '_');
        json::object entry{{"state", name}, {"socket", cm::paths::to_utf8(state.socket)}};
        if (state.state == State::running)
            entry["status"] = state.status;
        else
            entry["detail"] = state.detail;
        services[admin::to_string(state.service)] = std::move(entry);
    }
    return json::object{{"data_dir", cm::paths::to_utf8(data_dir)}, {"services", std::move(services)}};
}

std::string render_status(std::filesystem::path const& data_dir, std::span<const ServiceState> states)
{
    json::object supervisor;
    for (auto const& state : states)
        if (state.service == admin::Service::supervisor)
            supervisor = state.status;

    auto out = std::format("The server on {}:\n", cm::paths::to_utf8(data_dir));
    for (auto const& state : states)
    {
        auto const name = admin::to_string(state.service);
        auto const known = known_of(supervisor, name);
        out += std::format("  {:<10}  {}{}\n", name, summary(state), known.empty() ? "" : "; " + known);
    }
    for (auto const& state : states)
        if (auto const* lacks = state.status.if_contains("no_creation"); lacks != nullptr && lacks->is_array())
            out += what_lacks(lacks->get_array());
    auto const* reset = supervisor.if_contains("reset");
    if (flag_in(supervisor, "stopping"))
        out += "It is stopping.\n";
    else if (reset != nullptr && reset->is_object() && flag_in(reset->get_object(), "waits_for_administrator"))
        out += "HALTED: the store fell too often. Once its cause is found: cm service resume\n";
    if (std::ranges::any_of(states, [](auto const& state) { return state.state == State::running; }))
        out += "Everything one says of itself: cm status --service <name>\n";
    return out;
}

} // namespace cm::cli
