// SPDX-License-Identifier: MIT
// What the client knows of what an item adds beside its own numbers: the enchantments (a player's, a gem's, those of "of the
// Bear"), the random properties and suffixes that carry them, the points a suffix shares, the sets. The item's own numbers
// are nowhere in the client.
#pragma once

#include "gamedata/ClientData.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace cm::gamedata
{

// Up to three effects; a spell it gives is its id only.
struct ItemEnchantment
{
    enum class Kind : std::uint8_t
    {
        none = 0,
        combat_spell = 1, // cast on a hit: argument, the spell
        damage = 2,       // the weapon's damage
        equip_spell = 3,  // argument: the spell
        resistance = 4,   // argument: the school, 0 the armour
        stat = 5,         // argument: the client's number of a bonus (0 mana, 1 health, 3 agility... 12 and beyond the ratings)
        totem = 6,        // the shaman's weapon totem
        use_spell = 7,    // 3.x
        socket = 8,       // 3.x
    };

    std::uint32_t id = 0;
    std::array<Kind, 3> kinds{};
    std::array<std::int32_t, 3> amounts{}; // 0 for a random suffix's: its share of the item's points
    std::array<std::uint32_t, 3> arguments{};
    std::uint32_t condition = 0; // a meta gem's, 0: none

    static constexpr auto table()
    {
        return describe("dbc_spell_item_enchantment", column<&ItemEnchantment::kinds>("Effect"),
                        column<&ItemEnchantment::amounts>("EffectPointsMin"), column<&ItemEnchantment::arguments>("EffectArg"),
                        column<&ItemEnchantment::condition>("Condition_ID").nullable());
    }
};

// The colours a gem is of: those of a purple one are red and blue.
struct GemProperties
{
    static constexpr std::uint32_t meta = 1; // of colors
    static constexpr std::uint32_t red = 2;
    static constexpr std::uint32_t yellow = 4;
    static constexpr std::uint32_t blue = 8;

    std::uint32_t id = 0;
    std::uint32_t enchantment = 0; // what an item it is set in carries
    std::uint32_t colors = 0;

    static constexpr auto table()
    {
        return describe("dbc_gem_properties", column<&GemProperties::enchantment>("Enchant_ID"), column<&GemProperties::colors>("Type"));
    }
};

// What a meta gem asks of the others, all of it: each line compares the number of gems of a colour with that of another, or with
// a number. A colour is its bit's place from 1; 0: no line, or, on the right, the number.
struct GemCondition
{
    enum class Operator : std::uint8_t
    {
        none = 0,
        less = 2,
        more = 3,
        at_least = 5,
    };

    std::uint32_t id = 0;
    std::array<std::uint8_t, 5> left{};
    std::array<Operator, 5> operators{};
    std::array<std::uint8_t, 5> right{};
    std::array<std::uint32_t, 5> numbers{};

    static constexpr auto table()
    {
        return describe("dbc_spell_item_enchantment_condition", column<&GemCondition::left>("Lt_operandType"),
                        column<&GemCondition::operators>("Operator"), column<&GemCondition::right>("Rt_operandType"),
                        column<&GemCondition::numbers>("Rt_operand"));
    }
};

// Enchantments that are as they are.
struct RandomProperty
{
    std::uint32_t id = 0;
    std::array<std::uint32_t, 5> enchantments{};

    static constexpr auto table()
    {
        return describe("dbc_item_random_properties", column<&RandomProperty::enchantments>("Enchantment"));
    }
};

// Since 2.x: each enchantment takes its share, in ten thousandths, of the item's points (suffix_points).
struct RandomSuffix
{
    std::uint32_t id = 0;
    std::array<std::uint32_t, 5> enchantments{};
    std::array<std::uint32_t, 5> shares{};

    static constexpr auto table()
    {
        return describe("dbc_item_random_suffix", column<&RandomSuffix::enchantments>("Enchantment").nullable(),
                        column<&RandomSuffix::shares>("AllocationPct").nullable());
    }
};

// Since 2.x. Its id is the level of the item; the places are those of suffix_points.
struct SuffixPoints
{
    std::uint32_t id = 0;
    std::array<std::uint16_t, 5> epic{};
    std::array<std::uint16_t, 5> rare{};
    std::array<std::uint16_t, 5> uncommon{};

    static constexpr auto table()
    {
        return describe("dbc_rand_prop_points", column<&SuffixPoints::epic>("Epic"), column<&SuffixPoints::rare>("Superior"),
                        column<&SuffixPoints::uncommon>("Good"));
    }
};

struct ItemSet
{
    std::uint32_t id = 0;
    std::array<std::uint32_t, 8> spells{};  // 0: none
    std::array<std::uint8_t, 8> pieces{};   // worn, for the spell of the same place to be there
    std::uint16_t required_skill = 0;       // of who wears it, 0: none
    std::uint16_t required_skill_rank = 0;

    static constexpr auto table()
    {
        return describe("dbc_item_set", column<&ItemSet::spells>("SetSpellID"), column<&ItemSet::pieces>("SetThreshold"),
                        column<&ItemSet::required_skill>("RequiredSkill"), column<&ItemSet::required_skill_rank>("RequiredSkillRank"));
    }
};

// 3.3.5a: an heirloom has the bonuses of these kinds, each a share, in ten thousandths, of the points of its place and of the level
// of who wears it. Beyond `last_level` it grows no more.
struct ScalingBonuses
{
    std::uint32_t id = 0;
    std::array<std::int32_t, 10> kinds{}; // the client's number of a bonus; -1: none
    std::array<std::uint32_t, 10> shares{};
    std::uint32_t last_level = 0;

    static constexpr auto table()
    {
        return describe("dbc_scaling_stat_distribution", column<&ScalingBonuses::kinds>("StatID"), column<&ScalingBonuses::shares>("Bonus"),
                        column<&ScalingBonuses::last_level>("Maxlevel"));
    }
};
// Those points at a level, and the armour, the damage a second and the spell power that go with it.
struct ScalingPoints
{
    std::uint32_t id = 0;
    std::uint32_t level = 0;
    std::uint32_t shoulder = 0;
    std::uint32_t trinket = 0;
    std::uint32_t one_hand = 0;
    std::uint32_t chest = 0;
    std::uint32_t ranged = 0;
    std::uint32_t ring = 0;
    std::uint32_t cloth_shoulder = 0;
    std::uint32_t leather_shoulder = 0;
    std::uint32_t mail_shoulder = 0;
    std::uint32_t plate_shoulder = 0;
    std::uint32_t cloth_chest = 0;
    std::uint32_t leather_chest = 0;
    std::uint32_t mail_chest = 0;
    std::uint32_t plate_chest = 0;
    std::uint32_t one_hand_damage = 0;
    std::uint32_t two_hands_damage = 0;
    std::uint32_t caster_one_hand_damage = 0;
    std::uint32_t caster_two_hands_damage = 0;
    std::uint32_t ranged_damage = 0;
    std::uint32_t wand_damage = 0;
    std::uint32_t spell_power = 0;

    static constexpr auto table()
    {
        using P = ScalingPoints;
        return describe("dbc_scaling_stat_values", column<&P::level>("Charlevel"), column<&P::shoulder>("ShoulderBudget"),
                        column<&P::trinket>("TrinketBudget"), column<&P::one_hand>("WeaponBudget1H"), column<&P::chest>("PrimaryBudget"),
                        column<&P::ranged>("RangedBudget"), column<&P::ring>("TertiaryBudget"),
                        column<&P::cloth_shoulder>("ClothShoulderArmor"), column<&P::leather_shoulder>("LeatherShoulderArmor"),
                        column<&P::mail_shoulder>("MailShoulderArmor"), column<&P::plate_shoulder>("PlateShoulderArmor"),
                        column<&P::cloth_chest>("ClothChestArmor"), column<&P::leather_chest>("LeatherChestArmor"),
                        column<&P::mail_chest>("MailChestArmor"), column<&P::plate_chest>("PlateChestArmor"),
                        column<&P::one_hand_damage>("WeaponDPS1H"), column<&P::two_hands_damage>("WeaponDPS2H"),
                        column<&P::caster_one_hand_damage>("SpellcasterDPS1H"), column<&P::caster_two_hands_damage>("SpellcasterDPS2H"),
                        column<&P::ranged_damage>("RangedDPS"), column<&P::wand_damage>("WandDPS"), column<&P::spell_power>("SpellPower"));
    }
};

struct ItemBonuses
{
    link::Expansion version = link::Expansion::classic;
    Table<ItemEnchantment> enchantments;
    Table<RandomProperty> properties;
    Table<RandomSuffix> suffixes; // empty in 1.12.1
    Table<SuffixPoints> points;   // likewise
    Table<ItemSet> sets;
    Table<GemProperties> gems;          // since 2.x
    Table<GemCondition> gem_conditions; // likewise
    Table<ScalingBonuses> scaling_bonuses; // 3.3.5a's
    Table<ScalingPoints> scaling_points;   // likewise

    [[nodiscard]] static cm::expected<ItemBonuses, std::string> read(ClientData& client);

    // The points a random suffix shares, by the item's level, its quality and where it is worn (InventoryType); 0: none.
    [[nodiscard]] std::uint32_t suffix_points(std::uint32_t item_level, std::uint8_t quality, std::uint8_t inventory_type) const noexcept;
    // The colours of the gem that gives this enchantment; 0: no gem gives it.
    [[nodiscard]] std::uint32_t gem_colors(std::uint32_t enchantment) const noexcept;
    [[nodiscard]] std::size_t memory() const noexcept; // in bytes
};

} // namespace cm::gamedata
