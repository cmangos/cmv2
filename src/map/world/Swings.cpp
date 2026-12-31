// SPDX-License-Identifier: MIT
#include "map/world/Swings.h"

#include "game/client/packets/Combat.h"
#include "game/combat/Rage.h"
#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"
#include "map/world/WeaponBlows.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

namespace attack_of = cm::stats::attack;
namespace f = client::move_flag;
using client::Field;
using client::Opcode;
using client::SwingRefusal;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr auto again_in = 100ms; // while something is in the way
constexpr auto apart = 200ms;    // the two hands
constexpr milliseconds bare_hands{2000};
constexpr float beyond_the_reach = 4.0F / 3.0F; // the clients reckon with it too, and with the five yards
constexpr float least_reach = 5;
constexpr float more_when_both_run = 8.0F / 3.0F;
constexpr std::uint32_t helpless = 0x00020000 | 0x00040000 | 0x00400000 | 0x00800000; // UNIT_FIELD_FLAGS: pacified, stunned, confused, fleeing
constexpr std::uint32_t ends_by_attacking = 0x00001000;                               // Spell::aura_interrupt_flags

struct Hand
{
    Clock::time_point next{}; // strike. In the past: ready
    milliseconds time{};      // of a whole swing, as it was reckoned
    std::uint64_t weapon = 0; // the one it holds
};

struct Swings // of who attacked once on this map: its hands go on with their swing when it stops
{
    EntityRef on; // nothing: it does not attack
    std::array<Hand, 2> hands{};
    std::uint64_t deadline = 0;
    std::optional<SwingRefusal> told; // since its last strike
    std::optional<NextSwing> waiting;
};

milliseconds time_of_hand(MapCopy const& m, entt::entity who, std::size_t hand)
{
    auto const* const stats = stats_of(m, who);
    auto const ms = stats == nullptr ? 0U : stats->attacks.at(hand).time_ms;
    return ms == 0 ? bare_hands : milliseconds{ms};
}

std::uint64_t weapon_in(MapCopy const& m, entt::entity who, std::size_t hand)
{
    auto const at = static_cast<std::uint16_t>(2 * (cm::stats::slot::main_hand + hand));
    return m.get(who, Field::PLAYER_FIELD_INV_SLOT_HEAD, at) | std::uint64_t{m.get(who, Field::PLAYER_FIELD_INV_SLOT_HEAD, static_cast<std::uint16_t>(at + 1))} << 32U;
}

bool has_two(MapCopy const& m, entt::entity who)
{
    return armed(m, who).hands[attack_of::off_hand].held;
}

Swings& swings_of(MapCopy& m, entt::entity who)
{
    if (auto* const its = m.registry().try_get<Swings>(who))
        return *its;
    auto& its = m.registry().emplace<Swings>(who);
    for (std::size_t i = 0; i < its.hands.size(); ++i)
        its.hands.at(i) = {.next = m.now(), .time = time_of_hand(m, who, i), .weapon = weapon_in(m, who, i)};
    return its;
}

// --- When ---

void swing(MapCopy& m, entt::entity who, Deadline const& deadline);

// Its one deadline.
void arm(MapCopy& m, entt::entity who, Swings& its)
{
    if (!its.on)
        return;
    auto at = its.hands[attack_of::main_hand].next;
    if (has_two(m, who))
        at = std::min(at, its.hands[attack_of::off_hand].next);
    its.deadline = m.later(at, who, &swing);
}

// --- What is in the way ---

bool runs(MapCopy const& m, entt::entity who)
{
    auto const* const motion = m.registry().try_get<Motion>(who);
    auto const flags = motion == nullptr ? 0U : motion->last.flags;
    return (flags & (f::forward | f::strafe_left | f::strafe_right)) != 0 && (flags & f::walk) == 0;
}

float reach_of(MapCopy const& m, entt::entity who)
{
    return std::bit_cast<float>(m.get(who, Field::UNIT_FIELD_COMBATREACH));
}

