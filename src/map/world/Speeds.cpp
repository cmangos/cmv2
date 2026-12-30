// SPDX-License-Identifier: MIT
#include "map/world/Speeds.h"

#include "game/client/packets/Speeds.h"
#include "game/client/packets/Update.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Retention.h"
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
    std::array<float, 8> told = client::Movement{}.speeds; // to the others
    std::uint64_t patience = 0; // the last deadline: what its client has not obeyed by then is told all the same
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

// The others learn of a speed when its client goes at it, with the place it says it has then, as the official servers do: told earlier, with the
// last place that is known, they would see it go back there.
void tell_pace(MapCopy& m, entt::entity who, client::PaceOpcodes const& one)
{
    auto& speeds = m.registry().get<Speeds>(who);
    auto const i = static_cast<std::size_t>(one.pace);
    if (speeds.told.at(i) == speeds.now.at(i))
        return;
    speeds.told.at(i) = speeds.now.at(i);
    tell_in_order(m, who, one.told, client::write_pace_told(m.ref(who).guid, motion_now(m, who), speeds.now.at(i)), false);
}

void tell_all_paces(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (m.registry().get<Speeds>(who).patience != deadline.number)
        return; // ordered again since
    for (auto const& one : client::pace_opcodes)
        if (client::present(one.order))
            tell_pace(m, who, one);
}

// A client that says another speed than the last one it was ordered: it obeys an older order, or did not tell the truth. What it says of its
// place is what counts.
void on_ack(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_pace_ack(packet.body);
    if (!ack || ack->order.guid != m.ref(who).guid)
        return;
    auto const& one = *std::ranges::find(client::pace_opcodes, client::find_opcode(packet.number).value(), &client::PaceOpcodes::ack);
    bool const news = at(m.registry().get<Speeds>(who).told, one.pace) != at(m.registry().get<Speeds>(who).now, one.pace);
    if (!stands_rooted(m, who))
        move(m, who, ack->movement, client::Opcode::MSG_MOVE_HEARTBEAT, !news); // the speed that is told says its place too
    tell_pace(m, who, one);
}

void land(MapCopy& m, entt::entity who)
{
    auto& speeds = m.registry().get_or_emplace<Speeds>(who);
    speeds.told = speeds.now; // in its creation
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
    {
        speeds.told = now; // its creation will say it
        return;
    }
    auto const guid = m.ref(who).guid;
    bool ordered = false;
    for (auto const& one : client::pace_opcodes)
    {
        if (at(before, one.pace) == at(now, one.pace) || !client::present(one.order))
            continue;
        m.send(who, one.order, client::write_pace_order(one.pace, {.order = {.guid = guid, .counter = next_order(m, who)}, .speed = at(now, one.pace)}));
        ordered = true;
    }
    if (ordered)
        speeds.patience = m.later(m.now() + m.shared().rules.order, who, &tell_all_paces);
}

void speeds(Subjects& to)
{
    for (auto const& one : client::pace_opcodes)
        to.packet(one.ack, &on_ack);
    to.carries<Speeds>();
    to.lands(&land);
}

} // namespace cm::map::world
