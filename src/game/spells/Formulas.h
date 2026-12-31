// SPDX-License-Identifier: MIT
// What a spell comes to for who casts it: how long it takes and lasts, how far it goes, what it costs, how long before it
// can be cast again, how much its effects do. Tables and numbers in, a number out: no world, no database, no clock.
//
// All that comes from elsewhere is given: talents and sets (Modifiers), haste, the weapon, the combo points. Times are in
// milliseconds, distances in yards.
#pragma once

#include "game/spells/Modifiers.h"
#include "gamedata/SpellTables.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace cm::spells
{

struct Caster
{
    std::uint32_t level = 1; // for this spell: spell_level()
    // UNIT_MOD_CAST_SPEED: 1 without haste, less with some (30% of haste: 1 / 1.3).
    float cast_speed = 1;
    float ranged_speed = 1; // the same, of its shots: quivers, attack speed
    std::uint32_t ranged_attack_ms = 0; // between two shots, haste counted
    std::uint32_t ranged_weapon_ms = 0; // the delay written on the weapon
    std::uint8_t combo_points = 0;      // on the target of the spell
    Modifiers const* modifiers = nullptr;
};

// The level a spell is cast at: a player's is the fifth of the skill that gives it (a class's skills are 5 a level; a
// profession's grow on their own), any other's its own level. Never above the spell's own limit.
[[nodiscard]] std::uint32_t spell_level(gamedata::Spell const& spell, std::uint32_t caster_level,
                                        std::optional<std::uint32_t> skill = std::nullopt) noexcept;
// The skill that gives a spell to this race and class, or none: the level of a player's spell is then 0.
[[nodiscard]] std::optional<std::uint32_t> skill_of(gamedata::SpellData const& data, std::uint32_t spell, std::uint8_t race,
                                                    std::uint8_t class_id);

// 0: at once.
[[nodiscard]] std::uint32_t cast_time(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster);

// Of its auras, of its channel; nothing: they do not end by themselves; 0: it has none to give. What the target makes of it (resistance to the same
// spell again, against other players) is not here.
[[nodiscard]] std::optional<std::uint32_t> duration(gamedata::SpellData const& data, gamedata::Spell const& spell,
                                                    Caster const& caster);
// Between two ticks of an effect: shorter with haste for the spells whose duration is (3.3.5a).
[[nodiscard]] std::uint32_t period(gamedata::Spell const& spell, std::size_t effect, Caster const& caster);

// When it can be cast again.
struct Recovery
{
    std::uint32_t spell_ms = 0;
    std::uint32_t category = 0; // the spells of one category wait together
    std::uint32_t category_ms = 0;
    std::uint32_t global_category = 0; // the global cooldown: 133, but for a few
    std::uint32_t global_ms = 0;
    bool on_event = false;    // it only starts when the aura it put ends (stealth), by SMSG_COOLDOWN_EVENT
    bool after_combat = false; // likewise, when the fight of who cast it is over; at once if there is none: a potion of 3.3.5a
    bool every_spell = false; // its category holds all of them

    friend bool operator==(Recovery const&, Recovery const&) = default;
};
// What an item writes over the spell it casts. Below 0: the spell's own.
struct ItemRecovery
{
    std::uint32_t category = 0; // 0: the spell's own
    std::int32_t spell_ms = -1;
    std::int32_t category_ms = -1;
};
[[nodiscard]] Recovery recovery(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster,
                                ItemRecovery const& item = {});

// The powers of who casts, as the unit's fields have them.
struct Powers
{
    std::uint32_t health = 0;
    std::uint32_t base_health = 0; // without stamina
    std::uint32_t base_mana = 0;   // without intellect
    std::array<std::uint32_t, 7> now{}; // mana, rage, focus, energy, happiness, runes, runic power
    std::array<std::int32_t, 7> cost_added{};   // UNIT_FIELD_POWER_COST_MODIFIER, by school
    std::array<float, 7> cost_multiplied{};     // UNIT_FIELD_POWER_COST_MULTIPLIER, by school: 0.1 for a tenth more
    std::uint32_t weapon_ms = 2000; // the delay of the weapon of the few spells whose cost it makes
};
struct Cost
{
    std::int8_t power = 0;    // power::mana...
    std::uint32_t amount = 0; // of it; rage and runic power in tenths of a point
    std::array<std::uint8_t, 3> runes{}; // blood, unholy, frost
    std::uint32_t runic_power_won = 0;

    friend bool operator==(Cost const&, Cost const&) = default;
};
// Cast by an item, a spell costs nothing: not to be asked then.
[[nodiscard]] Cost cost(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Powers const& powers);

// A death knight's six runes: two of each kind at first, of any kind once changed into a death rune.
struct Rune
{
    static constexpr std::uint8_t blood = 0;
    static constexpr std::uint8_t unholy = 1;
    static constexpr std::uint8_t frost = 2;
    static constexpr std::uint8_t death = 3; // stands for any

    std::uint8_t kind = blood;
    bool ready = true;
};
using Runes = std::array<Rune, 6>;
// The runes to take, a bit each: those of the kinds asked first, death runes for what lacks. Nothing: there are not enough.
[[nodiscard]] std::optional<std::uint8_t> choose_runes(Runes const& runes, std::array<std::uint8_t, 3> const& asked) noexcept;

// Where the target stands, for the range. Distances are from centre to centre: `reach` is added here.
struct Aim
{
    float caster_reach = 1.5F; // UNIT_FIELD_COMBATREACH
    std::optional<float> target_reach{}; // of a unit; nothing: a place, an object
    bool friendly = false;
    bool target_is_player = false;
    bool both_run = false; // both move on, neither at a walk
    float ranged_weapon = 100; // the range of the ranged weapon, in hundredths; 100 without one
};
struct Range
{
    float least = 0;
    float most = 0;
};
[[nodiscard]] Range range(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Aim const& aim);
// What more is let pass at the end of a cast: who was in range when it began may have moved a little.
[[nodiscard]] float range_leeway(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range) noexcept;

[[nodiscard]] float radius(gamedata::SpellData const& data, gamedata::Spell const& spell, std::size_t effect, Caster const& caster);

// What an effect does before anything of the caster or the target counts (spell power, armour): from `least` to `most`, any
// whole step between the two as likely as another.
struct Amount
{
    double least = 0;
    double most = 0;

    // `roll`: from 0 (the least) to 1, 1 left out.
    [[nodiscard]] std::int32_t at(float roll) const noexcept;
};
[[nodiscard]] Amount amount(gamedata::Spell const& spell, std::size_t effect, Caster const& caster);
// The operations that change the amount of this effect, one after the other: every effect's, its own, the threat's of the auras of threat. Its own
// goes by its place (the first, the second, the third); in 1.12.1 by its aura (a speed, an attack power, a haste), and most have none.
// Not here: Op::damage and Op::periodic_damage, that come after the power of the caster.
[[nodiscard]] std::array<std::optional<Op>, 3> amount_ops(link::Expansion version, gamedata::Spell const& spell, std::size_t effect) noexcept;

// How many times its aura serves before it goes; 0: as often as one likes, and no talent puts an end to that.
[[nodiscard]] std::uint32_t charges(gamedata::Spell const& spell, Caster const& caster);
// The part of the caster's power an effect takes (1: all of it), with what its talents add. In 1.12.1 none does.
[[nodiscard]] double power_part(gamedata::Spell const& spell, Caster const& caster, double part);

// How many targets an effect reaches one after the other (chain lightning), the first counted; 0 and 1: it does not jump.
[[nodiscard]] std::uint32_t chain_targets(gamedata::Spell const& spell, std::size_t effect, Caster const& caster);

} // namespace cm::spells