// What ends the attack.
std::optional<SwingRefusal> forbids(MapCopy const& m, entt::entity who, entt::entity on)
{
    if (!m.registry().all_of<Player>(on))
        return SwingRefusal::cant_attack;
    if (life_of(m, on) != Life::alive)
        return SwingRefusal::dead_target;
    if (!may_strike(m, who, on) || m.get(who, Field::UNIT_FIELD_MOUNTDISPLAYID) != 0)
        return SwingRefusal::cant_attack;
    return std::nullopt;
}

// What only puts it off.
std::optional<SwingRefusal> hinders(MapCopy const& m, entt::entity who, entt::entity on)
{
    auto const& here = m.place(who);
    auto const& there = m.place(on);
    auto reach = std::max(reach_of(m, who) + reach_of(m, on) + beyond_the_reach, least_reach);
    if (runs(m, who) && runs(m, on))
        reach += more_when_both_run;
    auto const dx = there.x - here.x;
    auto const dy = there.y - here.y;
    auto const dz = there.z - here.z;
    if ((dx * dx) + (dy * dy) + (dz * dz) >= reach * reach)
        return SwingRefusal::not_in_range;
    constexpr float same_place = 0.01F;
    constexpr float half_of_the_front = 0.5F; // the cosine of 60 degrees
    if ((dx * dx) + (dy * dy) > same_place && std::cos(std::atan2(dy, dx) - here.orientation) < half_of_the_front)
        return SwingRefusal::bad_facing;
    return std::nullopt;
}

bool is_held(MapCopy const& m, entt::entity who)
{
    return is_casting(m, who) || (m.get(who, Field::UNIT_FIELD_FLAGS) & helpless) != 0;
}

void tell_refusal(MapCopy& m, entt::entity who, SwingRefusal why)
{
    m.send(who, client::opcode_of(why), {});
}

// Once.
void tell_hindrance(MapCopy& m, entt::entity who, Swings& its, SwingRefusal why)
{
    if (its.told != why)
        tell_refusal(m, who, why);
    its.told = why;
}

// --- The end ---

void tell_stop(MapCopy& m, entt::entity who, std::uint64_t whom, bool died = false)
{
    m.send(watchers(m, who, true), Opcode::SMSG_ATTACKSTOP, client::write_attack_stop({.units = {.attacker = m.ref(who).guid, .victim = whom}, .attacker_died = died}));
}

void lose_the_waiting(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr || !its->waiting)
        return;
    auto const lost = *std::exchange(its->waiting, std::nullopt);
    if (lost.lost != nullptr)
        lost.lost(m, who, lost);
}

// Whom it was attacking: 0, nobody.
std::uint64_t forget_target(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr || !its->on)
        return 0;
    auto const was = std::exchange(its->on, {});
    its->deadline = 0;
    its->told.reset();
    return was.guid;
}

// --- A swing ---

void lose_auras_that_end(MapCopy& m, entt::entity who)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && (spell->aura_interrupt_flags & ends_by_attacking) != 0)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

void strike_with(MapCopy& m, entt::entity who, entt::entity on, std::size_t hand)
{
    lose_auras_that_end(m, who);
    if (hand == attack_of::main_hand)
        if (auto const next = std::exchange(m.registry().get<Swings>(who).waiting, std::nullopt); next && next->strike != nullptr && next->strike(m, who, on, *next))
            return;
    strike_with_weapon(m, who, on, hand == attack_of::main_hand ? Hit::Hand::main : Hit::Hand::off);
}

