// SPDX-License-Identifier: MIT
// What changes a character's characteristics: the contributions of its passives, its form, its items, its sets and the
// auras on it, each a line {what it touches, how, how much, where it comes from}.
//
// Nothing is ever undone: a source that goes takes its lines away (remove), and the totals are made again from nothing,
// in one fixed order (channel, stage, source, spell, effect, amount). So the same equipment and the same auras give the
// same bits, whatever was put on and taken off before; and nothing is ever divided. (Other servers keep a product and
// divide it back: after 100 000 changes a character has 4 health points more.)
//
// No entity, no network: World's systems hold one of these for each unit.
#pragma once

#include "gamedata/BaseStats.h"
#include "gamedata/StatTables.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::stats
{

namespace rating = gamedata::rating;
using gamedata::BaseStat;
using gamedata::ClassLevel;
using gamedata::StatTables;

// What a contribution touches. The runs (attributes, resistances, attacks, schools, ratings) are in the client's own
// order; an attack is 0 the main hand, 1 the off hand, 2 the ranged weapon.
enum class Channel : std::uint8_t
{
    strength,
    agility,
    stamina,
    intellect,
    spirit,
    health,
    mana,
    rage, // in tenths, as the client's field
    energy,
    runic_power, // in tenths
    armor,       // the resistance to physical damage; then holy, fire, nature, frost, shadow, arcane
    attack_power = armor + 7,
    ranged_attack_power,
    feral_attack_power, // counts in a druid's fighting forms only (3.3.5a: its weapon's)
    damage,             // of an attack
    wand_damage = damage + 3, // what is only for a wand, whose damage is of a school: it takes the percents of that school's
                              // spells, not those of the weapons
    crit,                     // of an attack, percent
    hit = crit + 3,
    haste = hit + 3,             // of an attack, percent: `percent` and `exclusive` only
    expertise = haste + 3,       // of an attack (never the ranged one)
    cast_speed = expertise + 3,  // percent: `percent` only
    dodge,                       // percents
    parry,
    block,
    block_value,
    spell_crit,                  // of a school, percent
    spell_hit = spell_crit + 7,  // percent
    spell_damage,                // of a school; the physical one is what the client shows, `damage` is what strikes
    healing = spell_damage + 7,
    target_resistance,           // of a school (0: the armour): what is left out of a target's, so under 0
    mana_regen = target_resistance + 7,        // mana for five seconds; `percent` touches the spirit's part only
    mana_regen_casting, // percent of the spirit's part kept while casting
    health_regen,       // `percent`: of the spirit's part, out of combat
    health_regen_combat, // `base`: percent of the spirit's part kept in combat; `bonus`: for five seconds, always
    energy_regen,        // `percent`
    rage_decay,          // `percent`
    rage_regen,          // `bonus`: in tenths, for five seconds
    runic_regen,         // likewise
    rune_regen,          // of a kind of runes; `percent`
    armor_penetration = rune_regen + 4, // percent
    rating,              // rating
};
inline constexpr std::size_t channel_count = static_cast<std::size_t>(Channel::rating) + rating::count;

[[nodiscard]] constexpr Channel operator+(Channel channel, std::size_t index) noexcept
{
    return static_cast<Channel>(static_cast<std::size_t>(channel) + index);
}

// How it touches it. A channel is worth ((own + base) x base percents + bonus) x percents, each rule saying where it
// rounds. The percents multiply one another; a percent of -100 or less gives 0 (a speed's never does: 20 % slower
// is 1.2 times as long).
enum class Stage : std::uint8_t
{
    base,         // an item's own armour or attributes, a race's resistance: under the base percents
    base_percent, //
    bonus,        // an enchantment, a blessing
    percent,      //
    apart,        // after the base percents, and no field shows it as a bonus: an attribute of a passive, the armour of a ring in 3.3.5a
    exclusive,    // a bonus of which only the best counts, and the worst of the negative ones
    // A percentage of another characteristic, rounded for each line.
    of_strength,
    of_agility,
    of_stamina,
    of_intellect,
    of_spirit,
    of_attack_power,
    of_armor, // its divisor: one for `amount` points of armour (3.3.5a)
};

struct Source
{
    enum class Kind : std::uint8_t
    {
        passive, // id: the spell
        form,    // the form
        item,    // the slot
        set,     // the item set
        aura,    // the aura's own number on the unit
    };
    Kind kind = Kind::passive;
    std::uint32_t id = 0;

    friend auto operator<=>(Source const&, Source const&) = default;
};

struct Contribution
{
    Channel channel{};
    Stage stage{};
    std::uint8_t effect = 0; // of the spell
    Source source{};
    std::uint32_t spell = 0; // 0: the item itself
    float amount = 0;

    friend bool operator==(Contribution const&, Contribution const&) = default;
};

// The sums of a channel.
struct Total
{
    double base = 0;
    double base_factor = 1;
    double up = 0;   // the bonuses above 0, the best exclusive one included
    double down = 0; // those under 0, the worst exclusive one included
    double apart = 0;
    double factor = 1;
    double lasting_factor = 1; // the part of `factor` that does not come from auras: passives, forms, items, sets

    [[nodiscard]] double bonus() const noexcept { return up + down; }
};
using Totals = std::array<Total, channel_count>;

class Modifiers
{
public:
    void add(Contribution const& line);
    void add(std::span<const Contribution> lines);
    // Takes away every line of the source; how many.
    std::size_t remove(Source source);
    void clear() noexcept;

    // In the fixed order.
    [[nodiscard]] std::span<const Contribution> lines() const noexcept { return m_lines; }
    // Those that are a part of another characteristic (Stage::of_strength and beyond), in the same order.
    [[nodiscard]] std::span<const Contribution> parts() const noexcept { return m_parts; }
    // Made again from nothing, each time.
    [[nodiscard]] Totals totals() const noexcept;

    friend bool operator==(Modifiers const&, Modifiers const&) = default;

private:
    std::vector<Contribution> m_lines;
    std::vector<Contribution> m_parts;
};

} // namespace cm::stats
