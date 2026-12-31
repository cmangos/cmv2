// SPDX-License-Identifier: MIT
#include "game/stats/Stats.h"

#include <cm/link/Expansion.h>

#include <algorithm>
#include <cmath>
#include <span>

namespace cm::stats
{

namespace
{

using link::Expansion;

enum ClassId : std::uint8_t
{
    warrior = 1,
    paladin = 2,
    hunter = 3,
    rogue = 4,
    priest = 5,
    death_knight = 6,
    shaman = 7,
    mage = 8,
    warlock = 9,
    druid = 11,
};

constexpr double skill_percent = 0.04;     // shown for a point of skill beyond 5 a level
constexpr std::uint32_t bare_hands_ms = 2000;
constexpr double bare_hands_damage = 1.0;  // the official off hand strikes for 1 to 1 (other servers: 1 to 2)
constexpr double off_hand_factor = 0.5;
constexpr double base_chance = 5.0;        // to parry, to block
constexpr double energy_a_second = 10.0;
constexpr double rage_a_second = 12.5;     // lost, in tenths: 2.5 points every two seconds (seen in 2.3.0)
constexpr double runes_a_second = 0.1;
constexpr double paws_level_max = 60;      // a druid's form strikes as a weapon of its level, up to this one
constexpr double paws_min = 0.85;          // damage a second, for a level
constexpr double paws_max = 1.25;

// A product of percents is a decimal number a binary one misses by a hair: 120 x 1.15 is 138, not 137.999...
constexpr double hair = 1.0e-6;

// Far beyond any character, and three of them still add up in an int32.
std::int32_t bounded(double value) noexcept
{
    constexpr double limit = 500'000'000;
    return static_cast<std::int32_t>(std::clamp(value, -limit, limit));
}

// Without its fraction, towards 0.
std::int32_t whole(double value) noexcept
{
    return bounded(std::trunc(value + (value < 0 ? -hair : hair)));
}

std::int32_t nearest(double value) noexcept
{
    return bounded(std::floor(value + 0.5 + hair));
}

// A percent as the official servers have it for health and mana, in 32 bits: what is 14 521.5 with 5 % more is a hair less, and
// is told as 14 521.
double single(double factor) noexcept
{
    return static_cast<double>(static_cast<float>(factor));
}

std::uint32_t positive(std::int32_t value) noexcept
{
    return static_cast<std::uint32_t>(std::max(value, 0));
}

float percent_shown(double value) noexcept
{
    return static_cast<float>(std::clamp(value, 0.0, 100.0));
}

// The points of health or mana of an attribute: 1 for each of its first 20, then `each`; none under 0.
double pool(std::int32_t attribute, double each) noexcept
{
    attribute = std::max(attribute, 0);
    auto const first = std::min(attribute, 20);
    return first + (attribute - first) * each;
}

// The attack power of an attribute: a point for each beyond 10. Weakened, it takes nothing from the rest.
double power_of(std::int32_t attribute) noexcept
{
    return std::max(0.0, attribute - 10.0);
}

template <Expansion version>
class Computation
{
public:
    Computation(ClassLevel const& rates, Character const& character, Modifiers const& modifiers,
                Worn const& worn) noexcept
        : m_rates{rates}
        , m_character{character}
        , m_modifiers{modifiers}
        , m_worn{worn}
        , m_totals{modifiers.totals()}
    {
    }

    // The order is that of what feeds what: attributes, armour, ratings, powers, then all that is read from them.
    Stats run() noexcept
    {
        attributes();
        resistances();
        ratings();
        pools();
        attack_power();
        attacks();
        avoidance();
        spells();
        regeneration();
        return m_out;
    }

private:
    [[nodiscard]] Total const& total(Channel channel, std::size_t index = 0) const noexcept
    {
        return m_totals[static_cast<std::size_t>(channel) + index];
    }
    // The bonuses of a channel that has neither an own value nor percents.
    [[nodiscard]] double flat(Channel channel, std::size_t index = 0) const noexcept
    {
        auto const& sums = total(channel, index);
        return sums.base + sums.bonus();
    }