void swing(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* its = m.registry().try_get<Swings>(who);
    if (its == nullptr || !its->on || its->deadline != deadline.number)
        return;
    auto const target = its->on;
    auto const on = m.find(target);
    if (on == entt::null)
    {
        stop_attacking(m, who);
        return;
    }
    if (auto const why = forbids(m, who, on))
    {
        tell_refusal(m, who, *why);
        stop_attacking(m, who);
        return;
    }
    auto const hindered = is_held(m, who) ? std::nullopt : hinders(m, who, on);
    if (hindered)
        tell_hindrance(m, who, *its, *hindered);
    if (hindered || is_held(m, who))
    {
        for (auto& hand : its->hands)
            if (hand.next <= m.now())
                hand.next = m.now() + again_in;
        return arm(m, who, *its);
    }
    its->told.reset();
    for (auto const hand : {attack_of::main_hand, attack_of::off_hand})
    {
        // The first one may have ended it all.
        its = m.registry().try_get<Swings>(who);
        if (its == nullptr || its->on != target || !may_strike(m, who, on))
            break;
        auto& now = its->hands.at(hand);
        if (now.next > m.now() || (hand == attack_of::off_hand && !has_two(m, who)))
            continue;
        now.next += now.time; // from when it was due, not from this turn
        auto& other = its->hands.at(1 - hand);
        other.next = std::max(other.next, m.now() + apart);
        strike_with(m, who, on, hand);
    }
    if (its = m.registry().try_get<Swings>(who); its != nullptr && its->on == target)
        arm(m, who, *its);
}

// --- What its client asks ---

// It strikes nobody from now on, and knows it. `named`: whom its client believes it attacks.
void refuse_attack(MapCopy& m, entt::entity who, std::uint64_t named, SwingRefusal why)
{
    stop_attacking(m, who);
    tell_refusal(m, who, why);
    tell_stop(m, who, named);
}

void on_swing(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const named = client::read_attack_swing(packet.body).value_or(0);
    auto const on = m.find(named);
    if (on == entt::null)
        return refuse_attack(m, who, named, SwingRefusal::cant_attack);
    begin_attack(m, who, on);
}

void on_stop(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (!stop_attacking(m, who))
        tell_stop(m, who, 0); // it asks no more before it is answered
}

// What it shows in its hands: it says so by itself, the others see it.
void on_sheathed(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const state = client::read_set_sheathed(packet.body))
        m.set(who, Field::UNIT_FIELD_BYTES_2, (m.get(who, Field::UNIT_FIELD_BYTES_2) & 0xFFFFFF00U) | *state, m.by(who));
}

// --- With its player ---

void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    if (auto const* const its = m.registry().try_get<Swings>(what); its != nullptr && its->on)
        m.send(viewer, Opcode::SMSG_ATTACKSTART, client::write_attack_start({.attacker = m.ref(what).guid, .victim = its->on.guid}));
}

void died(MapCopy& m, Died const& it)
{
    if (auto const who = m.find(it.who); who != entt::null && m.registry().all_of<Player>(who))
    {
        lose_the_waiting(m, who);
        tell_stop(m, who, forget_target(m, who), true);
    }
    // Those who strike it learn it at once.
    for (auto&& [who, its] : m.registry().view<Swings>().each())
        if (its.on == it.who)
            its.deadline = m.later(m.now(), who, &swing);
}

void dressed(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr)
        return;
    for (std::size_t i = 0; i < its->hands.size(); ++i)
    {
        auto& hand = its->hands.at(i);
        if (auto const weapon = weapon_in(m, who, i); std::exchange(hand.weapon, weapon) != weapon && (its->on || in_combat(m, who)))
            hand.next = m.now() + hand.time;
    }
    arm(m, who, *its);
}

void leave(MapCopy& m, entt::entity who)
{
    lose_the_waiting(m, who);
    stop_attacking(m, who);
}

} // namespace

bool is_attacking(MapCopy const& m, entt::entity who)
{
    return attacked_by(m, who) != entt::null;
}

entt::entity attacked_by(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Swings>(who);
    return its == nullptr || !its->on ? entt::null : m.find(its->on);
}

