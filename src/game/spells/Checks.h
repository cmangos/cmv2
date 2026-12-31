// SPDX-License-Identifier: MIT
// Whether a spell may be cast, and what to answer when it may not. One question, one answer: the first thing that stands in
// the way, in an order that never changes, since the player reads only one sentence.
//
//    1  the spell is known, and no passive one                 not_known
//    2  dead                                                   caster_dead
//    3  another is being cast                                  spell_in_progress
//    4  what it carries: tools, what is used up, what is held  totems, totem_category, reagents, equipped_item_class...
//    5  the weapon that shoots, and what it shoots             equipped_item_class, no_ammo
//    6  combo points on this target                            no_combo_points, or caster_aurastate: as the client names it
//    7  the range                                              out_of_range, too_close
//    8  its recovery, its category's, a school closed          not_ready (an item's: item_not_ready), then the global one
//    9  the cost, then a pet for what is cast on it            no_power, no_pet
//   10  charmed, stunned, silenced, pacified, fleeing, confused  charmed... (or prevented_by_mechanic)
//   11  mounted                                                not_mounted, not_on_taxi
//   12  not standing                                           not_standing
//   13  the hour; the water                                    only_daytime, only_nighttime, only_underwater, only_abovewater
//   14  moving                                                 moving
//   15  the form or the stance, stealth                        not_shapeshift, only_shapeshift, only_stealthed
//   16  in combat                                              affecting_combat
//   17  the state its caster must be in (a dodge...)           caster_aurastate
//   18  the place: a reputation, the area, a roof, the sky     reputation, requires_area, only_outdoors (a mount: no_mounts_allowed)...
//   19  a target, its state, in combat, nothing to dispel      bad_implicit_targets, target_aurastate, target_affecting_combat, ...
//   20  the target: its side, its kind, its level              bad_targets, target_is_player, highlevel, lowlevel
//   21  dead                                                   targets_dead
//   22  a wall between                                         line_of_sight
//   23  turned towards it                                      unit_not_infront
//   24  behind it                                              not_behind
//   25  a stronger aura of the same kind                       aura_bounced
//   26  a place to be near (an anvil)                          requires_spell_focus
//
// The order of the client, which checks nearly all of it before it asks: the player reads the same sentence whoever refuses. (20 to 26 are
// for the server alone, or nearly.)
//
// Asked twice for a spell that takes time: when it is asked for, and when it ends. The second time, 1, 3, 15 and the global cooldown are not
// looked at again (a cast ends stealth by itself), and the range is a little longer.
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

// An effect of an aura that takes away the control of who casts (stunned, silenced...).
struct Hold
{
    gamedata::Spell const* spell = nullptr;
    std::uint8_t effect = 0; // which of the three
};

struct CasterState
{
    bool known = true;
    bool casting = false;       // a spell that takes time. Not a channel: another spell cuts it (cuts_channel) or goes beside it
    bool alive = true;
    bool standing = true;
    bool in_combat = false;
    std::optional<bool> outdoors{}; // nothing: not known, not checked
    std::optional<bool> day{};      // likewise
    std::uint8_t form = 0;
    bool stealthed = false;
    std::uint8_t class_id = 0; // for the sentence of the combo points; 0: not told, `warrior` says it
    bool warrior = false;
    bool combo_points = false; // some, on the target
    bool ammunition = true;    // the ranged weapon has what it shoots, or needs none
    bool moving = false;       // on, back, aside, falling; since 2.4.3 also up and down, in the water and in the air
    std::optional<bool> swimming{}; // likewise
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
    // The auras behind these flags, when they are told: a spell that rids its caster of all that hold it is not refused (Divine Shield,
    // Blink), and the mechanic is that of the first it leaves. None told: by the flags alone.
    std::span<const Hold> holds{};
    // By auras of who casts, for this spell (3.3.5a): what its caster and its target must be, and the combo points, are not asked (262);
    // the form and stealth are not (275).
    bool any_state = false;
    bool any_form = false;
    std::uint32_t area_needed = 0;  // for requires_area: one where it could be cast; 0: this one will do
    bool wrong_area = false;        // it has several (3.3.5a), and this is none of them: there is no one to name
    std::optional<std::uint8_t> reputation{}; // with Spell::min_faction, by rank: 0 hated to 7 exalted; nothing: not checked
    std::optional<bool> can_fly{};      // one may fly here
    std::optional<bool> battleground{}; // the map is one
    std::optional<bool> raid{};         // likewise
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
    bool behind = true; // who casts is behind it
    // Whether each effect of the spell that dispels or steals would find something, a bit each; nothing: not known, not checked.
    std::optional<std::uint8_t> to_dispel{};
    bool better_aura = false; // a stronger one of the same kind is there
    float distance = 0; // from centre to centre
    Aim aim;
    Auras const* auras = nullptr;
};

struct Request
{
    std::uint32_t item = 0; // the kind of item that casts it; 0: none
    ItemRecovery item_recovery{};
    bool triggered = false;  // cast by another spell or by the server: neither time, cost nor recovery
    bool by_aura = false;    // and by an aura: some are only for out of combat
    bool finishing = false;  // the second time
    std::uint32_t cast_ms = 0; // cast_time()
    Time now = 0;
    std::uint32_t early_ms = 0; // this much before the end of a recovery, it is let pass: the network is not that regular
    // Spell::facing_caster_flags, for 1.12.1, whose client does not have them: as a later one says of the same spell. 0: not known.
    std::uint8_t facing_caster_flags = 0;
    TargetState const* target = nullptr; // the unit it is cast on
    // The point it is cast at, for a spell without a unit: how far.
    std::optional<float> place_distance{};
    bool place_in_sight = true;
};

[[nodiscard]] Refusal check(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster,
                            CasterState const& state, Cooldowns const& cooldowns, Request const& request);

// The parts of it that are useful alone.
// In this form (0: none), without the exceptions of an aura.
[[nodiscard]] CastResult form_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, std::uint8_t form) noexcept;
[[nodiscard]] Refusal item_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Belongings const& belongings);
[[nodiscard]] Refusal range_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range,
                                    float distance, bool finishing);
// The aura would go with the immunity this spell gives its caster (Immunities.h).
[[nodiscard]] bool rids_of(gamedata::Spell const& spell, Hold const& hold) noexcept;
// It helps, and its rank is too high for someone of this level.
[[nodiscard]] bool too_high_for(gamedata::Spell const& spell, std::uint32_t level) noexcept;
// Cast while its caster channels, it ends the channel; otherwise both go on.
[[nodiscard]] bool cuts_channel(gamedata::Spell const& spell, gamedata::Spell const& channel) noexcept;
// `cast_ms`: its cast_time().
[[nodiscard]] bool stopped_by_moving(gamedata::Spell const& spell, std::uint32_t cast_ms) noexcept;

} // namespace cm::spells
