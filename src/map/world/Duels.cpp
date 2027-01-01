// SPDX-License-Identifier: MIT
#include "map/world/Duels.h"

#include "game/client/packets/Chat.h"
#include "game/client/packets/Duels.h"
#include "map/world/Aboard.h"
#include "map/world/Auras.h"
#include "map/world/ComboPoints.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Flights.h"
#include "map/world/Objects.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Spells.h"
#include "map/world/Subjects.h"
#include "map/world/Swings.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using rules::Rule;
using spells::CastResult;
using namespace std::chrono_literals;

namespace
{

constexpr auto between_looks = 1s;
constexpr std::uint32_t duels_allowed = 0x40; // AreaTable's flags
constexpr std::uint32_t begs = 7267;

struct Duel // of each of the two
{
    enum class Phase : std::uint8_t
    {
        asked,
        counting,
        fought,
    };
    EntityRef with;
    EntityRef flag;
    bool asked_for_it = false;
    Phase phase = Phase::asked;
    std::uint64_t deadline = 0; // the only one that counts
    std::optional<Clock::time_point> out_since;
};

enum class End : std::uint8_t
{
    called_off,
    lost,
    fled,
};

bool allowed_at(MapCopy const& m, Place const& at)
{
    auto const& shared = m.shared();
    auto const* const terrain = shared.tables->terrain(shared.version);
    auto const area = terrain == nullptr ? 0U : terrain->at(m.key().map, at.x, at.y, at.z).area;
    auto const* const its = area == 0 ? nullptr : shared.tables->areas(shared.version).find(area);
    return its == nullptr || (its->flags & duels_allowed) != 0;
}

void take_harm_of(MapCopy& m, entt::entity who, std::uint64_t by)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (aura.origin == Aura::Origin::cast && aura.harmful && aura.caster == by)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

// `loser`: who gave up, fled or was struck down; either of the two when it is called off. In the order of the official servers: over, the harm taken away,
// it begs, the blow, the flag goes, the winner is named.
// 1.12.1's client picks an animation when it hears of the aura, before it knows that this one kneels: it does so at the next one it picks, from where the one
// before was. It knelt late, or got up in the middle and began again, with the official servers too. The same gesture just before, and the root behind the
// fields, have it kneel once, from the start, whoever looks on.
void kneel_at_once(MapCopy& m, entt::entity who)
{
    constexpr std::uint32_t beg = 20;
    m.send(watchers(m, who, true), Opcode::SMSG_EMOTE, client::write_emote({.emote = beg, .unit = m.ref(who).guid}));
    root_behind_the_fields(m, who);
}

void end(MapCopy& m, entt::entity loser, End how, std::function<void()> const& the_blow = {})
{
    auto& r = m.registry();
    auto const duel = r.get<Duel>(loser);
    auto const winner = m.find(duel.with);
    bool const fought = how != End::called_off;
    auto const both = std::array{loser, winner};
    for (auto const one : both)
        m.send(one, Opcode::SMSG_DUEL_COMPLETE, client::write_duel_complete(fought));
    for (auto const one : both)
        r.remove<Duel>(one);
    if (fought)
    {
        take_harm_of(m, loser, m.ref(winner).guid);
        take_harm_of(m, winner, m.ref(loser).guid);
        stop_fighting(m, winner); // the other one stays in combat for the time it takes
        for (auto const one : both)
        {
            if (combo_points(m, one, one == loser ? winner : loser) != 0)
                lose_combo_points(m, one);
            cancel_attack(m, one);
        }
        if (how == End::lost)
        {
            if (client::before(link::Expansion::tbc))
                kneel_at_once(m, loser);
            cast_by_itself(m, loser, begs);
        }
        if (the_blow)
            the_blow();
    }
    for (auto const one : both)
    {
        m.set_guid(one, Field::PLAYER_DUEL_ARBITER, 0, m.by(one));
        m.set(one, Field::PLAYER_DUEL_TEAM, 0, m.by(one));
    }
    auto const flag = m.find(duel.flag);
    if (flag != entt::null)
        play_its_end(m, flag);
    if (fought)
    {
        auto const name = [&](entt::entity one) { return std::string_view{r.get<Character>(one).identity.name}; };
        auto to = watchers(m, loser, true);
        if (auto const its = r.get<Client>(winner).session; !std::ranges::contains(to, its)) // the other one fled out of its sight
            to.push_back(its);
        m.send(std::move(to), Opcode::SMSG_DUEL_WINNER, client::write_duel_winner(how == End::fled, name(winner), name(loser)));
    }
    if (flag != entt::null)
        m.remove(flag);
}

// Whoever leaves its map, the world or its life in the middle of one.
void leave(MapCopy& m, entt::entity who)
{
    if (auto const* const duel = m.registry().try_get<Duel>(who))
        end(m, who, duel->phase == Duel::Phase::fought ? End::fled : End::called_off);
}

void look_at_the_flag(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const duel = m.registry().try_get<Duel>(who);
    if (duel == nullptr || duel->deadline != deadline.number)
        return;
    if (life_of(m, who) != Life::alive)
        return leave(m, who);
    auto const& flag = m.registry().get<Object>(m.find(duel->flag)).placed;
    Place const at{.x = flag.x, .y = flag.y, .z = flag.z};
    if (!duel->out_since && !within(m.place(who), at, yards_of(m, Rule::duel_leave_distance)))
    {
        duel->out_since = m.now();
        m.send(who, Opcode::SMSG_DUEL_OUTOFBOUNDS, {});
    }
    else if (duel->out_since && within(m.place(who), at, std::min(yards_of(m, Rule::duel_return_distance), yards_of(m, Rule::duel_leave_distance))))
    {
        duel->out_since.reset();
        m.send(who, Opcode::SMSG_DUEL_INBOUNDS, {});
    }
    else if (duel->out_since && m.now() - *duel->out_since >= time_of(m, Rule::duel_return_time))
        return end(m, who, End::fled);
    duel->deadline = m.later(m.now() + between_looks, who, &look_at_the_flag);
}

void begin(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const its = m.registry().try_get<Duel>(who);
    if (its == nullptr || its->deadline != deadline.number)
        return;
    for (auto const one : {who, m.find(its->with)})
    {
        auto& duel = m.registry().get<Duel>(one);
        duel.phase = Duel::Phase::fought;
        m.set(one, Field::PLAYER_DUEL_TEAM, duel.asked_for_it ? 1 : 2, m.by(one));
        duel.deadline = m.later(m.now() + between_looks, one, &look_at_the_flag);
    }
}

void give_up_waiting(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const duel = m.registry().try_get<Duel>(who); duel != nullptr && duel->deadline == deadline.number)
        end(m, who, End::called_off);
}

