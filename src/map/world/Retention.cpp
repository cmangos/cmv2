// SPDX-License-Identifier: MIT
#include "map/world/Retention.h"

#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>

namespace cm::map::world
{

namespace
{

struct Held // of a player, in its order
{
    struct One
    {
        client::Opcode opcode{};
        Bytes body;
        std::vector<std::uint64_t> to; // those who saw it then
        Clock::time_point due;
    };
    std::vector<One> all;
};

// Those that are due by `until`, and no other after the first that is not.
void send_until(MapCopy& m, entt::entity who, Clock::time_point until)
{
    auto* const held = m.registry().try_get<Held>(who);
    if (held == nullptr)
        return;
    auto const end = std::ranges::find_if(held->all, [&](Held::One const& one) { return one.due > until; });
    for (auto it = held->all.begin(); it != end; ++it)
        if (!it->to.empty())
            m.send(std::move(it->to), it->opcode, std::move(it->body));
    held->all.erase(held->all.begin(), end);
}

} // namespace

void tell_in_order(MapCopy& m, entt::entity who, client::Opcode opcode, Bytes body, bool departs)
{
    auto to = watchers(m, who, false);
    if (to.empty())
        return;
    auto& shared = m.shared();
    auto* const held = m.registry().try_get<Held>(who);
    bool const waits = held != nullptr && !held->all.empty();
    departs = departs && shared.rules.margin.count() > 0;
    if (!departs && !waits)
        return m.send(std::move(to), opcode, std::move(body));
    auto const due = departs ? m.now() + shared.rules.margin : held->all.back().due;
    m.registry().get_or_emplace<Held>(who).all.push_back({.opcode = opcode, .body = std::move(body), .to = std::move(to), .due = due});
    if (departs)
        shared.departures.emplace_back(due, static_cast<Guid>(m.ref(who).guid));
}

void let_go(MapCopy& m, entt::entity who)
{
    send_until(m, who, Clock::time_point::max());
}

void withhold(MapCopy& m, entt::entity who, std::uint64_t session)
{
    if (auto* const held = m.registry().try_get<Held>(who))
        for (auto& one : held->all)
            std::erase(one.to, session);
}

void release_due(Shared& shared)
{
    while (!shared.departures.empty() && shared.departures.front().first <= shared.now)
    {
        auto const guid = shared.departures.front().second;
        shared.departures.pop_front();
        auto const at = shared.players.find(guid); // it may be out, or elsewhere: what it held went with it
        if (at != shared.players.end())
            if (auto const entity = at->second->find(guid); entity != entt::null)
                send_until(*at->second, entity, shared.now);
    }
}

std::optional<Clock::time_point> next_due(Shared const& shared)
{
    return shared.departures.empty() ? std::nullopt : std::optional{shared.departures.front().first};
}

} // namespace cm::map::world