    // What the other characteristics give to a channel; a line of zero power or armour gives nothing.
    [[nodiscard]] double part(Contribution const& line) const noexcept
    {
        auto const amount = static_cast<double>(line.amount);
        switch (line.stage)
        {
        case Stage::of_strength:
        case Stage::of_agility:
        case Stage::of_stamina:
        case Stage::of_intellect:
        case Stage::of_spirit:
        {
            auto const attribute = static_cast<std::size_t>(line.stage) - static_cast<std::size_t>(Stage::of_strength);
            return m_out.attributes[attribute] * amount / 100.0;
        }
        case Stage::of_attack_power: return m_out.attack_power.total * amount / 100.0;
        case Stage::of_armor: return m_out.resistances[0] / amount;
        default: return 0;
        }
    }
    [[nodiscard]] double parts(Channel channel, std::size_t index = 0) const noexcept
    {
        double sum = 0;
        for (auto const& line : m_modifiers.parts())
            if (line.channel == channel + index)
                sum += whole(part(line));
        return sum;
    }

    // An attribute without anything on the character: what the client is shown as its own.
    [[nodiscard]] std::int32_t own_attribute(std::size_t i) const noexcept
    {
        auto const& sums = total(Channel::strength, i);
        return whole((m_character.base.attributes[i] * sums.base_factor + sums.apart) * sums.lasting_factor);
    }
    void attributes() noexcept
    {
        for (std::size_t i = 0; i < m_out.attributes.size(); ++i)
        {
            auto const& sums = total(Channel::strength, i);
            auto const items = sums.base * sums.base_factor;
            // The percents of what is on it for a time are shown with the bonuses, whole; those that last, on both sides.
            auto const own = m_character.base.attributes[i] * sums.base_factor + sums.apart;
            auto const base = own_attribute(i);
            auto const passing = own * (sums.factor - sums.lasting_factor);
            m_out.attributes_up[i] = whole((std::max(items, 0.0) + sums.up) * sums.factor + std::max(passing, 0.0));
            m_out.attributes_down[i] = whole((std::min(items, 0.0) + sums.down) * sums.factor + std::min(passing, 0.0));
            m_out.attributes[i] = base + m_out.attributes_up[i] + m_out.attributes_down[i];
        }
    }

    void resistances() noexcept
    {
        for (std::size_t i = 0; i < m_out.resistances.size(); ++i)
        {
            auto const& sums = total(Channel::armor, i);
            double value = nearest(sums.base * sums.base_factor) + sums.apart + sums.bonus() + parts(Channel::armor, i);
            if (i == 0)
                value += 2.0 * agility();
            m_out.resistances[i] = std::max(0, whole(value * sums.factor));
            m_out.resistances_up[i] = whole(sums.up);
            m_out.resistances_down[i] = whole(sums.down);
        }
    }

    void ratings() noexcept
    {
        for (std::size_t i = 0; i < m_out.ratings.size(); ++i)
            m_out.ratings[i] = positive(whole(flat(Channel::rating, i) + parts(Channel::rating, i)));
        m_out.defense = m_character.defense_skill + whole(rated(rating::defense));
    }
    // What a rating is worth: percents, or points of skill or expertise. (No rating in 1.12.1: each is worth 0.)
    [[nodiscard]] double rated(std::size_t index) const noexcept
    {
        return m_out.ratings[index] * m_rates.ratings[index];
    }

    [[nodiscard]] double maximum(Channel channel, double own, double attribute = 0) const noexcept
    {
        auto const& sums = total(channel);
        return ((own + sums.base) * sums.base_factor + attribute + sums.bonus()) * single(sums.factor);
    }
    void pools() noexcept
    {
        auto const& base = m_character.base;
        // A tauren's twentieth is in its own health in 3.3.5a, without its fraction.
        auto const& health = total(Channel::health);
        m_out.base_health = positive(whole(base.health * health.base_factor));
        m_out.base_mana = base.mana;
        auto const all = (m_out.base_health + health.base * health.base_factor + pool(stamina(), 10) + health.bonus()) *
                         single(health.factor);
        m_out.max_health = positive(std::max(1, bounded(std::floor(all + 0.5))));
        if (base.mana != 0)
            m_out.max_mana = positive(bounded(std::floor(maximum(Channel::mana, base.mana, pool(intellect(), 15)) + 0.5)));
        m_out.max_rage = positive(nearest(maximum(Channel::rage, 1000)));
        m_out.max_energy = positive(nearest(maximum(Channel::energy, 100)));
        if constexpr (version >= Expansion::wotlk)
            m_out.max_runic_power = positive(nearest(maximum(Channel::runic_power, 1000)));
    }

