// SPDX-License-Identifier: MIT
// The one door by which a player loses health: a blow, a spell, a tick, a fall. Whoever settles how much (game/combat) comes here to have it done.
// In this order, as the official servers:
//
//   to fight       the two are in combat for some seconds more (Fighting.h). Not for a tick, nor for a shield that strikes back
//   just before    who must do something in the same instant, told before the blow: Subjects::strikes()
//   what it breaks the auras that damage ends, told, then taken away; one that is absorbed whole breaks them too. Who sits is on its feet
//   the journal    what is told of the blow, with what it did
//   the health     told once, at the end of the turn, whatever the number of blows
//   the cast       of who was struck, put back or stopped. Not by a tick, nor by what is absorbed whole
//
// Who would die of it dies (Death.h); but by the other one of its duel, it keeps one point and has lost (Duels.h): its journal comes then after
// the end of the duel. What a missed one does: the two fight, and it is heard of.
//
// Nobody is struck by who may not strike it: may_strike(). What it costs to cast is spend_health().
// Who wants to hear of it afterwards: Struck, in Happenings.h.
#pragma once

#include "game/client/packets/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace cm::map::world
{

// What a blow, a heal, a tick remembers of the cast it comes from: for what they set off.
struct FromCast
{
    std::uint32_t number = 0;   // the same for all that one cast does; 0: not told
    std::uint32_t cost = 0;     // what it took of a power
    std::uint8_t shares = 1;    // of a channel: how many ticks it makes
    bool sets_off = true;       // false: an item's own spell, that sets nothing off
};

// All there is to know of a blow, once it is settled.
struct Hit
{
    enum class Kind : std::uint8_t
    {
        weapon,  // by itself, at each swing or shot
        ability, // of a spell that strikes with a weapon
        magic,
        tick,    // of an aura
        shield,  // of an aura too: it strikes back who strikes
        world,   // a fall, the fire: it is not a fight, and breaks nothing
    };
    enum class Hand : std::uint8_t // of a weapon, or of an ability
    {
        main,
        off,
        ranged,
    };
    Kind kind = Kind::weapon;
    Hand hand = Hand::main;
    std::uint32_t spell = 0;
    std::uint8_t schools = 1; // a mask, in the three versions
    std::optional<client::Miss> missed{}; // it did not land, and why
    bool critical = false;
    bool by_a_proc = false;   // nobody asked for it: another blow, or a cast, set it off
    std::uint32_t damage = 0; // what is absorbed, resisted and blocked taken off
    std::uint32_t absorbed = 0;
    std::int32_t resisted = 0;
    std::uint32_t blocked = 0;
    FromCast from{};

    [[nodiscard]] bool direct() const noexcept { return kind == Kind::weapon || kind == Kind::ability || kind == Kind::magic; }
};
struct Blow
{
    entt::entity by = entt::null; // nobody: the world
    entt::entity on = entt::null;
    Hit hit{};
};

struct Taken
{
    bool landed = false;          // false: it missed, or it could not be: nothing was told then
    std::uint32_t lost = 0;       // of its health
    std::uint32_t too_much = 0;   // more than it had to lose: what 3.3.5a calls overkill
    bool died = false;
    bool lost_the_duel = false;
};
// Tells it, when it is time to. Called once, but for a blow that could not be.
using Journal = std::function<void(MapCopy&, Taken const&)>;
// Without a journal: a spell that lands is told as the damage of a spell, one that misses is not (SMSG_SPELL_GO said it), and nothing else is.
Taken strike(MapCopy& m, Blow const& blow, Journal const& journal = {});

// For a cast: never the last point.
void spend_health(MapCopy& m, entt::entity who, std::uint32_t amount);

} // namespace cm::map::world
