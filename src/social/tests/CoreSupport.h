// SPDX-License-Identifier: MIT
// A realm without network: ports that record what the relays are handed, and players to announce.
#pragma once

#include "social/core/Realm.h"

#include <cm/link/msg/SocialMap.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cm::social::test
{

namespace msg = link::msg;
using namespace std::chrono_literals;

// A relay's link that takes everything, unless `full` (its queue then reports `queued_bytes`).
class RecordingPort final : public RelayPort
{
public:
    std::vector<Event> sent;
    std::size_t queued_bytes = 0;
    bool refuse = false;

    [[nodiscard]] std::size_t queued(link::Priority) const override { return queued_bytes; }
    bool send(Event const& event) override
    {
        if (refuse)
            return false;
        sent.push_back(event);
        return true;
    }

    template <class T>
    [[nodiscard]] std::vector<T> all() const
    {
        std::vector<T> out;
        for (auto const& event : sent)
        {
            if (auto const* typed = std::get_if<T>(&event))
                out.push_back(*typed);
        }
        return out;
    }
};

// What an add-on sends.
inline std::vector<std::uint8_t> raw(std::string_view text)
{
    return {text.begin(), text.end()};
}

// The sessions of those an event is for.
inline std::vector<std::uint64_t> sessions_of(auto const& event)
{
    std::vector<std::uint64_t> out;
    for (auto const& one : event.to)
        out.push_back(one.session);
    return out;
}

inline msg::PlayerPresence player(std::uint32_t guid, std::uint32_t account, std::string name, msg::Route route,
                                  std::uint64_t epoch = 1)
{
    msg::PlayerPresence out;
    out.character = guid;
    out.account = account;
    out.route = route;
    out.epoch = epoch;
    out.facts.name = std::move(name);
    out.facts.level = 70;
    out.facts.zone = 12;
    out.facts.languages = {7};
    return out;
}

// The game data have the shape of the client's, not its content.
inline constexpr std::uint32_t general = 1;
inline constexpr std::uint32_t trade = 2;
inline constexpr std::uint32_t local_defense = 22;
inline constexpr std::uint32_t world_defense = 23;
inline constexpr std::uint32_t lfg = 26;
inline constexpr std::uint32_t city = 3459;
inline constexpr std::uint32_t capital_a = 1519; // a capital, and a city's zone
inline constexpr std::uint32_t capital_b = 1637;
inline constexpr std::uint32_t field = 12; // neither
inline constexpr std::uint32_t field_2 = 40;

inline msg::SocialGameData game_data()
{
    msg::SocialGameData data;
    data.expansion = link::Expansion::tbc;
    data.source = "written by hand";
    data.city = city;
    data.channels = {
        {general, 0x3, {"General - %s", "General", "Général - %s", "Général"}},
        {trade, 0x3B, {"Trade - %s", "Trade"}},
        {local_defense, 0x10003, {"LocalDefense - %s", "LocalDefense"}},
        {world_defense, 0x10004, {"WorldDefense"}},
        {lfg, 0x40001, {"LookingForGroup"}},
    };
    data.capitals = {capital_a, capital_b};
    data.city_zones = {capital_a, capital_b};
    return data;
}

inline constexpr ProcessId relay_a = 3001;
inline constexpr ProcessId relay_b = 3002;
inline constexpr ProcessId map_1 = 2001;
inline constexpr ProcessId map_2 = 2002;

// A realm of 2.4.3, its two relays, and what is known of its accounts.
struct World
{
    RealmLimits limits = [] {
        RealmLimits out;
        out.chat = {.wait = 2s, .resume = 30s, .wait_messages = 100};
        out.channels.owner_wait = 5s;
        return out;
    }();
    Distributor distributor;
    Accounts accounts;
    std::unique_ptr<Realm> realm;
    std::shared_ptr<RecordingPort> a = std::make_shared<RecordingPort>();
    std::shared_ptr<RecordingPort> b = std::make_shared<RecordingPort>();
    Clock::time_point now = Clock::now();

    World()
    {
        distributor.attach(relay_a, a);
        distributor.attach(relay_b, b);
        start();
    }
    // Its service starts: nothing is known any more.
    void start()
    {
        realm = std::make_unique<Realm>(RealmId{1}, distributor, accounts, limits);
        realm->rules.expansion = link::Expansion::tbc;
        realm->channels.set_resuming(true);
        a->sent.clear();
        b->sent.clear();
    }
    void set_account(AccountId account, std::uint8_t security, std::chrono::seconds mute = {}, Clock::time_point at = Clock::now())
    {
        accounts.set({.account = account, .security = security, .mute_remaining_s = static_cast<std::uint32_t>(mute.count())}, at);
    }
    void enter(ProcessId map, msg::PlayerPresence const& p, bool login = true)
    {
        Presence::Changes changes;
        realm->presence.enter(map, p, now, changes, login);
        realm->apply(changes, now);
    }
    void leave(ProcessId map, Guid guid, Epoch epoch, msg::LeaveReason why = msg::LeaveReason::logout)
    {
        Presence::Changes changes;
        realm->presence.leave(map, guid, epoch, why, now, changes);
        realm->apply(changes, now);
    }
};

} // namespace cm::social::test
