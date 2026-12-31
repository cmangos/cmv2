// SPDX-License-Identifier: MIT
#include "map/world/StatFields.h"

#include "game/client/Version.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <array>
#include <bit>
#include <tuple>

namespace cm::map::world
{

using client::Field;

namespace
{

using Five = std::array<Field, 5>;
constexpr Five attributes{Field::UNIT_FIELD_STAT0, Field::UNIT_FIELD_STAT1, Field::UNIT_FIELD_STAT2, Field::UNIT_FIELD_STAT3, Field::UNIT_FIELD_STAT4};
constexpr Five up{Field::UNIT_FIELD_POSSTAT0, Field::UNIT_FIELD_POSSTAT1, Field::UNIT_FIELD_POSSTAT2, Field::UNIT_FIELD_POSSTAT3, Field::UNIT_FIELD_POSSTAT4};
constexpr Five down{
    Field::UNIT_FIELD_NEGSTAT0, Field::UNIT_FIELD_NEGSTAT1, Field::UNIT_FIELD_NEGSTAT2, Field::UNIT_FIELD_NEGSTAT3, Field::UNIT_FIELD_NEGSTAT4};
constexpr Five classic_up{
    Field::PLAYER_FIELD_POSSTAT0, Field::PLAYER_FIELD_POSSTAT1, Field::PLAYER_FIELD_POSSTAT2, Field::PLAYER_FIELD_POSSTAT3, Field::PLAYER_FIELD_POSSTAT4};
constexpr Five classic_down{
    Field::PLAYER_FIELD_NEGSTAT0, Field::PLAYER_FIELD_NEGSTAT1, Field::PLAYER_FIELD_NEGSTAT2, Field::PLAYER_FIELD_NEGSTAT3, Field::PLAYER_FIELD_NEGSTAT4};
constexpr std::uint32_t focus_of_all = 100; // as the official servers

// The bonuses of a power: those above 0 in the low half, those under it in the high one.
std::uint32_t bonuses(cm::stats::AttackPower const& power)
{
    auto const half = [](std::int32_t value) { return std::uint32_t{static_cast<std::uint16_t>(std::clamp(value, -0x7FFF, 0x7FFF))}; };
    return half(power.up) | half(power.down) << 16U;
}

} // namespace

void show_stats(MapCopy& m, entt::entity who, cm::stats::Stats const& s)
{
    auto const by = m.by(who);
    auto const word = [&](Field field, std::uint32_t value, std::size_t offset = 0) { m.set(who, field, value, by, static_cast<std::uint16_t>(offset)); };
    auto const number = [&](Field field, std::int32_t value, std::size_t offset = 0) { word(field, static_cast<std::uint32_t>(value), offset); };
    auto const real = [&](Field field, float value, std::size_t offset = 0) {
        word(field, value == 0 ? 0U : std::bit_cast<std::uint32_t>(value), offset); // -0 is 0
    };
    bool const classic = client::before(link::Expansion::tbc);

    for (std::size_t i = 0; i < attributes.size(); ++i)
    {
        number(attributes.at(i), s.attributes.at(i));
        number((classic ? classic_up : up).at(i), s.attributes_up.at(i));
        number((classic ? classic_down : down).at(i), s.attributes_down.at(i));
    }
    for (std::size_t i = 0; i < s.resistances.size(); ++i)
    {
        number(Field::UNIT_FIELD_RESISTANCES, s.resistances.at(i), i);
        number(classic ? Field::PLAYER_FIELD_RESISTANCEBUFFMODSPOSITIVE : Field::UNIT_FIELD_RESISTANCEBUFFMODSPOSITIVE, s.resistances_up.at(i), i);
        number(classic ? Field::PLAYER_FIELD_RESISTANCEBUFFMODSNEGATIVE : Field::UNIT_FIELD_RESISTANCEBUFFMODSNEGATIVE, s.resistances_down.at(i), i);
    }
    word(Field::UNIT_FIELD_BASE_HEALTH, s.base_health);
    word(Field::UNIT_FIELD_BASE_MANA, s.base_mana);
    word(Field::UNIT_FIELD_MAXHEALTH, s.max_health);
    word(Field::UNIT_FIELD_MAXPOWER1, s.max_mana);
    word(Field::UNIT_FIELD_MAXPOWER2, s.max_rage);
    word(Field::UNIT_FIELD_MAXPOWER3, focus_of_all);
    word(Field::UNIT_FIELD_MAXPOWER4, s.max_energy);
    word(Field::UNIT_FIELD_MAXPOWER7, s.max_runic_power);

    for (auto const& [power, base, mods, multiplier] :
        {std::tuple{&s.attack_power, Field::UNIT_FIELD_ATTACK_POWER, Field::UNIT_FIELD_ATTACK_POWER_MODS, Field::UNIT_FIELD_ATTACK_POWER_MULTIPLIER},
            std::tuple{&s.ranged_attack_power, Field::UNIT_FIELD_RANGED_ATTACK_POWER, Field::UNIT_FIELD_RANGED_ATTACK_POWER_MODS,
                Field::UNIT_FIELD_RANGED_ATTACK_POWER_MULTIPLIER}})
    {
        number(base, power->base);
        word(mods, bonuses(*power));
        real(multiplier, power->percent);
    }
    auto const& [main, off, ranged] = s.attacks;
    word(Field::UNIT_FIELD_BASEATTACKTIME, main.time_ms, 0);
    word(Field::UNIT_FIELD_BASEATTACKTIME, off.time_ms, 1);
    word(Field::UNIT_FIELD_RANGEDATTACKTIME, ranged.time_ms);
    real(Field::UNIT_FIELD_MINDAMAGE, main.min);
    real(Field::UNIT_FIELD_MAXDAMAGE, main.max);
    real(Field::UNIT_FIELD_MINOFFHANDDAMAGE, off.min);
    real(Field::UNIT_FIELD_MAXOFFHANDDAMAGE, off.max);
    real(Field::UNIT_FIELD_MINRANGEDDAMAGE, ranged.min);
    real(Field::UNIT_FIELD_MAXRANGEDDAMAGE, ranged.max);
    real(Field::UNIT_MOD_CAST_SPEED, s.cast_time_factor);
    real(Field::PLAYER_CRIT_PERCENTAGE, main.crit.shown);
    real(Field::PLAYER_OFFHAND_CRIT_PERCENTAGE, off.crit.shown);
    real(Field::PLAYER_RANGED_CRIT_PERCENTAGE, ranged.crit.shown);
    number(Field::PLAYER_EXPERTISE, main.expertise);
    number(Field::PLAYER_OFFHAND_EXPERTISE, off.expertise);
    real(Field::PLAYER_BLOCK_PERCENTAGE, s.block.shown);
    real(Field::PLAYER_DODGE_PERCENTAGE, s.dodge.shown);
    real(Field::PLAYER_PARRY_PERCENTAGE, s.parry.shown);
    word(Field::PLAYER_SHIELD_BLOCK, s.block_value);
    for (std::size_t school = 0; school < s.spell_crit.size(); ++school)
    {
        real(Field::PLAYER_SPELL_CRIT_PERCENTAGE1, s.spell_crit.at(school).shown, school);
        number(Field::PLAYER_FIELD_MOD_DAMAGE_DONE_POS, s.spell_damage_up.at(school), school);
        number(Field::PLAYER_FIELD_MOD_DAMAGE_DONE_NEG, s.spell_damage_down.at(school), school);
        real(Field::PLAYER_FIELD_MOD_DAMAGE_DONE_PCT, s.spell_damage_factor.at(school), school);
    }
    number(Field::PLAYER_FIELD_MOD_HEALING_DONE_POS, s.healing);
    number(Field::PLAYER_FIELD_MOD_TARGET_RESISTANCE, s.spell_penetration);
    number(Field::PLAYER_FIELD_MOD_TARGET_PHYSICAL_RESISTANCE, s.target_resistances[0]);
    real(Field::PLAYER_FIELD_MOD_HEALING_PCT, 1); // 3.3.5a: nothing changes them yet
    real(Field::PLAYER_FIELD_MOD_HEALING_DONE_PCT, 1);
    for (std::size_t i = 0; i < s.ratings.size(); ++i)
        word(Field::PLAYER_FIELD_COMBAT_RATING_1, s.ratings.at(i), i);
    show_regeneration(m, who, s);
}

void show_regeneration(MapCopy& m, entt::entity who, cm::stats::Stats const& s)
{
    using rules::Rule;
    auto const real = [&, by = m.by(who)](Field field, double value, std::uint16_t offset = 0) {
        m.set(who, field, value == 0 ? 0U : std::bit_cast<std::uint32_t>(static_cast<float>(value)), by, offset);
    };
    auto const rate = [&](Rule rule) { return m.shared().game.of(rule); };
    auto const mana = s.mana_regen * rate(Rule::regen_mana);
    auto const casting = s.mana_regen_casting * rate(Rule::regen_mana);
    real(Field::PLAYER_FIELD_MOD_MANA_REGEN, mana);
    real(Field::PLAYER_FIELD_MOD_MANA_REGEN_INTERRUPT, casting);
    // 3.3.5a, for each power: what makes the difference with what its client knows, 10 of energy won a second, 12.5 tenths of the two others lost.
    // The second one, in combat: nothing is lost there.
    constexpr std::uint16_t rage = 1;
    constexpr std::uint16_t energy = 3;
    constexpr std::uint16_t runic_power = 6;
    constexpr double known_energy = 10;
    constexpr double known_loss = 12.5;
    real(Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, mana);
    real(Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER, casting);
    for (auto const field : {Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER})
        real(field, s.energy_regen * rate(Rule::regen_energy) - known_energy, energy);
    real(Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, known_loss + s.rage_regen - s.rage_decay * rate(Rule::power_rage_loss), rage);
    real(Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER, s.rage_regen, rage);
    real(Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, known_loss + s.runic_regen - s.rage_decay * rate(Rule::power_runic_loss), runic_power);
    real(Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER, s.runic_regen, runic_power);
    // Its client shows by them how long a rune takes; at 0, that it is ready at once.
    for (std::uint16_t kind = 0; kind < s.rune_regen.size(); ++kind)
        real(Field::PLAYER_RUNE_REGEN_1, s.rune_regen.at(kind), kind);
}

} // namespace cm::map::world
