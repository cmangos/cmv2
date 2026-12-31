// SPDX-License-Identifier: MIT
// What a spell takes from someone, from its row to the door of the blows (Blows.h).
//
//   when it leaves     its amount, with the power, the percents and the talents of its caster; and whether it is critical
//   when it arrives    what is resisted, what its target makes of it, what its shields take: harm(). They are its shields and its resistance of then
//
// A tick of an aura is the same: its amount is settled when the aura is put, and each goes through harm().
//
// Of a spell of several schools, the caster has the best of its powers and of its chances.
// Those that strike with a weapon (defense_type 2 and 3) go the same way: what differs is in WeaponBlows.h.
// Not here yet: what is sent back, what another one takes in its place, what a shield does when it breaks.
#pragma once

#include "game/combat/Damage.h"
#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/Blows.h"
#include "map/world/MapCopy.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::map::world
{

inline constexpr std::uint8_t of_magic = 1; // Spell::defense_type; 2 and 3 strike with a weapon, near and far

// --- When it leaves ---

// What the power of its caster adds to an effect: to one blow, one heal, or to each of its ticks. The one place that says it.
enum class PowerOf : std::uint8_t
{
    damage,
    healing,
};
// `dice`: from 0 to 1, for the one whose share is thrown (a finishing move of 3.3.5a).
[[nodiscard]] double added_by_power(
    MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t effect, spells::Caster const& how, PowerOf of, double dice = 0);
// An amount of damage of the spell, as its caster makes it. `tick`: that of each of its ticks.
[[nodiscard]] double damage_of(MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t effect, spells::Caster const& how, double amount,
    bool tick = false, double dice = 0);
// `on`: who may be harder to strike so; entt::null: whoever is helped by it.
[[nodiscard]] bool is_critical(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how);

// --- When it arrives ---

struct Harm
{
    gamedata::Spell const& spell;
    entt::entity by = entt::null; // nobody: it is gone. What it knew is left out
    entt::entity on = entt::null;
    std::uint8_t level = 1;       // of who cast it
    double amount = 0;            // damage_of()
    bool critical = false;
    bool tick = false;            // Hit::Kind::tick: `tell` says it then, or nobody does
    bool by_a_proc = false;
    FromCast from{};
};
using TellHarm = std::function<void(MapCopy&, Hit const&, Taken const&)>;
Taken harm(MapCopy& m, Harm const& harm, TellHarm const& tell = {});

// What is left of a heal: of its auras, the one that takes the most and the one that adds the most.
[[nodiscard]] double healing_taken(MapCopy const& m, entt::entity on, double amount);

// Whether its ticks may be critical, in 3.3.5a: an aura of who cast it says so of the spell; those of a Rupture always. `on`: as is_critical().
[[nodiscard]] bool is_critical_tick(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell);

// This effect is a script, and it does nothing: what the client says of the spell is all in its other ones.
[[nodiscard]] bool does_nothing(gamedata::Spell const& spell, std::size_t effect) noexcept;

// What this one takes of the damage of these schools, by its auras: 1.1 for a tenth more.
[[nodiscard]] double damage_taken(MapCopy const& m, entt::entity who, std::uint8_t schools);
// Its shields of magic, for combat::Defenses, and the mana that some of them cost.
struct Shields
{
    std::vector<combat::Shield> all{};
    std::vector<std::pair<std::uint32_t, std::size_t>> from{}; // the aura, its effect
    std::uint32_t mana = 0;
};
[[nodiscard]] Shields shields_of(MapCopy const& m, entt::entity who);
// What is left in them; those that are empty end. `mana`: what they cost.
void keep(MapCopy& m, entt::entity who, Shields const& shields, std::uint32_t mana);

// Another spell that its caster casts with it on the same one, that no row names: after a Power Word: Shield, no other for a while. 0: none.
[[nodiscard]] std::uint32_t goes_along(gamedata::Spell const& spell) noexcept;
// Something of the spell is in no row, and is for a script: why, for the log. Empty: its rows say it all.
[[nodiscard]] std::string_view left_to_a_script(gamedata::Spell const& spell, link::Expansion version) noexcept;

} // namespace cm::map::world
