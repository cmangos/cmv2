// SPDX-License-Identifier: MIT
// What a spell does once it is cast. Done here, and nothing else yet: to harm one alone, by magic or with a weapon, to give points of combo, to
// stop a cast, to put an aura, to take some away, to heal, to give a power, to teach a spell, to go home, to raise the dead, to put a glyph, to go to its other
// set of talents.
//
// Its amounts are settled when it leaves (settled()), all it does when it lands: at once on who casts it, at the next turn on another, or after its
// flight (Later.h). What it does to one, it does in the order of its effects; but what flies puts its auras before it harms.
#pragma once

#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/Later.h"
#include "map/world/MapCopy.h"

#include <functional>
#include <random>

namespace cm::map::world
{

namespace spell_effect // Spell::effect, the clients' numbers
{
inline constexpr std::uint8_t damage = 2;
inline constexpr std::uint8_t teleport = 5;
inline constexpr std::uint8_t aura = 6;
inline constexpr std::uint8_t heal = 10;
inline constexpr std::uint8_t weapon_damage = 17;      // that of the weapon, and so much; what its school was is no matter here
inline constexpr std::uint8_t raise_a_part = 18; // the dead: a part of what they had
inline constexpr std::uint8_t ground = 27; // an area that keeps an aura on who is there: Ground.h
inline constexpr std::uint8_t energize = 30;
inline constexpr std::uint8_t weapon_part = 31;        // percent
inline constexpr std::uint8_t learn = 36;
inline constexpr std::uint8_t weapon_damage_too = 58;
inline constexpr std::uint8_t heal_as_much_as_mine = 67; // all the health of who casts
inline constexpr std::uint8_t dispel = 38;           // by dispel type
inline constexpr std::uint8_t trigger = 64; // casts another spell
inline constexpr std::uint8_t party_aura = 35; // and the next: AreaAuras.h
inline constexpr std::uint8_t raid_aura = 65;
inline constexpr std::uint8_t interrupt = 68;
inline constexpr std::uint8_t glyph = 74;
inline constexpr std::uint8_t script = 77;
inline constexpr std::uint8_t combo_points = 80;
inline constexpr std::uint8_t duel = 83;
inline constexpr std::uint8_t dispel_mechanic = 108;
inline constexpr std::uint8_t raise = 113; // so much health, and in its misc value so much mana
inline constexpr std::uint8_t normal_weapon_damage = 121; // as weapon_damage, for a normal speed: WeaponBlows.h
inline constexpr std::uint8_t steal = 126;
inline constexpr std::uint8_t heal_a_part = 136;
inline constexpr std::uint8_t energize_a_part = 137;
inline constexpr std::uint8_t sets_of_talents = 161; // how many
inline constexpr std::uint8_t set_of_talents = 162;  // goes to this one, from 1
} // namespace spell_effect
inline constexpr std::uint8_t home = 9; // an implicit target

[[nodiscard]] bool is_done_here(gamedata::Spell const& spell, std::size_t effect) noexcept;
// Its home is known.
[[nodiscard]] bool has_a_home(MapCopy const& m, entt::entity who);

// From 0 to 1, 1 left out. A test gives its own.
struct Dice
{
    std::function<float()> roll = [engine = std::mt19937{std::random_device{}()}]() mutable { // NOLINT(bugprone-random-generator-seed)
        return static_cast<float>(engine() >> 8U) / static_cast<float>(1U << 24U);
    };
};

[[nodiscard]] float roll(MapCopy& m); // the dice of the map

struct Leaving
{
    gamedata::Spell const& spell;
    entt::entity caster = entt::null;
    entt::entity on = entt::null; // itself, or another
    std::uint8_t effects = 0;     // for that one, a bit each
    spells::Caster const& how;
    bool hostile = false;         // it may be struck by it
    std::optional<std::int32_t> amount{}; // of its first effect, instead of what its row says: an aura set it off
    double left = 1;              // of its damage and of its healing: it jumped there
};
// Of an effect that is an aura, `amount` its own: with what the power and the talents of its caster make of it.
[[nodiscard]] double aura_amount(MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t i, spells::Caster const& how, double amount);
[[nodiscard]] SentSpell settled(MapCopy& m, Leaving const& leaving);
// All it does to that one: a Land of Later.h. Not to go home.
void land_spell(MapCopy& m, entt::entity from, entt::entity on, SentSpell const& sent);
void go_home(MapCopy& m, entt::entity who);      // has_a_home()

} // namespace cm::map::world