    [[nodiscard]] double melee_power() const noexcept
    {
        double const level = m_character.level;
        switch (m_character.class_id)
        {
        case warrior:
        case paladin:
        case death_knight: return level * 3 + power_of(strength()) * 2;
        case rogue:
        case hunter: return level * 2 + power_of(strength()) + power_of(agility());
        case shaman:
            // 3.x: the agility counts as the rogue's does.
            if constexpr (version >= Expansion::wotlk)
                return level * 2 + power_of(strength()) + power_of(agility());
            else
                return level * 2 + power_of(strength()) * 2;
        case druid:
        {
            auto const& form = m_character.form;
            // No part of its level: the official druid 11 has 34 for 27 of strength (other servers: 67).
            return power_of(strength()) * 2 + (form.agility_attack_power ? agility() : 0) +
                   (form.feral ? flat(Channel::feral_attack_power) : 0.0);
        }
        default: return power_of(strength()) * (version >= Expansion::wotlk ? 2 : 1); // priest, mage, warlock
        }
    }
    [[nodiscard]] double ranged_power() const noexcept
    {
        double const level = m_character.level;
        switch (m_character.class_id)
        {
        case hunter:
            // 1.12.1: two points for each of agility.
            return level * 2 + agility() * (version == Expansion::classic ? 2.0 : 1.0) - 10;
        case rogue:
        case warrior: return level + agility() - 10;
        case druid: return m_character.form.feral ? 0 : agility() - 10;
        default: return agility() - 10;
        }
    }
    [[nodiscard]] AttackPower power(Channel channel, double own) const noexcept
    {
        auto const& sums = total(channel);
        AttackPower power;
        power.base = whole(std::max(0.0, own * sums.base_factor + sums.base + parts(channel)));
        power.up = whole(sums.up);
        power.down = whole(sums.down);
        power.percent = static_cast<float>(sums.factor - 1);
        power.total = std::max(0.0, (static_cast<double>(power.base) + power.up + power.down) * sums.factor);
        return power;
    }
    void attack_power() noexcept
    {
        m_out.attack_power = power(Channel::attack_power, melee_power());
        m_out.ranged_attack_power = power(Channel::ranged_attack_power, ranged_power());
    }

    void attacks() noexcept
    {
        auto const by_agility = m_rates.melee_crit_base + agility() * m_rates.melee_crit;
        for (std::size_t i = 0; i < attack::count; ++i)
        {
            bool const ranged = i == attack::ranged;
            auto& out = m_out.attacks[i];
            out.skill = m_character.weapon_skills[i] + whole(rated(rating::weapon_skill)) +
                        whole(rated(rating::weapon_skill_main + i));
            auto const crit = by_agility + flat(Channel::crit, i) +
                              rated(ranged ? rating::crit_ranged : rating::crit_melee);
            out.crit = {static_cast<float>(crit), percent_shown(crit + beyond(out.skill))};
            auto const hit = flat(Channel::hit, i) + rated(ranged ? rating::hit_ranged : rating::hit_melee);
            out.hit = static_cast<float>(hit);
            if (!ranged)
                out.expertise =
                    std::max(0, whole(rated(rating::expertise)) + whole(flat(Channel::expertise, i)));
            strike(i, out);
        }
    }
    // The damage of an attack and its time.
    void strike(std::size_t i, Attack& out) const noexcept
    {
        bool const ranged = i == attack::ranged;
        auto const& weapon = m_worn.weapons[i];
        bool const wand = ranged && weapon.wand;
        auto const& sums = wand ? total(Channel::wand_damage) : total(Channel::damage, i);
        auto const& speed = total(Channel::haste, i);
        auto const& form = m_character.form;
        bool const paws = !ranged && form.attack_time_ms != 0;
        bool const strikes = i == attack::main_hand || weapon.delay_ms != 0 ||
                             (i == attack::off_hand && m_character.can_dual_wield && !m_worn.off_hand_taken);

        // The speed: the haste rating at once, then each percent; the damage is that of the weapon's own speed.
        auto const unarmed = ranged ? 0U : bare_hands_ms;
        auto const delay = paws ? form.attack_time_ms : weapon.delay_ms != 0 ? weapon.delay_ms : unarmed;
        auto const faster = speed.factor * (1 + speed.up / 100) / (1 - speed.down / 100) *
                            (1 + rated(ranged ? rating::haste_ranged : rating::haste_melee) / 100);
        out.time_ms = positive(nearest(delay / faster));
        if (!strikes || (paws && i == attack::off_hand))
            return;

        double const seconds = delay / 1000.0;
        double min = weapon.delay_ms != 0 ? static_cast<double>(weapon.min) : bare_hands_damage;
        double max = weapon.delay_ms != 0 ? static_cast<double>(weapon.max) : bare_hands_damage;
        if (paws)
        {
            auto const level = std::min<double>(m_character.level, paws_level_max);
            min = level * paws_min * seconds;
            max = level * paws_max * seconds;
        }
        double by_power = 0; // for each second
        double ammunition_min = 0;
        double ammunition_max = 0;
        if (i == attack::off_hand)
            by_power = 2.0 * whole(m_out.attack_power.total / 2) / 14;
        else if (!ranged)
            by_power = m_out.attack_power.total / 14;
        else if (!wand)
        {
            by_power = nearest(m_out.ranged_attack_power.total) / 14.0;
            ammunition_min = static_cast<double>(m_worn.ammunition_min) * seconds;
            ammunition_max = static_cast<double>(m_worn.ammunition_max) * seconds;
        }
        double const own = sums.base + (by_power * seconds);
        auto factor = sums.factor * (i == attack::off_hand ? off_hand_factor : 1.0);
        if (wand && weapon.school < m_out.spell_damage_factor.size())
            factor *= total(Channel::spell_damage, weapon.school).factor;
        auto const damage = [&](double of_weapon, double ammunition) {
            auto const value = ((own + of_weapon) * sums.base_factor + sums.bonus()) * factor + ammunition;
            return static_cast<float>(std::max(0.0, value));
        };
        out.factor = static_cast<float>(factor);
        out.a_second = static_cast<float>((by_power * sums.base_factor * factor) + (ranged && !wand ? static_cast<double>(m_worn.ammunition_min) : 0.0));
        out.min = damage(min, ammunition_min);
        out.max = damage(max, ammunition_max);
    }

