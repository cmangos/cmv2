// SPDX-License-Identifier: MIT
#include "game/stats/Sources.h"

#include <algorithm>
#include <map>
#include <utility>

namespace cm::stats
{

namespace
{

using link::Expansion;

constexpr std::uint32_t bit(std::size_t index) noexcept
{
    return 1U << index;
}

constexpr std::uint32_t melee_and_ranged(std::size_t melee) noexcept
{
    return bit(melee) | bit(melee + 1);
}
constexpr std::uint32_t three(std::size_t melee) noexcept
{
    return melee_and_ranged(melee) | bit(melee + 2);
}

// The ratings an item's bonus raises, by its type (12 and beyond), one bit each. "Hit", "critical strike" and "haste"
// alone are those of the weapons in 2.4.3; the spells' too since 3.x.
std::uint32_t ratings_of(std::uint32_t type, Expansion expansion) noexcept
{
    constexpr std::array<std::uint8_t, 19> single{
        rating::defense,          rating::dodge,            rating::parry,          rating::block,
        rating::hit_melee,        rating::hit_ranged,       rating::hit_spell,      rating::crit_melee,
        rating::crit_ranged,      rating::crit_spell,       rating::hit_taken_melee, rating::hit_taken_ranged,
        rating::hit_taken_spell,  rating::crit_taken_melee, rating::crit_taken_ranged, rating::crit_taken_spell,
        rating::haste_melee,      rating::haste_ranged,     rating::haste_spell};
    if (type >= 12 && type < 12 + single.size())
        return bit(single[type - 12]);
    bool const with_spells = expansion >= Expansion::wotlk;
    switch (type)
    {
    case 31: return with_spells ? three(rating::hit_melee) : melee_and_ranged(rating::hit_melee);
    case 32: return with_spells ? three(rating::crit_melee) : melee_and_ranged(rating::crit_melee);
    case 33: return three(rating::hit_taken_melee);
    case 34:
    case 35: return three(rating::crit_taken_melee); // 35: resilience
    case 36: return with_spells ? three(rating::haste_melee) : melee_and_ranged(rating::haste_melee);
    case 37: return bit(rating::expertise);
    case 44: return bit(rating::armor_penetration);
    default: return 0;
    }
}

// Lines of one source and spell.
class Lines
{
public:
    Lines(std::vector<Contribution>& out, Source source, std::uint32_t spell = 0, std::uint8_t effect = 0) noexcept
        : m_out{out}, m_source{source}, m_spell{spell}, m_effect{effect}
    {
    }

