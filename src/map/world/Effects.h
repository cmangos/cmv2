// SPDX-License-Identifier: MIT
// What a spell does once it is cast. Done here, and nothing else yet: to put an aura, to heal, to give a power, to teach a spell, to go home, to raise the dead,
// to put a glyph, to go to its other set of talents.
#pragma once

#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <functional>
#include <random>

namespace cm::map::world
{

namespace spell_effect // Spell::effect, the clients' numbers
{
inline constexpr std::uint8_t teleport = 5;
inline constexpr std::uint8_t aura = 6;
inline constexpr std::uint8_t heal = 10;
inline constexpr std::uint8_t raise_a_part = 18; // the dead: a part of what they had
inline constexpr std::uint8_t energize = 30;
inline constexpr std::uint8_t learn = 36;
inline constexpr std::uint8_t heal_as_much_as_mine = 67; // all the health of who casts
inline constexpr std::uint8_t glyph = 74;
inline constexpr std::uint8_t script = 77;
inline constexpr std::uint8_t duel = 83;
inline constexpr std::uint8_t raise = 113; // so much health, and in its misc value so much mana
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

struct Doing
{
    gamedata::Spell const& spell;
    entt::entity caster = entt::null;
    entt::entity target = entt::null; // the unit it is cast on; its caster when there is none
    bool on_unit = false;             // another than its caster
    spells::Caster const& how;
    std::uint32_t socket = 0;         // of a glyph
};
// On who casts, or on the unit it is cast on when that is another: all but to go home.
void do_effects(MapCopy& m, Doing const& doing, bool on_the_other);
void go_home(MapCopy& m, entt::entity who);      // has_a_home()

} // namespace cm::map::world
