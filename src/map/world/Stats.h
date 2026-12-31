// SPDX-License-Identifier: MIT
// The characteristics of a player: made again from what it is, what it wears and what acts on it (game/stats), each time one of these
// changes; its health and its powers kept within them, and coming back every two seconds, the powers of 3.3.5a all the time.
// Without our tables, what it begins with.
#pragma once

#include "game/stats/Sources.h"
#include "game/stats/Stats.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <array>
#include <cstdint>
#include <span>

namespace cm::map::world
{

// What it wears: all of it, the bags too (a quiver counts).
struct Outfit
{
    std::span<const cm::stats::WornItem> items{};
    cm::stats::Item const* ammunition = nullptr;
};
// THE function that makes a player's characteristics again, told what it wears from now on: at its entry, each time something is put on,
// taken off, broken or mended. The spells its items and their sets give come and go with them. Nothing given: it wears nothing.
void recompute(MapCopy& m, entt::entity who, Outfit const& outfit);
// The same, still in what it wore: its auras, its level, its spells changed (settle() calls it).
void refresh_stats(MapCopy& m, entt::entity who);
// Null: they are not computed.
[[nodiscard]] cm::stats::Stats const* stats_of(MapCopy const& m, entt::entity who);
[[nodiscard]] std::uint8_t level_of(MapCopy const& m, entt::entity who);
// The attacks (1 the main hand, 2 the other, 4 the ranged one) for which it holds the weapon the spell asks; all when it asks none, or a piece of
// armour that is worn. 0: what it asks is not there.
[[nodiscard]] std::uint8_t attacks_for(MapCopy const& m, entt::entity who, gamedata::Spell const& spell);
// What it strikes, parries and blocks with, by attack (cm::stats::attack): whole, and as its form lets it.
struct Armed
{
    struct Hand
    {
        bool held = false;             // a weapon; the main hand strikes without one too
        std::uint32_t written_ms = 0;  // its speed before any haste, that of the bare hands without it
        std::uint32_t kind = 0;        // the subclass of the weapon, a bit; 0: none
        std::uint8_t school = 0;       // of what Stats::attacks says it strikes for
        cm::stats::Item::Damage more{}; // of another school besides, neither the power nor the bonuses count in it
    };
    std::array<Hand, cm::stats::attack::count> hands{};
    bool shield = false;
};
[[nodiscard]] Armed armed(MapCopy const& m, entt::entity who);
// From 1 to the last of its version: its experience is that of its beginning.
void set_level(MapCopy& m, entt::entity who, std::uint8_t level);

// The powers, by the clients' numbers: 0 mana, 1 rage, 3 energy, 6 runic power.
[[nodiscard]] std::uint8_t power_kind(MapCopy const& m, entt::entity who);
// In 3.3.5a as it is at this instant, that its client counts by itself: its field, told every two seconds, may be behind.
[[nodiscard]] std::uint32_t power_now(MapCopy const& m, entt::entity who, std::uint8_t power);
[[nodiscard]] std::uint32_t power_most(MapCopy const& m, entt::entity who, std::uint8_t power);
// Something that changes how fast they come and go is about to: what came until now is counted at the pace it had.
void count_powers(MapCopy& m, entt::entity who);
// Brought within 0 and the most. What it really won, or lost.
std::int64_t change_power(MapCopy& m, entt::entity who, std::uint8_t power, std::int64_t by);
// For a cast, whose end tells its client what is left.
void pay(MapCopy& m, entt::entity who, std::uint8_t power, std::uint32_t cost);
// More of it, none to the dead. What it really won. What takes some goes through its own door: Blows.h.
std::int64_t give_health(MapCopy& m, entt::entity who, std::int64_t more);
// It takes this form: a cat begins without energy, but for what a talent of 3.3.5a keeps, and a bear without rage.
void begins_a_form(MapCopy& m, entt::entity who, std::uint8_t form);
// Its mana comes back slower for five seconds.
void spent_mana(MapCopy& m, entt::entity who);

void tell_what_its_level_takes(MapCopy& m, entt::entity who); // of experience

} // namespace cm::map::world
