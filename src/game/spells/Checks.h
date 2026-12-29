// SPDX-License-Identifier: MIT
// Whether a spell may be cast, and what to answer when it may not. One question, one answer: the first thing that stands in
// the way, in an order that never changes, since the player reads only one sentence.
//
//    1  the spell is known, and no passive one                 not_known
//    2  another is being cast                                  spell_in_progress
//    3  its recovery, its category's, a school closed          not_ready (an item's: item_not_ready), then the global one
//    4  dead                                                   caster_dead
//    5  not standing                                           not_standing
//    6  in combat                                              affecting_combat
//    7  under a roof, or not; the hour                         only_outdoors (a mount: no_mounts_allowed), only_indoors, ...
//    8  the form or the stance, stealth                        not_shapeshift, only_shapeshift, only_stealthed
//    9  the state its caster must be in (a dodge...)           caster_aurastate
//   10  combo points on this target                            no_combo_points (a warrior: caster_aurastate)
//   11  moving                                                 moving
//   12  the target: its state, its side, its kind, its level   target_aurastate, targets_dead, bad_targets, ...
//   13  the area                                               requires_area
//   14  mounted                                                not_mounted, not_on_taxi
//   15  the items: held, used up, tools                        equipped_item_class, reagents, totems, totem_category
//   16  a place to be near (an anvil)                          requires_spell_focus
//   17  the range, then the direction                          out_of_range, too_close, unit_not_infront
//   18  the cost                                               no_power
//   19  stunned, silenced, pacified, fleeing, confused         stunned... (or prevented_by_mechanic)
//
// Asked twice for a spell that takes time: when it is asked for, and when it ends. The second time, what the cast itself
// changed (stealth, a form, the global cooldown) is not looked at again, and the range is a little longer.
//
// A client checks much of this before it asks; nothing it says is taken for true. What no field here says is not checked:
// what the effects themselves ask (a lock, a corpse, an item to enchant) belongs to them.
#pragma once

#include "game/spells/CastResult.h"
#include "game/spells/Cooldowns.h"
#include "game/spells/Formulas.h"
#include "game/spells/Targets.h"
#include "gamedata/SpellTables.h"

#include <cstdint>
#include <optional>
#include <span>

namespace cm::spells
{

struct Equipped
{
    std::uint8_t slot = 0; // 0 to 18, as the client counts them
    std::uint8_t item_class = 0;
    std::uint8_t subclass = 0;
    std::uint8_t inventory_type = 0;
};

// What one who casts carries. An item in a trade is not there.
class Belongings
{
public:
    virtual ~Belongings() = default;

    [[nodiscard]] virtual std::uint32_t count(std::uint32_t item) const = 0; // in the bags and worn, not the bank
    // A tool of this type that has all these bits (TotemCategory).
    [[nodiscard]] virtual bool has_tool(std::uint32_t type, std::uint32_t mask) const = 0;
    // What is worn and can be used: neither broken nor out of the hands.
    [[nodiscard]] virtual std::span<const Equipped> worn() const = 0;

protected:
    Belongings() = default;
    Belongings(Belongings const&) = default;
    Belongings& operator=(Belongings const&) = default;
};

// The auras someone has, by spell.
class Auras
{
public:
    virtual ~Auras() = default;

    [[nodiscard]] virtual bool has(std::uint32_t spell) const = 0;
    // The states they give (UNIT_FIELD_AURASTATE), the bit of each its number less one.
    [[nodiscard]] virtual std::uint32_t states() const = 0;

protected:
    Auras() = default;
    Auras(Auras const&) = default;
    Auras& operator=(Auras const&) = default;
};

struct CasterState
{
    bool known = true;
    bool casting = false;       // a spell that takes time, or a channel
    bool alive = true;
    bool standing = true;
    bool in_combat = false;
    std::optional<bool> outdoors{}; // nothing: not known, not checked
    std::optional<bool> day{};      // likewise
    std::uint8_t form = 0;
    bool stealthed = false;
    bool warrior = false;
    bool combo_points = false; // some, on the target
    bool moving = false;
    bool mounted = false;
    bool on_taxi = false;
    bool has_pet = false;
    bool pet_alive = false;
    // By the unit's flags. `mechanic`: that of the aura that does it, for the sentence; 0: none to name.
    bool charmed = false;
    bool stunned = false;
    bool silenced = false;
    bool pacified = false;
    bool fleeing = false;
    bool confused = false;
    std::uint32_t mechanic = 0;
    std::uint32_t area_needed = 0;  // for requires_area: one where it could be cast; 0: this one will do
    bool near_focus = false;        // Spell::requires_spell_focus is there
    Auras const* auras = nullptr;   // null: none
    Belongings const* belongings = nullptr; // null: not one who carries things, nothing is checked
    Powers powers;
    Runes runes;
};

struct TargetState
{
    Aimed aimed;
    std::uint32_t level = 1;
    std::uint8_t creature_type = 7; // CreatureType: 7 humanoid; 0: none
    bool player = false;
    bool in_combat = false;
    bool on_taxi = false;
    bool seen = true; // not hidden from who casts
    bool in_sight = true; // no wall between
    bool in_front = true; // of who casts
    float distance = 0; // from centre to centre
    Aim aim;
    Auras const* auras = nullptr;
};

struct Request
{
    std::uint32_t item = 0; // the kind of item that casts it; 0: none
    ItemRecovery item_recovery{};
    bool triggered = false;  // cast by another spell or by the server: neither time, cost nor recovery
    bool finishing = false;  // the second time
    std::uint32_t cast_ms = 0; // cast_time()
    Time now = 0;
    TargetState const* target = nullptr; // the unit it is cast on
    // The point it is cast at, for a spell without a unit: how far.
    std::optional<float> place_distance{};
};

[[nodiscard]] Refusal check(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster,
                            CasterState const& state, Cooldowns const& cooldowns, Request const& request);

// The parts of it that are useful alone.
// In this form (0: none), without the exceptions of an aura.
[[nodiscard]] CastResult form_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, std::uint8_t form) noexcept;
[[nodiscard]] Refusal item_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Belongings const& belongings);
[[nodiscard]] Refusal range_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range,
                                    float distance, bool finishing);
// `cast_ms`: its cast_time().
[[nodiscard]] bool stopped_by_moving(gamedata::Spell const& spell, std::uint32_t cast_ms) noexcept;

} // namespace cm::spells