Duel* named(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const flag = client::read_duel_answer(packet.body);
    auto* const duel = m.registry().try_get<Duel>(who);
    return flag && duel != nullptr && duel->flag.guid == *flag ? duel : nullptr;
}

void on_accepted(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto* const duel = named(m, who, packet);
    if (duel == nullptr || duel->asked_for_it || duel->phase != Duel::Phase::asked)
        return; // who asked says so by itself
    auto const other = m.find(duel->with);
    if (is_flying(m, who) || is_flying(m, other) || is_aboard(m, who) || is_aboard(m, other))
        return end(m, who, End::called_off);
    duel->phase = Duel::Phase::counting;
    auto& its = m.registry().get<Duel>(other);
    its.phase = Duel::Phase::counting;
    auto const countdown = time_of(m, Rule::duel_countdown);
    its.deadline = m.later(m.now() + countdown, other, &begin);
    for (auto const one : {who, other})
        m.send(one, Opcode::SMSG_DUEL_COUNTDOWN, client::write_duel_countdown(static_cast<std::uint32_t>(countdown.count())));
}

void on_cancelled(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const* const duel = named(m, who, packet))
        end(m, who, duel->phase == Duel::Phase::fought ? End::lost : End::called_off);
}

} // namespace

CastResult duel_refusal(MapCopy const& m, entt::entity who, entt::entity whom)
{
    auto const& r = m.registry();
    if (whom == entt::null || whom == who || !r.all_of<Player>(whom))
        return CastResult::bad_targets;
    if (r.all_of<Duel>(who) || r.all_of<Duel>(whom))
        return CastResult::target_dueling;
    if (is_aboard(m, who) || is_aboard(m, whom)) // its flag would stay behind
        return CastResult::no_dueling;
    if (!allowed_at(m, m.place(who)) || !allowed_at(m, m.place(whom)))
        return CastResult::no_dueling;
    return CastResult::none;
}

void ask_for_a_duel(MapCopy& m, entt::entity who, entt::entity whom)
{
    auto const& here = m.place(who);
    auto const& there = m.place(whom);
    Place at{.x = (here.x + there.x) / 2, .y = (here.y + there.y) / 2, .z = here.z, .orientation = here.orientation};
    auto const& shared = m.shared();
    if (auto const* const terrain = shared.tables->terrain(shared.version))
    {
        constexpr float a_step = 2; // from above the feet: a slope between them
        auto const ground = terrain->at(m.key().map, at.x, at.y, std::max(here.z, there.z) + a_step);
        if (ground.ground == terrain::Ground::known || ground.building)
            at.z = ground.height;
    }
    auto const flag = m.ref(set_object(m, duel_flag(m), at, who));
    for (auto const one : {who, whom})
    {
        m.registry().emplace<Duel>(one, Duel{.with = m.ref(one == who ? whom : who), .flag = flag, .asked_for_it = one == who, .deadline = 0, .out_since = {}});
        m.set_guid(one, Field::PLAYER_DUEL_ARBITER, flag.guid, m.by(who));
        m.send(one, Opcode::SMSG_DUEL_REQUESTED, client::write_duel_requested(flag.guid, m.ref(who).guid));
    }
    m.registry().get<Duel>(who).deadline = m.later(m.now() + time_of(m, Rule::duel_answer_time), who, &give_up_waiting);
}

bool are_fighting(MapCopy const& m, entt::entity one, entt::entity other)
{
    auto const* const duel = m.registry().try_get<Duel>(one);
    return duel != nullptr && duel->phase == Duel::Phase::fought && m.find(duel->with) == other;
}

bool is_in_a_duel(MapCopy const& m, entt::entity who)
{
    auto const* const duel = m.registry().try_get<Duel>(who);
    return duel != nullptr && duel->phase != Duel::Phase::asked;
}

void lose_the_duel(MapCopy& m, entt::entity who, std::function<void()> const& the_blow)
{
    end(m, who, End::lost, the_blow);
}

void duels(Subjects& to)
{
    to.packet(Opcode::CMSG_DUEL_ACCEPTED, &on_accepted);
    to.packet(Opcode::CMSG_DUEL_CANCELLED, &on_cancelled);
    to.departs(&leave);
    to.leaves(&leave);
}

} // namespace cm::map::world