    // The points of a skill beyond 5 a level, as the client is shown them.
    [[nodiscard]] double beyond(std::int32_t skill) const noexcept
    {
        return (skill - m_character.level * 5) * skill_percent;
    }

    // What x percents of dodge or parry are worth in 3.3.5a, those beyond the character's own agility and its talents.
    [[nodiscard]] double diminished(double x, double most) const noexcept
    {
        if (most <= 0 || x <= 0)
            return x;
        return 1 / (1 / most + m_rates.avoidance_slope / x);
    }
    void avoidance() noexcept
    {
        // The points of defense: those of the skill as they are; those of the rating with the rest of what is diminished.
        auto const skill = beyond(m_character.defense_skill);
        auto const rated_skill = whole(rated(rating::defense)) * skill_percent;
        auto const chance = [&](double own, double beyond_own, double most) {
            auto const all = own + diminished(beyond_own + rated_skill, most);
            return Chance{static_cast<float>(all - rated_skill), percent_shown(all + skill)};
        };
        double const own_agility = version >= Expansion::wotlk ? std::min(agility(), own_attribute(1)) : agility();
        m_out.dodge = chance(m_rates.dodge_base + own_agility * m_rates.dodge + flat(Channel::dodge),
                             (agility() - own_agility) * m_rates.dodge + rated(rating::dodge), m_rates.dodge_most);
        if (m_character.can_parry)
            m_out.parry = chance(base_chance + flat(Channel::parry), rated(rating::parry), m_rates.parry_most);
        if (m_character.can_block)
            m_out.block = chance(base_chance + flat(Channel::block) + rated(rating::block), 0, 0);

        auto const& sums = total(Channel::block_value);
        auto const shield = sums.base + sums.bonus();
        auto const percents = sums.base_factor * sums.factor;
        // 3.3.5a: more of the strength, and the percent on the whole. One point away from what was seen, one time out of six.
        if constexpr (version >= Expansion::wotlk)
            m_out.block_value = positive(std::max(1, whole((shield + strength() * 0.5 - 10) * percents)));
        else
            m_out.block_value = positive(std::max(1, whole(shield * percents + strength() / 20.0 - 1)));
    }