    void add(Channel channel, Stage stage, double amount) const
    {
        if (amount != 0)
            m_out.push_back({channel, stage, m_effect, m_source, m_spell, static_cast<float>(amount)});
    }
    // One line for each bit of the mask, from the channel on.
    void each(Channel first, std::size_t count, std::uint32_t mask, Stage stage, double amount) const
    {
        for (std::size_t i = 0; i < count; ++i)
            if ((mask & bit(i)) != 0)
                add(first + i, stage, amount);
    }

private:
    std::vector<Contribution>& m_out;
    Source m_source;
    std::uint32_t m_spell;
    std::uint8_t m_effect;
};

constexpr std::uint32_t every_school = 0x7F;
constexpr std::uint32_t magic_schools = 0x7E;
constexpr std::uint32_t resisted = 0x7D;      // all but the holy: no character was ever seen with a resistance to it
constexpr std::uint32_t spell_schools = 0x7C; // fire to arcane: what a spell penetrates

// A bonus by the client's number: the item's own (`own`: under the base percents) or an enchantment's.
void stat_lines(Lines const& lines, std::uint32_t type, std::int32_t amount, bool own, Expansion expansion)
{
    auto const stage = own ? Stage::base : Stage::bonus;
    switch (type)
    {
    case 0: return lines.add(Channel::mana, Stage::base, amount);
    case 1: return lines.add(Channel::health, Stage::base, amount);
    case 3: return lines.add(Channel::agility, stage, amount);
    case 4: return lines.add(Channel::strength, stage, amount);
    case 5: return lines.add(Channel::intellect, stage, amount);
    case 6: return lines.add(Channel::spirit, stage, amount);
    case 7: return lines.add(Channel::stamina, stage, amount);
    case 38: lines.add(Channel::attack_power, Stage::bonus, amount); [[fallthrough]];
    case 39: return lines.add(Channel::ranged_attack_power, Stage::bonus, amount);
    case 43: return lines.add(Channel::mana_regen, Stage::bonus, amount);
    case 45:
        lines.each(Channel::spell_damage, 7, magic_schools, Stage::bonus, amount);
        return lines.add(Channel::healing, Stage::bonus, amount);
    case 46: return lines.add(Channel::health_regen_combat, Stage::bonus, amount);
    case 47: return lines.each(Channel::target_resistance, 7, spell_schools, Stage::bonus, -1.0 * amount);
    case 48: return lines.add(Channel::block_value, Stage::bonus, amount);
    default: return lines.each(Channel::rating, rating::count, ratings_of(type, expansion), Stage::bonus, amount);
    }
}

// The weapons a druid's forms take their power from in 3.3.5a: every one it can hold in its hands.
constexpr std::uint32_t feral_weapons = 0x02A5F3;

} // namespace

Item at_level(gamedata::ItemBonuses const& book, Item const& item, std::uint8_t level)
{
    using Points = gamedata::ScalingPoints;
    using Which = std::pair<std::uint32_t, std::uint32_t Points::*>;
    constexpr std::array budgets{Which{0x01, &Points::shoulder}, Which{0x02, &Points::trinket}, Which{0x04, &Points::one_hand},
                                 Which{0x08, &Points::chest},    Which{0x10, &Points::ranged},  Which{0x40000, &Points::ring}};
    constexpr std::array armors{Which{0x20, &Points::cloth_shoulder},       Which{0x40, &Points::leather_shoulder},
                                Which{0x80, &Points::mail_shoulder},        Which{0x100, &Points::plate_shoulder},
                                Which{0x100000, &Points::cloth_chest},      Which{0x200000, &Points::leather_chest},
                                Which{0x400000, &Points::mail_chest},       Which{0x800000, &Points::plate_chest}};
    constexpr std::array damages{Which{0x200, &Points::one_hand_damage},         Which{0x400, &Points::two_hands_damage},
                                 Which{0x800, &Points::caster_one_hand_damage},  Which{0x1000, &Points::caster_two_hands_damage},
                                 Which{0x2000, &Points::ranged_damage},          Which{0x4000, &Points::wand_damage}};
    constexpr std::uint32_t two_hands = 0x400 | 0x1000;
    constexpr std::uint32_t with_spell_power = 0x8000;
    constexpr std::uint8_t spell_power = 45; // the client's number of the bonus

    auto const* const scaling = item.scaling != 0 ? book.scaling_bonuses.find(item.scaling) : nullptr;
    if (scaling == nullptr || item.scaling_mask == 0)
        return item;
    auto const at = std::min<std::uint32_t>(level, scaling->last_level);
    auto const rows = book.scaling_points.rows();
    auto const points = std::ranges::find(rows, at, &Points::level);
    if (points == rows.end())
        return item;
    auto const of = [&](auto const& all) {
        auto const which = std::ranges::find_if(all, [&](Which const& one) { return (item.scaling_mask & one.first) != 0; });
        return which == all.end() ? 0U : (*points).*(which->second);
    };

    Item out = item;
    out.bonuses = {};
    auto const budget = of(budgets);
    std::size_t next = 0;
    auto const add = [&](std::uint8_t type, std::uint32_t amount) {
        if (amount != 0 && next < out.bonuses.size())
            out.bonuses[next++] = {type, static_cast<std::int32_t>(amount)};
    };
    for (std::size_t i = 0; i < scaling->kinds.size(); ++i)
        if (scaling->kinds[i] >= 0 && scaling->kinds[i] <= 0xFF)
            add(static_cast<std::uint8_t>(scaling->kinds[i]), static_cast<std::uint32_t>(std::uint64_t{budget} * scaling->shares[i] / 10'000));
    if ((item.scaling_mask & with_spell_power) != 0)
        add(spell_power, points->spell_power);
    if (auto const armor = of(armors); armor != 0)
        out.armor = armor;
    if (auto const damage = of(damages); damage != 0)
    {
        float const spread = (item.scaling_mask & two_hands) != 0 ? 0.2F : 0.3F;
        float const each = static_cast<float>(damage) * static_cast<float>(item.delay_ms) / 1000;
        out.damages[0].min = each * (1 - spread);
        out.damages[0].max = each * (1 + spread);
    }
    return out;
}

GemCounts gem_counts(gamedata::ItemBonuses const& book, std::span<const WornItem> items)
{
    GemCounts counts{};
    for (auto const& worn : items)
    {
        if (worn.broken || worn.slot >= slot::equipment_end)
            continue;
        for (auto const enchantment : worn.enchantments)
        {
            auto const colors = book.gem_colors(enchantment);
            for (std::size_t i = 0; i < counts.size(); ++i)
                counts[i] += (colors & bit(i)) != 0 ? 1 : 0;
        }
    }
    return counts;
}

bool is_met(gamedata::ItemBonuses const& book, std::uint32_t condition, GemCounts const& gems) noexcept
{
    if (condition == 0)
        return true;
    auto const* const asked = book.gem_conditions.find(condition);
    if (asked == nullptr)
        return false;
    auto const count = [&](std::uint8_t color) { return color >= 1 && color <= gems.size() ? gems[color - 1U] : 0U; };
    for (std::size_t i = 0; i < asked->left.size(); ++i)
    {
        using enum gamedata::GemCondition::Operator;
        if (asked->left[i] == 0)
            continue;
        auto const mine = count(asked->left[i]);
        auto const other = asked->right[i] != 0 ? count(asked->right[i]) : asked->numbers[i];
        bool const met = asked->operators[i] == less       ? mine < other
                         : asked->operators[i] == more     ? mine > other
                         : asked->operators[i] == at_least ? mine >= other
                                                           : false;
        if (!met)
            return false;
    }
    return true;
}

void item_lines(gamedata::ItemBonuses const& book, WornItem const& worn, GemCounts const& gems, std::vector<Contribution>& out,
                std::vector<GivenSpell>& spells)
{
    if (worn.item == nullptr || worn.broken || worn.slot >= slot::bag_end)
        return;
    auto const& item = *worn.item;
    auto const expansion = book.version;
    Lines const lines{out, {Source::Kind::item, worn.slot}};
    for (auto const& bonus : item.bonuses)
        stat_lines(lines, bonus.type, bonus.amount, true, expansion);
    // 3.3.5a: the armour of a neck, a ring or a trinket is out of the reach of the base percents, and no field shows it as a bonus.
    bool const jewel = worn.slot == slot::neck || (worn.slot >= slot::finger_1 && worn.slot <= slot::trinket_2);
    lines.add(Channel::armor, jewel && expansion >= Expansion::wotlk ? Stage::apart : Stage::base, item.armor);
    for (std::size_t i = 0; i < item.resistances.size(); ++i)
        lines.add(Channel::armor + 1 + i, Stage::bonus, item.resistances[i]);
    lines.add(Channel::block_value, Stage::base, item.block);
    if (expansion >= Expansion::wotlk && worn.slot == slot::main_hand && item.item_class == item_class::weapon && item.item_subclass < 32 &&
        (feral_weapons & bit(item.item_subclass)) != 0 && item.delay_ms != 0)
    {
        double sum = 0;
        for (auto const& damage : item.damages)
            sum += (static_cast<double>(damage.min) + static_cast<double>(damage.max)) / 2;
        auto const power = static_cast<std::int32_t>(sum * 1000 / item.delay_ms * 14) - 767;
        lines.add(Channel::feral_attack_power, Stage::base, std::max(0, power));
    }
    for (auto const spell : item.spells)
        if (spell != 0)
            spells.push_back({spell, worn.slot, 0});

    // The enchantments. A random suffix's have no amount of their own: their share of the item's points.
    auto const* const suffix = worn.random < 0 ? book.suffixes.find(0U - static_cast<std::uint32_t>(worn.random)) : nullptr;
    for (auto const id : worn.enchantments)
    {
        auto const* const enchantment = id != 0 ? book.enchantments.find(id) : nullptr;
        if (enchantment == nullptr || !is_met(book, enchantment->condition, gems))
            continue;
        std::int32_t share = 0;
        if (suffix != nullptr)
            if (auto const at = std::ranges::find(suffix->enchantments, id); at != suffix->enchantments.end())
                share = static_cast<std::int32_t>(
                    std::uint64_t{suffix->shares[static_cast<std::size_t>(at - suffix->enchantments.begin())]} * worn.suffix_points / 10'000);
        for (std::size_t i = 0; i < enchantment->kinds.size(); ++i)
        {
            using enum gamedata::ItemEnchantment::Kind;
            auto const amount = enchantment->amounts[i] != 0 ? enchantment->amounts[i] : share;
            auto const argument = enchantment->arguments[i];
            switch (enchantment->kinds[i])
            {
            case damage:
                if (worn.slot >= slot::main_hand && worn.slot <= slot::ranged)
                    lines.add(Channel::damage + (std::size_t{worn.slot} - slot::main_hand), Stage::bonus, amount);
                break;
            case equip_spell:
                if (argument != 0)
                    spells.push_back({argument, worn.slot, share});
                break;
            case resistance:
                if (argument < 7)
                    lines.add(Channel::armor + argument, Stage::bonus, amount);
                break;
            case stat: stat_lines(lines, argument, amount, false, expansion); break;
            default: break; // cast on a hit or on use: the fight's
            }
        }
    }
}

std::vector<SetSpell> set_spells(gamedata::ItemBonuses const& book, std::span<const WornItem> items, std::span<const SkillRank> skills)
{
    std::map<std::uint32_t, std::size_t> pieces;
    for (auto const& worn : items)
        if (worn.item != nullptr && worn.item->item_set != 0 && worn.slot < slot::equipment_end)
            ++pieces[worn.item->item_set];
    std::vector<SetSpell> spells;
    for (auto const& [id, count] : pieces)
    {
        auto const* const set = book.sets.find(id);
        if (set == nullptr)
            continue;
        if (set->required_skill != 0 && std::ranges::none_of(skills, [&](SkillRank const& s) {
                return s.skill == set->required_skill && s.rank >= set->required_skill_rank;
            }))
            continue;
        for (std::size_t i = 0; i < set->spells.size(); ++i)
            if (set->spells[i] != 0 && set->pieces[i] <= count)
                spells.push_back({id, set->spells[i]});
    }
    return spells;
}

Worn worn_weapons(std::span<const WornItem> items, Item const* ammunition)
{
    Worn worn;
    std::uint8_t launcher = 0;
    for (auto const& held : items)
    {
        if (held.slot < slot::main_hand || held.slot > slot::ranged || held.item == nullptr)
            continue;
        auto const& item = *held.item;
        std::size_t const at = std::size_t{held.slot} - slot::main_hand;
        if (at == attack::off_hand && item.item_class != item_class::weapon)
            worn.off_hand_taken = true;
        if (item.item_class != item_class::weapon || held.broken || item.delay_ms == 0)
            continue;
        worn.weapons[at] = {.min = item.damages[0].min,
                            .max = item.damages[0].max,
                            .delay_ms = item.delay_ms,
                            .wand = item.item_subclass == weapon_kind::wand,
                            .school = item.damages[0].school};
        if (at == attack::ranged)
            launcher = item.item_subclass;
    }
    // Arrows for a bow or a crossbow, bullets for a gun (the projectiles' subclasses are the bow's and the gun's).
    bool const arrows = launcher == weapon_kind::bow || launcher == weapon_kind::crossbow;
    if (ammunition != nullptr && ammunition->item_class == item_class::projectile &&
        ammunition->item_subclass == (arrows ? weapon_kind::bow : weapon_kind::gun) && (arrows || launcher == weapon_kind::gun))
    {
        worn.ammunition_min = ammunition->damages[0].min;
        worn.ammunition_max = ammunition->damages[0].max;
    }
    return worn;
}

std::uint16_t weapon_skill(Item const& item) noexcept
{
    // By subclass: axes, two-handed axes, bows, guns, maces, two-handed maces, polearms, swords, two-handed swords,
    // staves, fists (the unarmed one), daggers, thrown, crossbows, wands, fishing poles.
    constexpr std::array<std::uint16_t, 21> skills{44, 172, 45, 46, 54, 160, 229, 43,  55,  0,  136,
                                                   0,  0,   162, 0, 173, 176, 0,  226, 228, 356};
    if (item.item_class != item_class::weapon || item.item_subclass >= skills.size())
        return 0;
    return skills[item.item_subclass];
}

bool aura_lines(Expansion expansion, AuraEffect const& aura, Source source, std::vector<Contribution>& out)
{
    Lines const lines{out, source, aura.spell, aura.effect};
    auto const mask = static_cast<std::uint32_t>(aura.misc);
    double const amount = aura.amount;
    std::uint32_t const attacks = aura.asks_weapon ? aura.attacks & 7U : 7U;
    // Strength to spirit; -1 (and -2, in other servers) is every one.
    auto const attributes = [&](Stage stage) {
        if (aura.misc < -2 || aura.misc > 4)
            return false;
        lines.each(Channel::strength, 5, aura.misc < 0 ? 0x1FU : bit(static_cast<std::size_t>(aura.misc)), stage,
                   amount);
        return true;
    };
    auto const part_of = [&](Channel channel, std::int32_t attribute) {
        if (attribute < 0 || attribute > 4)
            return false;
        lines.add(channel, static_cast<Stage>(static_cast<std::size_t>(Stage::of_strength) +
                                              static_cast<std::size_t>(attribute)),
                  amount);
        return true;
    };
    auto const power = [&](Stage stage) {
        switch (aura.misc)
        {
        case 0: lines.add(Channel::mana, stage, amount); return true;
        case 1: lines.add(Channel::rage, stage, amount); return true;
        case 3: lines.add(Channel::energy, stage, amount); return true;
        case 6: lines.add(Channel::runic_power, stage, amount); return true;
        default: return false;
        }
    };

    // The attribute a part is of: 1.12.1 has no second value and knows one for each type (its core's).
    auto const attribute_of = [&](std::int32_t value, std::int32_t classic) {
        return expansion == Expansion::classic ? classic : value;
    };

    switch (aura.type)
    {
    case 9: lines.add(Channel::haste, Stage::percent, amount); return true; // MOD_ATTACKSPEED: the main hand's
    case 13: // MOD_DAMAGE_DONE: of the schools
        if ((mask & 1U) != 0)
            lines.each(Channel::damage, 3, attacks, Stage::bonus, amount);
        else if (aura.asks_weapon && (attacks & 4U) != 0) // a wand's
            lines.add(Channel::wand_damage, Stage::bonus, amount);
        if (!aura.asks_weapon)
            lines.each(Channel::spell_damage, 7, mask, Stage::bonus, amount);
        return true;
    case 22: // MOD_RESISTANCE: a race's is not shown as a bonus (2.4.1: a dwarf's frost, an elf's nature)
        lines.each(Channel::armor, 7, mask & resisted,
                   source.kind == Source::Kind::passive && (mask & 1U) == 0 ? Stage::base : Stage::bonus, amount);
        return true;
    case 29: // MOD_STAT: a passive's is the character's own, for the client
        return attributes(source.kind == Source::Kind::passive ? Stage::apart : Stage::bonus);
    case 34:                                      // MOD_INCREASE_HEALTH
    case 230:                                     // MOD_INCREASE_MAX_HEALTH
    case 250: lines.add(Channel::health, Stage::bonus, amount); return true; // MOD_INCREASE_HEALTH_2
    case 35: return power(Stage::bonus);          // MOD_INCREASE_ENERGY
    case 47: lines.add(Channel::parry, Stage::bonus, amount); return true;
    case 49: lines.add(Channel::dodge, Stage::bonus, amount); return true;
    case 51: lines.add(Channel::block, Stage::bonus, amount); return true;
    case 52: lines.each(Channel::crit, 3, attacks, Stage::bonus, amount); return true; // MOD_CRIT_PERCENT
    case 54: lines.each(Channel::hit, 3, attacks, Stage::bonus, amount); return true;  // MOD_HIT_CHANCE
    case 55: lines.add(Channel::spell_hit, Stage::bonus, amount); return true;
    case 57: lines.each(Channel::spell_crit, 7, every_school, Stage::bonus, amount); return true;
    case 71: lines.each(Channel::spell_crit, 7, mask, Stage::bonus, amount); return true;
    case 65: lines.add(Channel::cast_speed, Stage::percent, amount); return true; // MOD_CASTING_SPEED_NOT_STACK
    case 79: // MOD_DAMAGE_PERCENT_DONE
        if ((mask & 1U) != 0)
            lines.each(Channel::damage, 3, attacks, Stage::percent, amount);
        else if (aura.asks_weapon && (attacks & 4U) != 0)
            lines.add(Channel::wand_damage, Stage::percent, amount);
        if (!aura.asks_weapon)
            lines.each(Channel::spell_damage, 7, mask, Stage::percent, amount);
        return true;
    case 80: return attributes(Stage::base_percent); // MOD_PERCENT_STAT
    case 83: lines.each(Channel::armor, 7, mask & resisted, Stage::base, amount); return true;
    case 84: // MOD_REGEN: health every five seconds, in a fight too. A meal's or a totem's, cast for a time, is no
             // characteristic: it comes with the casting, by its own period.
        if (source.kind == Source::Kind::aura)
            return false;
        lines.add(Channel::health_regen_combat, Stage::bonus, amount);
        return true;
    case 85: // MOD_POWER_REGEN: for five seconds
        switch (aura.misc)
        {
        case 0: lines.add(Channel::mana_regen, Stage::bonus, amount); return true;
        case 1: lines.add(Channel::rage_regen, Stage::bonus, amount); return true;
        case 6: lines.add(Channel::runic_regen, Stage::bonus, amount); return true;
        default: return false;
        }
    case 88: lines.add(Channel::health_regen, Stage::percent, amount); return true;
    case 99: lines.add(Channel::attack_power, Stage::bonus, amount); return true;
    case 101: lines.each(Channel::armor, 7, mask & resisted, Stage::percent, amount); return true;
    case 110: // MOD_POWER_REGEN_PERCENT
        switch (aura.misc)
        {
        case 0: lines.add(Channel::mana_regen, Stage::percent, amount); return true;
        case 1: lines.add(Channel::rage_decay, Stage::percent, amount); return true;
        case 3: lines.add(Channel::energy_regen, Stage::percent, amount); return true;
        case 5: // runes, of one kind
            if (aura.misc_b < 0 || aura.misc_b > 3)
                return false;
            lines.add(Channel::rune_regen + static_cast<std::size_t>(aura.misc_b), Stage::percent, amount);
            return true;
        default: return false;
        }
    case 116: lines.add(Channel::health_regen_combat, Stage::base, amount); return true;
    case 122: lines.add(Channel::damage + attack::off_hand, Stage::percent, amount); return true;
    case 123: lines.each(Channel::target_resistance, 7, mask, Stage::bonus, amount); return true;
    case 124: lines.add(Channel::ranged_attack_power, Stage::bonus, amount); return true;
    case 132: return power(Stage::percent);
    case 133: lines.add(Channel::health, Stage::percent, amount); return true;
    case 134: lines.add(Channel::mana_regen_casting, Stage::bonus, amount); return true;
    case 135: lines.add(Channel::healing, Stage::bonus, amount); return true;
    case 137: return attributes(Stage::percent); // MOD_TOTAL_STAT_PERCENTAGE
    case 138: lines.each(Channel::haste, 3, 3, Stage::percent, amount); return true;
    case 140: lines.add(Channel::haste + attack::ranged, Stage::percent, amount); return true;
    case 141: lines.add(Channel::haste + attack::ranged, Stage::exclusive, amount); return true; // a quiver's
    case 142: lines.each(Channel::armor, 7, mask & resisted, Stage::base_percent, amount); return true;
    case 143: lines.each(Channel::armor, 7, mask & resisted, Stage::exclusive, amount); return true;
    case 150: lines.add(Channel::block_value, Stage::percent, amount); return true;
    case 158: lines.add(Channel::block_value, Stage::bonus, amount); return true;
    case 161: lines.add(Channel::health_regen_combat, Stage::bonus, amount); return true;
    case 166: lines.add(Channel::attack_power, Stage::percent, amount); return true;
    case 167: lines.add(Channel::ranged_attack_power, Stage::percent, amount); return true;
    case 174: // MOD_SPELL_DAMAGE_OF_STAT_PERCENT
    {
        auto const attribute = attribute_of(aura.misc_b, 4);
        if (attribute < 0 || attribute > 4)
            return false;
        for (std::size_t school = 0; school < 7; ++school)
            if ((mask & bit(school)) != 0)
                part_of(Channel::spell_damage + school, attribute);
        return true;
    }
    case 175: return part_of(Channel::healing, attribute_of(aura.misc, 4));
    case 182: // MOD_RESISTANCE_OF_STAT_PERCENT
        if (auto const attribute = attribute_of(aura.misc_b, 3); attribute >= 0 && attribute <= 4)
        {
            if ((mask & 1U) != 0)
                part_of(Channel::armor, attribute);
            return true;
        }
        return false;
    case 189: // MOD_RATING
    {
        // The skill with a kind of weapon: that of the attacks that have one.
        auto ratings = mask;
        if (aura.asks_weapon && (ratings & bit(rating::weapon_skill)) != 0)
            ratings = (ratings & ~bit(rating::weapon_skill)) | (attacks << rating::weapon_skill_main);
        lines.each(Channel::rating, rating::count, ratings, Stage::bonus, amount);
        return true;
    }
    case 192: lines.each(Channel::haste, 3, 7, Stage::percent, amount); return true; // MOD_MELEE_RANGED_HASTE
    case 193: // HASTE_ALL
        lines.each(Channel::haste, 3, 7, Stage::percent, amount);
        lines.add(Channel::cast_speed, Stage::percent, amount);
        return true;
    case 212: return part_of(Channel::ranged_attack_power, aura.misc);
    case 216: lines.add(Channel::cast_speed, Stage::percent, amount); return true;
    case 217: lines.add(Channel::haste, Stage::percent, amount); return true;
    case 218: lines.add(Channel::haste + attack::ranged, Stage::percent, amount); return true;
    case 219: return part_of(Channel::mana_regen, aura.misc);
    case 220: // MOD_RATING_FROM_STAT (used since 3.x)
        if (aura.misc_b < 0 || aura.misc_b > 4)
            return false;
        for (std::size_t i = 0; i < rating::count; ++i)
            if ((mask & bit(i)) != 0)
                part_of(Channel::rating + i, aura.misc_b);
        return true;
    case 237: // MOD_SPELL_DAMAGE_OF_ATTACK_POWER
        for (std::size_t school = 0; school < 7; ++school)
            if ((mask & bit(school)) != 0)
                lines.add(Channel::spell_damage + school, Stage::of_attack_power, amount);
        return true;
    case 238: lines.add(Channel::healing, Stage::of_attack_power, amount); return true;
    case 240: lines.each(Channel::expertise, 2, attacks, Stage::bonus, amount); return true;
    case 268: return part_of(Channel::attack_power, aura.misc); // 3.x from here
    case 280: lines.add(Channel::armor_penetration, Stage::bonus, amount); return true;
    case 282: lines.add(Channel::health, Stage::base_percent, amount); return true; // a tauren's
    case 285: lines.add(Channel::attack_power, Stage::of_armor, amount); return true;
    case 290:
        lines.each(Channel::crit, 3, 7, Stage::bonus, amount);
        lines.each(Channel::spell_crit, 7, every_school, Stage::bonus, amount);
        return true;
    default: return false;
    }
}

bool raise_skill(AuraEffect const& aura, std::vector<SkillBonus>& bonuses)
{
    constexpr std::uint16_t mod_skill = 30;
    constexpr std::uint16_t mod_skill_lasting = 98; // a talent's, a race's
    if ((aura.type != mod_skill && aura.type != mod_skill_lasting) || aura.misc <= 0 || aura.misc > 0xFFFF)
        return false;
    auto const skill = static_cast<std::uint16_t>(aura.misc);
    auto found = std::ranges::find(bonuses, skill, &SkillBonus::skill);
    if (found == bonuses.end())
        found = bonuses.insert(found, {skill, 0, 0});
    // The client is told each in 16 bits.
    auto& bonus = aura.type == mod_skill ? found->temporary : found->lasting;
    bonus = static_cast<std::int32_t>(std::clamp<std::int64_t>(std::int64_t{bonus} + aura.amount, -0x7FFF, 0x7FFF));
    return true;
}

} // namespace cm::stats
