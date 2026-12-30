// SPDX-License-Identifier: MIT
// Where a character's contributions come from, made into lines of Modifiers: an item
// it wears with its enchantments, and an effect of an aura on it. No spell is looked up here: the spells an item gives
// are returned by their id, and an effect is taken as its four numbers, whoever read them (the spell book).
#pragma once

#include "game/stats/Modifiers.h"
#include "game/stats/Stats.h"
#include "gamedata/ItemBonuses.h"

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::stats
{

// The client's numbers the rules read, the same in the three versions.
namespace item_class
{
inline constexpr std::uint8_t weapon = 2;
inline constexpr std::uint8_t armor = 4;
inline constexpr std::uint8_t projectile = 6;
} // namespace item_class
namespace weapon_kind // the subclass of a weapon
{
inline constexpr std::uint8_t bow = 2;
inline constexpr std::uint8_t gun = 3;
inline constexpr std::uint8_t crossbow = 18;
inline constexpr std::uint8_t wand = 19;
} // namespace weapon_kind
namespace slot // where an item is worn, by the client's numbers
{
inline constexpr std::uint8_t neck = 1;
inline constexpr std::uint8_t finger_1 = 10; // then finger 2, trinket 1
inline constexpr std::uint8_t trinket_2 = 13;
inline constexpr std::uint8_t main_hand = 15;
inline constexpr std::uint8_t off_hand = 16;
inline constexpr std::uint8_t ranged = 17;
inline constexpr std::uint8_t equipment_end = 19; // the bags come after
inline constexpr std::uint8_t bag_end = 23;
} // namespace slot

// What the rules ask of an item: its own numbers. The client does not have them: whoever does gives them.
struct Item
{
    struct Bonus
    {
        std::uint8_t type = 0; // the client's number: 0 mana, 1 health, 3 agility... 12 and beyond the ratings
        std::int32_t amount = 0;
    };
    struct Damage
    {
        float min = 0;
        float max = 0;
        std::uint8_t school = 0; // 0 physical, holy, fire, nature, frost, shadow, arcane: a wand's is never the first
    };

    std::uint8_t item_class = 0;
    std::uint8_t item_subclass = 0;
    std::uint32_t armor = 0;
    std::array<std::int32_t, 6> resistances{}; // holy, fire, nature, frost, shadow, arcane
    std::uint32_t block = 0;
    std::uint32_t delay_ms = 0;
    std::uint32_t item_set = 0; // 0: none
    std::array<Bonus, 10> bonuses{};
    std::array<Damage, 2> damages{};         // the first is what it strikes for (or, of a projectile, adds a second)
    std::array<std::uint32_t, 5> spells{};   // those it gives while it is worn; 0: none
    std::uint32_t scaling = 0;               // an heirloom's bonuses (gamedata::ScalingBonuses); 0: it is none
    std::uint32_t scaling_mask = 0;          // which points of its level it takes, by the client's bits
};

// The numbers an item has when it is worn at this level: an heirloom's, any other's its own. Those of its level take the place
// of its own bonuses, its armour and its damage.
[[nodiscard]] Item at_level(gamedata::ItemBonuses const& book, Item const& item, std::uint8_t level);

// The enchantments an item carries, as the client's field has them: a lasting one, a temporary one, three gems, the
// gems' bonus, and the random property's (3.3.5a adds a prismatic socket before them).
inline constexpr std::size_t enchantment_slots = 12;

struct WornItem
{
    std::uint8_t slot = 0;      // the equipment and the bags (a quiver gives its speed)
    Item const* item = nullptr; // null: its numbers are not known, and it gives nothing
    std::array<std::uint32_t, enchantment_slots> enchantments{};
    std::int32_t random = 0;         // its random property, or its suffix when negative
    std::uint16_t suffix_points = 0; // the points its suffix shares (the client's field: the seed's low half)
    bool broken = false;             // gives nothing
};

// A spell a worn item gives while it is worn: an aura whose source is the item's slot.
struct GivenSpell
{
    std::uint32_t spell = 0;
    std::uint8_t slot = 0;
    std::int32_t amount = 0; // of each effect, the final one, in place of the spell's own; 0: the spell's own

    friend bool operator==(GivenSpell const&, GivenSpell const&) = default;
};

// How many gems of each colour are worn, by the place of its bit: meta, red, yellow, blue. A broken item's do not count.
using GemCounts = std::array<std::uint32_t, 4>;
[[nodiscard]] GemCounts gem_counts(gamedata::ItemBonuses const& book, std::span<const WornItem> items);
// Whether these are what a meta gem asks (ItemEnchantment::condition); one that is not known is never met.
[[nodiscard]] bool is_met(gamedata::ItemBonuses const& book, std::uint32_t condition, GemCounts const& gems) noexcept;

// Adds what the item gives by itself to `lines` (source: its slot), and the spells it gives to `spells`. What is left to
// the caller, or not done yet:
//   - an heirloom of 3.3.5a, whose numbers follow the level, gives what at_level() says: the caller asks it first;
//   - the damage an enchantment adds to a weapon is given for its slot: the caller leaves it out when the weapon does
//     not strike (a druid's fighting form, a disarmed hand).
void item_lines(gamedata::ItemBonuses const& book, WornItem const& worn, GemCounts const& gems, std::vector<Contribution>& lines,
                std::vector<GivenSpell>& spells);
// The spells of the sets the items make, once enough pieces are worn (a broken piece counts, as in the servers known).
// `skills`: the character's ranks, for the few sets that ask one.
struct SetSpell
{
    std::uint32_t set = 0;
    std::uint32_t spell = 0;

    friend bool operator==(SetSpell const&, SetSpell const&) = default;
};
struct SkillRank
{
    std::uint16_t skill = 0;
    std::uint16_t rank = 0;
};
[[nodiscard]] std::vector<SetSpell> set_spells(gamedata::ItemBonuses const& book, std::span<const WornItem> items,
                                               std::span<const SkillRank> skills);

// The weapons in the hands, and the ammunition (null: none), for compute(). A broken weapon is none.
[[nodiscard]] Worn worn_weapons(std::span<const WornItem> items, Item const* ammunition);

// The client's skill line a weapon is used with (0: none asked); without a weapon, the unarmed one.
inline constexpr std::uint16_t skill_unarmed = 162;
[[nodiscard]] std::uint16_t weapon_skill(Item const& item) noexcept;

// An effect of an aura: the client's aura type, its two values and its amount, the final one (the spell book's: how the
// points of a spell make its amount is not the same in 3.3.5a; or a GivenSpell's), multiplied by its stacks already.
struct AuraEffect
{
    std::uint32_t spell = 0;
    std::uint8_t effect = 0;
    std::uint16_t type = 0;
    std::int32_t misc = 0;
    std::int32_t misc_b = 0;
    std::int32_t amount = 0;
    // The spell asks a kind of weapon: the attacks whose weapon is of that kind, bit by bit (1 the main hand, 2 the
    // off hand, 4 the ranged one). An effect that touches an attack then counts for those only. Any other condition of
    // the spell (a shield, a form) is its aura's: it is there or not.
    bool asks_weapon = false;
    std::uint8_t attacks = 7;
};

// The skills are no lines: what raises one (the types 30 and 98) is in the character's skills before compute()
// (raise_skill).
//
// Adds the lines of an effect; false when it is no characteristic (or one this file does not know): it adds nothing.
bool aura_lines(link::Expansion expansion, AuraEffect const& aura, Source source, std::vector<Contribution>& lines);

// What raises a skill, apart from its value, as the client is told it: for a time (an item, a drink) and for good (a
// race, a talent).
struct SkillBonus
{
    std::uint16_t skill = 0;
    std::int32_t temporary = 0;
    std::int32_t lasting = 0;

    friend bool operator==(SkillBonus const&, SkillBonus const&) = default;
};
// Adds the effect to the bonus of its skill in `bonuses` (its row is made); false when it raises none.
bool raise_skill(AuraEffect const& aura, std::vector<SkillBonus>& bonuses);

} // namespace cm::stats
