// SPDX-License-Identifier: MIT
#include "web/server/ServerMap.h"

#include <cm/admin/Services.h>

#include <boost/json/array.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace cm::web
{

namespace json = boost::json;
using admin::Service;

namespace
{

json::object const* object_in(json::object const& from, std::string_view key)
{
    auto const* value = from.if_contains(key);
    return value != nullptr ? value->if_object() : nullptr;
}

json::array const* array_in(json::object const& from, std::string_view key)
{
    auto const* value = from.if_contains(key);
    return value != nullptr ? value->if_array() : nullptr;
}

std::string_view text_in(json::object const& from, std::string_view key)
{
    auto const* value = from.if_contains(key);
    auto const* text = value != nullptr ? value->if_string() : nullptr;
    return text != nullptr ? std::string_view{*text} : std::string_view{};
}

std::optional<std::int64_t> number_in(json::object const& from, std::string_view key)
{
    auto const* value = from.if_contains(key);
    auto const* number = value != nullptr ? value->if_int64() : nullptr;
    return number != nullptr ? std::optional{*number} : std::nullopt;
}

void copy(json::object& to, json::object const& from, std::initializer_list<std::string_view> keys)
{
    for (auto const key : keys)
        if (auto const* value = from.if_contains(key))
            to[key] = *value;
}

std::string_view to_string(Seen::Answer answer) noexcept
{
    switch (answer)
    {
    case Seen::Answer::none_yet: break;
    case Seen::Answer::fresh: return "fresh";
    case Seen::Answer::silent: return "silent";
    case Seen::Answer::away: return "away";
    }
    return "none_yet";
}

Seen const& of(AllSeen const& seen, Service service)
{
    return *std::ranges::find(seen, service, &Seen::service);
}

bool is_fresh(Seen const& seen) noexcept
{
    return seen.answer == Seen::Answer::fresh;
}

void put_speed(json::object& to, std::optional<double> speed)
{
    if (speed)
        to["per_second"] = std::round(*speed * 10) / 10;
}

// What the supervisor knows of a service, then what the service says itself, which is more recent.
json::object draw_service(Seen const& seen, Seen const& supervisor)
{
    auto const name = admin::to_string(seen.service);
    json::object out{{"name", name}, {"answer", to_string(seen.answer)}};
    if (!is_fresh(seen) && !seen.why.empty())
        out["why"] = seen.why;
    if (auto const* known = array_in(supervisor.data, "services"); known != nullptr && is_fresh(supervisor))
        for (auto const& one : *known)
            if (auto const* entry = one.if_object(); entry != nullptr && text_in(*entry, "service") == name)
            {
                copy(out, *entry, {"state", "held", "given_up", "changed_at", "detail", "failures", "restarts", "link", "history", "memory_alarm"});
                // Zero: it does not run.
                if (auto const pid = number_in(*entry, "pid").value_or(0); pid > 0)
                    out["pid"] = pid;
                if (auto const memory = number_in(*entry, "memory_mb").value_or(0); memory > 0)
                    out["memory_kb"] = memory * 1024;
            }
    if (is_fresh(seen))
    {
        copy(out, seen.data, {"version", "uptime"});
        if (auto const memory = number_in(seen.data, "memory_kb").value_or(0); memory > 0)
            out["memory_kb"] = memory;
        if (!out.contains("state")) // without a supervisor
            copy(out, seen.data, {"state", "pid"});
        copy(out, seen.data, {"pages", "no_creation"});
        if (seen.service == Service::relay)
            if (auto const* players = object_in(seen.data, "clients"))
                copy(out, *players, {"at_characters", "sessions", "turned_away"});
        if (seen.service == Service::map)
        {
            copy(out, seen.data, {"players", "entered"});
            json::array lacks;
            if (auto const* worlds = array_in(seen.data, "worlds"))
                for (auto const& one : *worlds)
                    if (auto const* world = one.if_object(); world != nullptr && !text_in(*world, "lacks").empty())
                        lacks.push_back(json::object{{"name", text_in(*world, "name")}, {"why_not", text_in(*world, "lacks")}});
            if (!lacks.empty())
                out["lacks"] = std::move(lacks);
        }
    }
    return out;
}

// The name of a realm: login has it, even when it does not answer now (the last one it said).
std::string_view name_of_realm(Seen const& login, std::optional<std::int64_t> realm)
{
    if (auto const* known = array_in(login.data, "realms"); known != nullptr && realm)
        for (auto const& one : *known)
            if (auto const* entry = one.if_object(); entry != nullptr && number_in(*entry, "realm") == realm)
                return text_in(*entry, "name");
    return {};
}

// The realms, as login has them (the last it said), and whether the store has their characters at hand.
json::array draw_realms(Seen const& login, Seen const& store)
{
    json::array out;
    auto const* known = array_in(login.data, "realms");
    if (known == nullptr)
        return out;
    auto const* kept = is_fresh(store) ? array_in(store.data, "realms") : nullptr;
    for (auto const& one : *known)
    {
        auto const* entry = one.if_object();
        if (entry == nullptr)
            continue;
        json::object row;
        copy(row, *entry, {"realm", "name", "expansion", "type", "address", "open", "online", "state", "players", "max_players", "allowed_security", "motd"});
        if (kept != nullptr)
            for (auto const& other : *kept)
                if (auto const* of_store = other.if_object(); of_store != nullptr && number_in(*of_store, "realm") == number_in(*entry, "realm"))
                    copy(row, *of_store, {"ready", "why_not"});
        if (auto const door = text_in(*entry, "no_door"); !door.empty() && !row.contains("why_not"))
            row["why_not"] = door;
        out.push_back(std::move(row));
    }
    return out;
}

json::object draw_supervisor(Seen const& seen)
{
    json::object out{{"name", "supervisor"}, {"answer", to_string(seen.answer)}};
    if (!is_fresh(seen))
    {
        if (!seen.why.empty())
            out["why"] = seen.why;
        return out;
    }
    auto const* stopping = seen.data.if_contains("stopping");
    out["state"] = stopping != nullptr && stopping->is_bool() && stopping->get_bool() ? "stopping" : "ready";
    copy(out, seen.data, {"version", "pid", "uptime", "memory_kb", "started_at"});
    if (auto const* reset = object_in(seen.data, "reset"))
    {
        json::object shown;
        copy(shown, *reset, {"state", "era", "recent_falls", "waits_for_administrator", "last"});
        out["reset"] = std::move(shown);
    }
    return out;
}

} // namespace

std::optional<double> ServerMap::speed(std::string const& name, Seen const& seen, std::int64_t value)
{
    auto const pid = number_in(seen.data, "pid").value_or(0);
    auto& before = m_counters[name];
    if (before.at == seen.at)
        return before.speed; // the same answer
    std::chrono::duration<double> const passed = seen.at - before.at;
    before.speed = before.pid == pid && pid != 0 && value >= before.value ? std::optional{static_cast<double>(value - before.value) / passed.count()}
                                                                         : std::nullopt;
    before.pid = pid;
    before.value = value;
    before.at = seen.at;
    return before.speed;
}

// Those of a service that does not answer stay, with nothing said of their health: the last known.
json::array ServerMap::databases(AllSeen const& seen)
{
    json::array out;
    auto const with_writer = [this](json::object& row, Seen const& owner, json::object const& writer, std::string const& name) {
        if (!is_fresh(owner))
            return;
        copy(row, writer, {"health", "waiting", "failed", "retries", "reason", "detail"});
        auto const committed = number_in(writer, "committed");
        if (!committed)
            return;
        put_speed(row, speed(name, owner, *committed));
        if (number_in(writer, "commit_us_p50").value_or(0) > 0) // no time is measured before the first write
            copy(row, writer, {"commit_us_p50", "commit_us_p99"});
    };
    for (auto const& owner : seen)
    {
        auto const service = std::string{admin::to_string(owner.service)};
        if (auto const* several = array_in(owner.data, "databases"))
        {
            for (auto const& one : *several)
            {
                auto const* base = one.if_object();
                if (base == nullptr)
                    continue;
                auto const place = std::string{text_in(*base, "database")};
                auto const* common = base->if_contains("common");
                bool const is_common = common != nullptr && common->is_bool() && common->get_bool();
                json::object row{{"owner", service}, {"path", place}, {"common", is_common}};
                row["engine"] = place.starts_with("mysql://") ? "MySQL" : place.starts_with("postgresql://") ? "PostgreSQL" : "SQLite";
                with_writer(row, owner, *base, std::format("{} {}", service, place));
                json::array realms;
                if (auto const* all = array_in(owner.data, "realms"))
                    for (auto const& realm : *all)
                        if (auto const* entry = realm.if_object();
                            entry != nullptr && text_in(*entry, "database") == (is_common ? std::string_view{"common"} : std::string_view{place}))
                        {
                            json::object shown;
                            copy(shown, *entry, {"realm", "expansion"});
                            if (auto const name = name_of_realm(of(seen, Service::login), number_in(*entry, "realm")); !name.empty())
                                shown["name"] = name;
                            if (is_fresh(owner))
                                copy(shown, *entry, {"ready", "why_not"});
                            realms.push_back(std::move(shown));
                        }
                row["realms"] = std::move(realms);
                out.push_back(std::move(row));
            }
            continue;
        }
        auto const* base = object_in(owner.data, "database");
        if (base == nullptr)
            continue; // it has none
        json::object row{{"owner", service}};
        copy(row, *base, {"engine", "path"});
        if (auto const* writer = object_in(owner.data, "writer"))
            with_writer(row, owner, *writer, service);
        out.push_back(std::move(row));
    }
    return out;
}

json::object ServerMap::draw(AllSeen const& seen)
{
    auto const& supervisor = of(seen, Service::supervisor);
    json::object out{{"period_ms", std::int64_t{m_period.count()}}, {"supervisor", draw_supervisor(supervisor)}};
    json::array services;
    for (auto const service : admin::all_services)
        if (service != Service::supervisor)
            services.push_back(draw_service(of(seen, service), supervisor));
    out["services"] = std::move(services);
    out["databases"] = databases(seen);

    auto const& login = of(seen, Service::login);
    auto const& store = of(seen, Service::store);
    if (login.data.contains("realms"))
        out["realms"] = draw_realms(login, store);
    if (auto const* clients = object_in(login.data, "clients"); clients != nullptr && is_fresh(login))
    {
        json::object shown;
        copy(shown, *clients, {"address", "port", "not_listening"});
        if (auto const open = number_in(*clients, "open_connections"))
            shown["open"] = *open;
        if (auto const* counters = object_in(*clients, "counters"))
        {
            copy(shown, *counters, {"connections", "logins", "reconnects", "wrong_passwords", "refused"});
            put_speed(shown, speed("clients", login, number_in(*counters, "connections").value_or(0)));
        }
        if (auto const* admission = object_in(*clients, "admission"))
            copy(shown, *admission, {"pending", "waiting"});
        out["clients"] = std::move(shown);
    }

    // Both ends say it; one that does not answer says nothing.
    auto const says = [](Seen const& one, std::string_view other) { return is_fresh(one) ? text_in(one.data, other) : std::string_view{}; };
    auto const between = [&](Seen const& one, std::string_view its_name, Seen const& other, std::string_view other_name) {
        auto const by_one = says(one, other_name);
        auto const by_other = says(other, its_name);
        if (by_one.empty() && by_other.empty())
            return "unknown";
        return (by_one.empty() || by_one == "connected") && (by_other.empty() || by_other == "connected") ? "up" : "down";
    };
    out["login_store"] = between(login, "login", store, "store");
    out["login_relay"] = between(login, "login", of(seen, Service::relay), "relay");
    out["relay_map"] = between(of(seen, Service::relay), "relay", of(seen, Service::map), "map");
    return out;
}

} // namespace cm::web
