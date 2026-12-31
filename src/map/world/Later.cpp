// SPDX-License-Identifier: MIT
#include "map/world/Later.h"

#include "map/world/Death.h"
#include "map/world/Fighting.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace cm::map::world
{

namespace
{

struct Flying
{
    std::uint64_t deadline = 0;
    EntityRef from;
    std::optional<Life> life; // of whom it is for, then; nothing: it is no player
    SentSpell sent;
    Land land = nullptr;
};
struct Awaited // of whom they are for: they go with it when it leaves the map
{
    std::vector<Flying> all;
};

std::optional<Life> its_life(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Player>(who) ? std::optional{life_of(m, who)} : std::nullopt;
}

void arrive(MapCopy& m, entt::entity on, Deadline const& deadline)
{
    auto* const awaited = m.registry().try_get<Awaited>(on);
    if (awaited == nullptr)
        return;
    auto const at = std::ranges::find(awaited->all, deadline.number, &Flying::deadline);
    if (at == awaited->all.end())
        return;
    auto const one = *at;
    awaited->all.erase(at); // before it lands: it may send others
    auto const from = m.find(one.from);
    if (from == entt::null || one.life != its_life(m, on) || (one.sent.harmful && from != on && !may_strike(m, from, on)))
        return;
    one.land(m, from, on, one.sent);
}

} // namespace

void send_later(MapCopy& m, entt::entity from, entt::entity on, Clock::time_point at, SentSpell const& sent, Land land)
{
    auto const number = m.later(at, on, &arrive);
    m.registry().get_or_emplace<Awaited>(on).all.push_back({.deadline = number, .from = m.ref(from), .life = its_life(m, on), .sent = sent, .land = land});
}

std::size_t on_their_way_to(MapCopy const& m, entt::entity who)
{
    auto const* const awaited = m.registry().try_get<Awaited>(who);
    return awaited == nullptr ? 0 : awaited->all.size();
}

} // namespace cm::map::world
