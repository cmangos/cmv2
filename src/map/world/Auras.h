// SPDX-License-Identifier: MIT
// What acts on a unit for a time or for good: the passives of its spells, its form with what comes with it, and what was cast on it. One list
// for each unit, that goes with it from map to map.
//
//   shown      what was cast, each in a slot of its own while it lasts, the harmful ones apart; never a passive. Before 3.3.5a in the unit's
//              fields, in 3.3.5a by SMSG_AURA_UPDATE. How long it lasts: to the one who has it before 3.3.5a, to who put it too in 2.4.3, to
//              all who see it in 3.3.5a
//   stacking   which stay, which leave, which is refused, which are there but do nothing: AuraWeighing.h. The same of the same caster begins
//              again, one stack more when it stacks; of some, all casters feed one pile, that stays its first one's
//   the form   one at a time. A warrior is never without a stance
//   in time    each keeps the hour it ends, and that of its next tick (Ticks.h). One deadline for all of them, the nearest. On the road between two
//              maps no time goes by for it
//   again      its time is whole again. Its ticks too: the one under way is lost; but one that stacks keeps their pace
//   kept       those that were cast, with what is left of them. The time a character was away is not known: nothing went by
//
// Whoever adds or takes away several calls settle() once, after: its fields, its characteristics, its speed are made again there.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/Happenings.h"
#include "map/world/MapCopy.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace cm::map::world
{

struct Aura
{
    enum class Origin : std::uint8_t
    {
        passive, // of a spell it knows
        form,    // of the form it is in
        worn,    // of an item, or of a set of them
        cast,
    };
    static constexpr std::uint8_t no_slot = 0xFF; // not shown

    std::uint32_t id = 0; // once in the life of its unit
    std::uint32_t spell = 0;
    std::uint64_t caster = 0;
    Origin origin = Origin::cast;
    std::uint32_t source = 0; // of one that is worn: WornSpell
    std::uint8_t laid = 0;    // the effects of the spell that it has, a bit each
    std::uint8_t effects = 0; // of these, those that act: a better aura may put the others out for a time
    std::uint8_t level = 1;   // its caster's
    std::uint8_t stacks = 1;
    std::uint8_t puts = 1; // how many times it was cast there, round and round
    std::uint8_t slot = no_slot;
    std::uint16_t charges = 0; // left, of one that counts them: Procs.h
    bool harmful = false;
    bool fixed = false; // its amounts are its item's: no level changes them
    std::uint32_t bears = 0; // damage before it breaks; 0: no matter how much (Controls.h)
    std::array<std::int32_t, 3> amounts{}; // by effect, of one stack
    std::array<std::uint32_t, 3> periods{}; // ms between two ticks; 0: none
    std::array<Clock::time_point, 3> next{}; // tick
    std::optional<std::chrono::milliseconds> lasts{}; // nothing: no end
    Clock::time_point until{};
};

struct Auras
{
    std::vector<Aura> all; // in the order they came
    std::uint32_t last_id = 0;
    std::uint8_t form = 0;
    std::uint32_t form_aura = 0;
    std::vector<Clock::time_point> wakes; // its deadlines to come on its map, each before those that were set before it
    // Kept, of spells that are not known here: given back as they came.
    std::vector<link::msg::gen::CharacterAuraRow> unknown;
    std::vector<link::msg::gen::CharacterAuraEffectRow> unknown_effects;
};

// Something it cast. The amounts, the times are settled already.
struct AuraCast
{
    gamedata::Spell const& spell;
    std::uint64_t caster = 0;
    std::uint8_t level = 1;
    std::uint8_t effects = 0;
    bool harmful = false;
    std::array<std::int32_t, 3> amounts{};
    std::array<std::uint32_t, 3> periods{};
    std::optional<std::chrono::milliseconds> lasts{};
};
// Its number; 0: it was refused, something better is there. It is the last of its unit then.
std::uint32_t put_aura(MapCopy& m, entt::entity on, AuraCast const& cast);
// Of itself, for good, without a cast: what being a ghost is. Nothing when the spell is not known here.
void put_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell);
inline constexpr std::uint32_t wisp_spell = 20584; // a night elf's ghost: it looks so too
// Its passive acts from now on, or no more. A form asked for by the spell takes effect with the form.
void put_passive(MapCopy& m, entt::entity who, gamedata::Spell const& spell);
void forget_passive(MapCopy& m, entt::entity who, std::uint32_t spell);
// The spells of what it wears, all of them: those that are there no more go, the others stay as they are.
inline constexpr std::uint32_t set_source = 0x10000;
struct WornSpell
{
    std::uint32_t source = 0; // the slot, or set_source and the number of the set
    std::uint32_t spell = 0;
    std::int32_t amount = 0; // of each effect; 0: the spell's own

    friend bool operator==(WornSpell const&, WornSpell const&) = default;
};
void wear_spells(MapCopy& m, entt::entity who, std::vector<WornSpell> spells);
// False: it has it not.
bool remove_aura(MapCopy& m, entt::entity who, std::uint32_t id, Ending why = Ending::removed);
void remove_auras_of(MapCopy& m, entt::entity who, std::uint32_t spell); // that were cast
void remove_its_own(MapCopy& m, entt::entity who, std::uint32_t spell);  // likewise, by itself
// So much less of it, for the channel that holds it.
void shorten_aura(MapCopy& m, entt::entity who, std::uint32_t spell, std::uint64_t caster, std::chrono::milliseconds less);
// After any of these, once.
void settle(MapCopy& m, entt::entity who);
// To be watched, when one of them ends by a step: settle() calls it.
void mark_fragile(MapCopy& m, entt::entity who);
// The amounts of its passives, at its level now, with what its talents change of them. True: some are not what they were.
bool level_passives(MapCopy& m, entt::entity who);

[[nodiscard]] std::uint8_t form_of(gamedata::Spell const& spell) noexcept; // 0: none
[[nodiscard]] bool has_aura(MapCopy const& m, entt::entity who, std::uint32_t spell);
// This spell, cast by this one now, would come to nothing: all it does there is an aura that a better one refuses (AuraWeighing.cpp). Any spell may be
// asked for, one that harms too; one that strikes or heals as well is never refused, nor one of an area.
[[nodiscard]] bool has_a_better(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint64_t caster);
// It acts, as its unit is now: a passive may ask for a form, a weapon.
[[nodiscard]] bool acts(MapCopy const& m, entt::entity who, Aura const& aura, gamedata::Spell const& spell);
[[nodiscard]] std::optional<std::chrono::milliseconds> left_of(Aura const& aura, Clock::time_point now) noexcept;

} // namespace cm::map::world