    void spells() noexcept
    {
        auto const crit = m_rates.spell_crit_base + intellect() * m_rates.spell_crit +
                          rated(rating::crit_spell);
        for (std::size_t school = 0; school < m_out.spell_crit.size(); ++school)
        {
            auto const value = crit + flat(Channel::spell_crit, school);
            m_out.spell_crit[school] = {static_cast<float>(value), percent_shown(value)};
            auto const& sums = total(Channel::spell_damage, school);
            m_out.spell_damage_up[school] = whole(sums.base + sums.up + parts(Channel::spell_damage, school));
            m_out.spell_damage_down[school] = whole(sums.down);
            m_out.spell_damage_factor[school] = static_cast<float>(sums.factor);
        }
        m_out.healing = whole(flat(Channel::healing) + parts(Channel::healing));
        m_out.spell_hit = static_cast<float>(flat(Channel::spell_hit) + rated(rating::hit_spell));
        for (std::size_t school = 0; school < m_out.target_resistances.size(); ++school)
            m_out.target_resistances[school] = whole(flat(Channel::target_resistance, school));
        m_out.spell_penetration = std::ranges::max(std::span{m_out.target_resistances}.subspan(2));
        m_out.armor_penetration =
            static_cast<float>(flat(Channel::armor_penetration) + rated(rating::armor_penetration));
        m_out.cast_time_factor =
            static_cast<float>(1 / (total(Channel::cast_speed).factor * (1 + rated(rating::haste_spell) / 100)));
    }

    void regeneration() noexcept
    {
        auto const spirit = static_cast<double>(m_out.attributes[4]);
        if (m_character.base.mana != 0)
        {
            auto const& sums = total(Channel::mana_regen);
            auto from_spirit = m_rates.mana_regen_base + spirit * m_rates.mana_regen;
            if constexpr (version >= Expansion::tbc)
                from_spirit *= std::sqrt(std::max(0.0, static_cast<double>(intellect())));
            from_spirit *= sums.factor;
            double always = flat(Channel::mana_regen); // for five seconds; a part of an attribute is not rounded
            for (auto const& line : m_modifiers.parts())
                if (line.channel == Channel::mana_regen)
                    always += part(line);
            always /= 5;
            auto const kept = std::clamp(flat(Channel::mana_regen_casting), 0.0, 100.0) / 100;
            m_out.mana_regen = static_cast<float>(std::max(0.0, always + from_spirit));
            m_out.mana_regen_casting = static_cast<float>(std::max(0.0, always + from_spirit * kept));
        }

        auto const low = std::min(spirit, 50.0);
        auto const health = std::max(0.0, m_rates.health_regen_base + low * m_rates.health_regen_low +
                                              (spirit - low) * m_rates.health_regen_high);
        auto const& combat = total(Channel::health_regen_combat);
        m_out.health_regen = static_cast<float>(
            std::max(0.0, health * total(Channel::health_regen).factor + combat.bonus() / 5));
        // Seated: the spirit's part only, as other servers do.
        constexpr double seated = version == Expansion::classic ? 1.5 : 4.0 / 3.0;
        m_out.health_regen_seated = static_cast<float>(
            std::max(0.0, health * seated * total(Channel::health_regen).factor + combat.bonus() / 5));
        m_out.health_regen_combat =
            static_cast<float>(std::max(0.0, health * std::max(0.0, combat.base) / 100 + combat.bonus() / 5));
        m_out.energy_regen = static_cast<float>(energy_a_second * total(Channel::energy_regen).factor);
        m_out.rage_decay = static_cast<float>(rage_a_second * total(Channel::rage_decay).factor);
        m_out.rage_regen = static_cast<float>(flat(Channel::rage_regen) / 5);
        m_out.runic_regen = static_cast<float>(flat(Channel::runic_regen) / 5);
        for (std::size_t kind = 0; kind < m_out.rune_regen.size(); ++kind)
            m_out.rune_regen[kind] = static_cast<float>(runes_a_second * total(Channel::rune_regen, kind).factor);
    }

    [[nodiscard]] std::int32_t strength() const noexcept { return m_out.attributes[0]; }
    [[nodiscard]] std::int32_t agility() const noexcept { return m_out.attributes[1]; }
    [[nodiscard]] std::int32_t stamina() const noexcept { return m_out.attributes[2]; }
    [[nodiscard]] std::int32_t intellect() const noexcept { return m_out.attributes[3]; }

    ClassLevel const& m_rates;
    Character const& m_character;
    Modifiers const& m_modifiers;
    Worn const& m_worn;
    Totals m_totals;
    Stats m_out;
};

} // namespace

Stats compute(Expansion version, ClassLevel const& rates, Character const& character, Modifiers const& modifiers, Worn const& worn) noexcept
{
    switch (version)
    {
    case Expansion::classic: return Computation<Expansion::classic>{rates, character, modifiers, worn}.run();
    case Expansion::tbc: return Computation<Expansion::tbc>{rates, character, modifiers, worn}.run();
    case Expansion::wotlk: return Computation<Expansion::wotlk>{rates, character, modifiers, worn}.run();
    }
    return {};
}

} // namespace cm::stats
