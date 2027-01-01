// SPDX-License-Identifier: MIT
// What a player knows: its spells and its skills. They live in its rows (Character::rows), as they are now. A new character is given those
// it is born with, once; that is written with it. Without the client's data there are none, and nothing is given.
#pragma once

#include "map/Tables.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace cm::map::world
{

// Null: the client's data are not there.
[[nodiscard]] Magic const* magic(MapCopy const& m);
[[nodiscard]] spells::Companions const& companions(MapCopy const& m); // by the rules of its realm; not without its data
// Null: so, or there is no such spell.
[[nodiscard]] gamedata::Spell const* spell_of(MapCopy const& m, std::uint32_t spell);

// It may cast it, or its passive acts. Not a rank that a better one took the place of.
[[nodiscard]] bool knows(MapCopy const& m, entt::entity who, std::uint32_t spell);
// What it is worth in a skill, without what raises it for a time; nothing: it has it not.
[[nodiscard]] std::optional<std::uint32_t> skill_value(MapCopy const& m, entt::entity who, std::uint32_t skill);

enum class Learnt : std::uint8_t
{
    yes,
    no_such_spell,
    known_already, // or a better rank
};
Learnt learn(MapCopy& m, entt::entity who, std::uint32_t spell);
bool unlearn(MapCopy& m, entt::entity who, std::uint32_t spell);
// Several at once, none in the place of another: what its talents and its glyphs give and take. Its client is told of each, then all is made
// again, once. What it put on itself with a spell that goes ends with it.
struct BookChange
{
    std::vector<std::uint32_t> gone{};
    std::vector<std::uint32_t> aside{}; // likewise, but kept for the day it comes back: a rank learned at a trainer's
    std::vector<std::uint32_t> come{};
};
void change_book(MapCopy& m, entt::entity who, BookChange const& change);
// Its skills, as they are at its level now.
void skills_at_level(MapCopy& m, entt::entity who);

} // namespace cm::map::world
