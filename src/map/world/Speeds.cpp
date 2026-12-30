// SPDX-License-Identifier: MIT
#include "map/world/Speeds.h"

#include "game/client/packets/Speeds.h"
#include "game/client/packets/Update.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>

namespace cm::map::world
{

using client::Pace;

namespace
{

// The kinds of aura, by the clients' numbers.
constexpr std::uint16_t faster = 31;        // the best of them counts
constexpr std::uint16_t faster_mounted = 32;
constexpr std::uint16_t slower = 33;        // the worst of them
constexpr std::uint16_t faster_swimming = 58;
constexpr std::uint16_t mounted = 78;
constexpr std::uint16_t always_faster = 129; // these add up...
constexpr std::uint16_t always_faster_mounted = 130;
constexpr std::uint16_t also_faster = 171;   // ...or the best of these

struct Speeds
{
    std::array<float, 8> now = client::Movement{}.speeds;
};

float at(std::array<float, 8> const& speeds, Pace pace)
{
    return speeds.at(static_cast<std::size_t>(pace));
}

std::array<float, 8> made(MapCopy const& m, entt::entity who)
{
    std::int32_t best = 0;
    std::int32_t best_mounted = 0;
    std::int32_t best_swimming = 0;
    std::int32_t worst = 0;
    std::int32_t added = 0;
    std::int32_t added_mounted = 0;
    std::int32_t best_other = 0;
    bool rides = false;
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !acts(m, who, aura, *spell))
            continue;
        for (std::size_t i = 0; i < 3; ++i)
        {
            if ((aura.effects >> i & 1U) == 0)
                continue;
            auto const amount = aura.amounts.at(i) * aura.stacks;
            switch (spell->effect_aura.at(i))
            {
            case faster: best = std::max(best, amount); break;
            case faster_mounted: best_mounted = std::max(best_mounted, amount); break;
            case faster_swimming: best_swimming = std::max(best_swimming, amount); break;
            case slower: worst = std::min(worst, amount); break;
            case always_faster: added += amount; break;
            case always_faster_mounted: added_mounted += amount; break;
            case also_faster: best_other = std::max(best_other, amount); break;
            case mounted: rides = true; break;
            default: break;
            }
        }
    }
    auto const percent = [](std::int32_t value) { return static_cast<float>(100 + value) / 100.0F; };
    auto const run = rides ? percent(best_mounted) * percent(added_mounted) : percent(best) * percent(std::max(added, best_other));
    auto const slow = percent(std::max(worst, -99));
    auto out = client::Movement{}.speeds;
    out.at(static_cast<std::size_t>(Pace::run)) *= run * slow;
    out.at(static_cast<std::size_t>(Pace::swim)) *= percent(best_swimming) * slow;
    return out;
}

// A client that goes at another speed than that one: it obeys later orders, or did not tell the truth. What it says of its place is what counts.
void on_ack(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_pace_ack(packet.body);
    if (!ack || ack->order.guid != m.ref(who).guid)
        return;
    if (!stands_rooted(m, who))
        move(m, who, ack->movement, client::Opcode::MSG_MOVE_HEARTBEAT, true);
}

void land(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Speeds>(who))
        m.registry().emplace<Speeds>(who);
}

} // namespace

std::array<float, 8> speeds_of(MapCopy const& m, entt::entity who)
{
    auto const* const speeds = m.registry().try_get<Speeds>(who);
    return speeds == nullptr ? client::Movement{}.speeds : speeds->now;
}

void refresh_speeds(MapCopy& m, entt::entity who)
{
    auto const now = made(m, who);
    auto& speeds = m.registry().get_or_emplace<Speeds>(who);
    auto const before = std::exchange(speeds.now, now);
    if (!m.registry().all_of<Motion>(who))
        return; // its creation will say it
    auto const guid = m.ref(who).guid;
    for (auto const& one : client::pace_opcodes)
    {
        if (at(before, one.pace) == at(now, one.pace) || !client::present(one.order))
            continue;
        m.send(who, one.order, client::write_pace_order(one.pace, {.order = {.guid = guid, .counter = next_order(m, who)}, .speed = at(now, one.pace)}));
        m.send(watchers(m, who, false), one.told, client::write_pace_told(guid, motion_now(m, who), at(now, one.pace)));
    }
}

void speeds(Subjects& to)
{
    for (auto const& one : client::pace_opcodes)
        to.packet(one.ack, &on_ack);
    to.carries<Speeds>();
    to.lands(&land);
}

} // namespace cm::map::world
