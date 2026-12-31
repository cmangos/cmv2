// SPDX-License-Identifier: MIT
#include "map/world/Undone.h"

#include "game/spells/Attributes.h"
#include "game/spells/Enemies.h"
#include "game/spells/Procs.h"
#include "game/spells/Targets.h"
#include "map/world/AuraRules.h"
#include "map/world/Book.h"
#include "map/world/Charges.h"
#include "map/world/Effects.h"
#include "map/world/Shared.h"
#include "map/world/SpellDamage.h"
#include "map/world/Spells.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <vector>

namespace cm::map::world
{

using link::Expansion;

namespace
{

constexpr std::uint16_t nothing_by_itself = 4; // Spell::effect_aura: what an area shows on who is there, when another effect strikes them

struct NotDone // spells said in the log already: of the map
{
    std::vector<std::uint32_t> said;
};

struct Asked
{
    Expansion version{};
    bool carries = false;            // what is carried is known
    Tables const* tables = nullptr;  // without them, what it casts or sets off is not looked at
    int depth = 0;                   // it is cast by another, that is cast by another...
};
constexpr int deepest = 3;

std::string whole(gamedata::Spell const& spell, bool on_unit, Asked const& asked);

// Of one that another casts: nobody aims it. `has_ground`: the other one keeps an area on the ground, where its channel goes.
std::string of_its_own(gamedata::Spell const& spell, bool has_ground, Asked asked)
{
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (spells::enemies_of(spell, i) == spells::Around::channel && !has_ground) // Mind Sear
            return "whom it leaves out is in no row";
    if (spells::aims_at_a_place(spell))
        return "where it goes is not known";
    if (++asked.depth > deepest)
        return "it casts others without an end";
    asked.carries = true;
    return whole(spell, spells::target_needed(spell).where == spells::Where::target, asked);
}

// An aura that nothing here handles by itself, but that sets something off.
std::string why_not_set_off(gamedata::Spell const& spell, std::size_t effect, Asked const& asked)
{
    auto const kind = spell.effect_aura.at(effect);
    auto const refused = std::format("nothing does its aura {} yet", kind);
    auto const* const procs = asked.tables == nullptr ? nullptr : asked.tables->procs(asked.version);
    // Of these kinds, what they set off is all they do: a dummy, a spell, damage, a script of its class, a spell with the amount of the effect.
    if (procs == nullptr || asked.tables->magic(asked.version) == nullptr || !std::ranges::contains(std::array<std::uint16_t, 5>{4, 42, 43, 112, 231}, kind))
        return refused;
    auto const lines = procs->of(spell.id);
    auto const line = std::ranges::find(lines, effect, &spells::ProcLine::effect);
    if (line == lines.end() || line->act == spells::ProcAct::breaks || line->act == spells::ProcAct::spend)
        return refused;
    if (line->act != spells::ProcAct::cast)
        return {};
    if (line->to == spells::ProcTo::pet)
        return "what it sets off is for a pet";
    auto const* const its = asked.tables->magic(asked.version)->spells.find(line->cast);
    if (its == nullptr)
        return refused;
    auto const why = of_its_own(*its, false, asked);
    return why.empty() ? why : std::format("it sets off the spell {}, and there {}", its->id, why);
}

// One of its effects casts another spell, at once or every few seconds.
std::string why_not_cast(gamedata::Spell const& spell, std::size_t effect, Asked const& asked)
{
    if (asked.tables == nullptr || asked.tables->magic(asked.version) == nullptr)
        return {};
    auto const number = static_cast<std::uint32_t>(spell.effect_trigger_spell.at(effect));
    if (number == 0)
        return "it names no spell to cast, a script says what it does";
    auto const* const its = asked.tables->magic(asked.version)->spells.find(number);
    if (its == nullptr)
        return "it casts a spell that is not known";
    auto const why = of_its_own(*its, spells::has_effect(spell, spell_effect::ground), asked);
    return why.empty() ? why : std::format("it casts the spell {}, and there {}", number, why);
}

std::string why_not_put(gamedata::Spell const& spell, std::size_t effect, Asked const& asked)
{
    auto const kind = spell.effect_aura.at(effect);
    if (is_handled(asked.version, kind))
        return {};
    if (spell.effect.at(effect) == spell_effect::ground)
        return kind == nothing_by_itself && spells::has_aura(spell, aura_kind::triggers) ? std::string{} : std::format("nothing does its aura {} yet", kind);
    return kind == aura_kind::triggers ? why_not_cast(spell, effect, asked) : why_not_set_off(spell, effect, asked);
}

std::string whole(gamedata::Spell const& spell, bool on_unit, Asked const& asked)
{
    if (spells::is_auto_repeat(spell) && asked.depth > 0)
        return "it repeats itself, for who asks for it"; // Shots.h
    if (!asked.carries && (std::ranges::any_of(spell.reagent, [](auto const item) { return item > 0; }) || spell.totem != std::array<std::uint32_t, 2>{} ||
                              spell.required_totem_category != std::array<std::uint16_t, 2>{}))
        return "it takes something, or asks for a tool";
    if (auto const why = left_to_a_script(spell, asked.version); !why.empty())
        return std::format("no row says all it does: {}", why);
    auto const reach = spells::reach_of(spell, on_unit);
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const effect = spell.effect.at(i);
        if (effect == 0 || does_nothing(spell, i) || casts_nothing(spell, i))
            continue;
        if (!is_done_here(spell, i))
            return std::format("nothing does its effect {} yet", effect);
        if (effect == spell_effect::aura || effect == spell_effect::ground || is_lent(effect))
            if (auto why = why_not_put(spell, i, asked); !why.empty())
                return why;
        if (effect == spell_effect::trigger)
            if (auto why = why_not_cast(spell, i, asked); !why.empty())
                return why;
        if (auto why = why_never_spent(spell, asked.version, asked.tables); !why.empty())
            return why;
        // Those two know the place that their second target speaks of: one's home, that of the flag of a duel.
        if (effect != spell_effect::teleport && effect != spell_effect::duel && ((reach.pet | reach.world | reach.unknown) >> i & 1U) != 0)
            return std::format("whom its effect {} is for is not known here ({}, {})", effect, spell.implicit_target_a.at(i), spell.implicit_target_b.at(i));
    }
    return {};
}

} // namespace

std::string not_done_here(gamedata::Spell const& spell, Expansion version, bool on_unit, bool carries, Tables const* tables)
{
    return whole(spell, on_unit, {.version = version, .carries = carries, .tables = tables});
}

std::string not_set_off_here(gamedata::Spell const& spell, std::size_t effect, Expansion version, Tables const* tables)
{
    return why_not_set_off(spell, effect, {.version = version, .carries = true, .tables = tables});
}

void say_undone(MapCopy& m, gamedata::Spell const& spell, std::string const& why)
{
    auto& said = m.registry().ctx().emplace<NotDone>().said;
    if (std::ranges::contains(said, spell.id))
        return;
    said.push_back(spell.id);
    m.shared().log.info("the spell {} ({}) is refused: {}", spell.id, spell.name, why);
}

} // namespace cm::map::world