bool begin_attack(MapCopy& m, entt::entity who, entt::entity on)
{
    auto const target = m.ref(on);
    auto const why = who == on || life_of(m, who) != Life::alive ? SwingRefusal::cant_attack : forbids(m, who, on);
    if (why)
        return refuse_attack(m, who, target.guid, *why), false;
    bool const again = attacked_by(m, who) == on;
    if (!again)
        stop_attacking(m, who);
    auto& its = swings_of(m, who);
    its.told.reset(); // asked again, told again
    if (auto const hindered = hinders(m, who, on))
        tell_hindrance(m, who, its, *hindered);
    auto const start = client::write_attack_start({.attacker = m.ref(who).guid, .victim = target.guid});
    if (again)
    {
        m.send(who, Opcode::SMSG_ATTACKSTART, start);
        return true;
    }
    its.on = target;
    m.send(watchers(m, who, true), Opcode::SMSG_ATTACKSTART, start);
    auto& main = its.hands[attack_of::main_hand];
    auto& off = its.hands[attack_of::off_hand];
    main.next = std::max(main.next, m.now());
    off.next = std::max(off.next, m.now() + (off.time / 2)); // to stop and begin again gives nothing
    arm(m, who, its);
    return true;
}

bool stop_attacking(MapCopy& m, entt::entity who)
{
    auto const was = forget_target(m, who);
    if (was == 0)
        return false;
    lose_the_waiting(m, who);
    tell_stop(m, who, was);
    return true;
}

void cancel_attack(MapCopy& m, entt::entity who)
{
    m.send(who, Opcode::SMSG_CANCEL_COMBAT, {});
    lose_the_waiting(m, who);
    tell_stop(m, who, forget_target(m, who));
}

void swing_times_changed(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr)
        return;
    bool changed = false;
    for (std::size_t i = 0; i < its->hands.size(); ++i)
    {
        auto& hand = its->hands.at(i);
        auto const time = time_of_hand(m, who, i);
        if (time == hand.time)
            continue;
        if (hand.next > m.now())
            hand.next = std::max(hand.next + (time - hand.time), m.now());
        hand.time = time;
        changed = true;
    }
    if (changed)
        arm(m, who, *its);
}

void swings_after_cast(MapCopy& m, entt::entity who, gamedata::Spell const& spell, bool at_once)
{
    constexpr std::uint8_t breaks_the_rhythm = 0x08;              // Spell::interrupt_flags
    constexpr std::uint32_t not_when_at_once = 0x02000000;        // Spell::attributes_ex_f
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr || (spell.interrupt_flags & breaks_the_rhythm) == 0 || (spell.attributes_ex_b & spells::attribute_ex_b::keeps_attack_timers) != 0 ||
        (at_once && (spell.attributes_ex_f & not_when_at_once) != 0))
        return;
    for (auto& hand : its->hands)
        hand.next = m.now() + hand.time;
    arm(m, who, *its);
}

void strike_sooner(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Swings>(who);
    if (its == nullptr)
        return;
    auto& [main, off] = its->hands;
    auto& next = has_two(m, who) && off.next < main.next ? off : main;
    if (next.next <= m.now())
        return;
    auto const left = std::chrono::ceil<milliseconds>(next.next - m.now()).count();
    next.next = m.now() + milliseconds{combat::after_a_parry(static_cast<std::uint32_t>(left), static_cast<std::uint32_t>(next.time.count()))};
    arm(m, who, *its);
}

void wait_for_the_swing(MapCopy& m, entt::entity who, NextSwing const& what)
{
    lose_the_waiting(m, who);
    swings_of(m, who).waiting = what;
}

NextSwing const* waiting_for_the_swing(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Swings>(who);
    return its == nullptr || !its->waiting ? nullptr : &*its->waiting;
}

bool give_up_the_swing(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const its = waiting_for_the_swing(m, who);
    if (its == nullptr || its->spell != spell)
        return false;
    lose_the_waiting(m, who);
    return true;
}

void swings(Subjects& to)
{
    to.packet(Opcode::CMSG_ATTACKSWING, &on_swing);
    to.packet(Opcode::CMSG_ATTACKSTOP, &on_stop);
    to.packet(Opcode::CMSG_SETSHEATHED, &on_sheathed);
    to.dresses(&dressed);
    to.seen(&seen);
    to.hears<Died>(&died);
    to.departs(&leave);
    to.leaves(&leave);
}

} // namespace cm::map::world
