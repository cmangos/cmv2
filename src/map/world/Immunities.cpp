// SPDX-License-Identifier: MIT
#include "map/world/Immunities.h"

#include "game/client/packets/Dispels.h"
#include "game/spells/Diminishing.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint32_t shielded = 0x80000000; // UNIT_FIELD_FLAGS
constexpr std::uint16_t immune_to_schools = 39;

struct Wears // what held it lately
{
    spells::Diminishing its;
    std::vector<std::pair<std::uint32_t, spells::DiminishingGroup>> there; // by Aura::id
};

std::uint64_t ms_of(Clock::time_point at)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count());
}

spells::DiminishingTimes times_of(MapCopy const& m)
{
    return {.forgotten_ms = static_cast<std::uint32_t>(time_of(m, rules::Rule::combat_control_forget).count()),
        .most_ms = static_cast<std::uint32_t>(time_of(m, rules::Rule::combat_control_time).count())};
}

// Percent: the most of what it has against the mechanics of the spell, its dispel type, magic.
float shortened(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    std::int64_t most = 0;
    auto const all_of = [&](std::uint16_t kind, std::uint32_t what) {
        std::int64_t sum = 0;
        each_effect(m, who, kind, [&](std::int64_t amount, std::uint32_t of, auto const&...) { sum += of == what ? amount : 0; });
        most = std::min(most, sum);
    };
    auto const of_a_mechanic = [&](std::uint32_t mechanic) {
        if (mechanic == 0)
            return;
        all_of(aura_kind::shorter_mechanic, mechanic);
        each_effect(m, who, aura_kind::shorter_mechanic_alone, [&](std::int64_t amount, std::uint32_t of, auto const&...) {
            if (of == mechanic)
                most = std::min(most, amount);
        });
    };
    of_a_mechanic(spell.mechanic);
    for (auto const mechanic : spell.effect_mechanic)
        of_a_mechanic(mechanic);
    if (client::since(link::Expansion::wotlk))
    {
        all_of(aura_kind::shorter_dispel_type, spell.dispel_type);
        all_of(aura_kind::shorter_defense_type, spell.defense_type);
    }
    return static_cast<float>(-most);
}

void show_flag(MapCopy& m, entt::entity who)
{
    auto const all = immunities_of(m, who);
    bool const now = std::ranges::any_of(all, [](spells::Immunity const& one) { return !one.harmful && one.spell->effect_aura.at(one.effect) == immune_to_schools; });
    auto const flags = m.get(who, Field::UNIT_FIELD_FLAGS);
    m.set(who, Field::UNIT_FIELD_FLAGS, now ? flags | shielded : flags & ~shielded, m.by(who));
}

void came(MapCopy& m, AuraPut const& it)
{
    if (auto const who = m.find(it.on); who != entt::null && m.registry().all_of<Player>(who))
        show_flag(m, who);
}
void went(MapCopy& m, AuraGone const& it)
{
    auto const who = m.find(it.on);
    if (who == entt::null || !m.registry().all_of<Player>(who))
        return;
    show_flag(m, who);
    auto* const wears = m.registry().try_get<Wears>(who);
    if (wears == nullptr)
        return;
    auto const at = std::ranges::find(wears->there, it.aura, &std::pair<std::uint32_t, spells::DiminishingGroup>::first);
    if (at == wears->there.end())
        return;
    wears->its.ended(at->second, ms_of(m.now()));
    wears->there.erase(at);
}

} // namespace

std::vector<spells::Immunity> immunities_of(MapCopy const& m, entt::entity who)
{
    std::vector<spells::Immunity> out;
    auto const* const auras = m.registry().try_get<Auras>(who);
    if (auras == nullptr)
        return out;
    for (auto const& aura : auras->all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !std::ranges::any_of(spell->effect_aura, spells::gives_immunity) || !acts(m, who, aura, *spell))
            continue;
        for (std::uint8_t i = 0; i < 3; ++i)
            if ((aura.effects >> i & 1U) != 0 && spells::gives_immunity(spell->effect_aura.at(i)))
                out.push_back({.spell = spell, .effect = i, .harmful = aura.harmful});
    }
    return out;
}

spells::Stopped stopped_by_immunity(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, std::uint8_t effects, bool hostile)
{
    auto const all = immunities_of(m, on);
    // What one does to oneself is no harm: a mage's own weariness, a part of its spell that comes back to it.
    return spells::stopped(all, {.spell = spell, .effects = effects, .harmful = caster != on && (hostile || !is_helpful(spell))});
}

bool immune_to_damage(MapCopy const& m, entt::entity who, std::uint8_t schools, gamedata::Spell const* by)
{
    return spells::immune_to_damage(immunities_of(m, who), schools, by);
}

spells::CastResult immunity_refusal(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, std::uint8_t effects, bool hostile)
{
    return spells::fails_when_immune(spell) && stopped_by_immunity(m, caster, on, spell, effects, hostile).whole ? spells::CastResult::immune : spells::CastResult::none;
}

void tell_immune(MapCopy const& m, entt::entity caster, entt::entity on, std::uint32_t spell, bool tick)
{
    m.send(watchers(m, on, true), Opcode::SMSG_SPELLORDAMAGE_IMMUNE,
        client::write_immune({.caster = m.ref(caster).guid, .target = m.ref(on).guid, .spell = spell, .tick = tick}));
}

bool purge(MapCopy& m, entt::entity who, gamedata::Spell const& spell)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const there = aura.harmful && aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
            there != nullptr && there->id != spell.id && spells::rids_of(spell, *there, aura.effects))
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    return !out.empty();
}

std::uint32_t held_for(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t ms, bool by_chance)
{
    auto const version = m.shared().version;
    auto const times = times_of(m);
    auto const group = spells::diminishing_group(version, spell, by_chance);
    std::uint8_t before = 0;
    if (auto const* const wears = m.registry().try_get<Wears>(who))
        before = wears->its.before(group, ms_of(m.now()), times);
    return spells::held_ms(version, spell, group, {.ms = ms, .before = before, .between_players = true, .shortened = shortened(m, who, spell)}, times);
}

void holds(MapCopy& m, entt::entity who, std::uint32_t aura, gamedata::Spell const& spell, bool by_chance)
{
    auto const group = spells::diminishing_group(m.shared().version, spell, by_chance);
    if (!spells::wears_out(m.shared().version, group, true))
        return;
    auto& wears = m.registry().get_or_emplace<Wears>(who);
    auto const now = ms_of(m.now());
    auto const times = times_of(m);
    auto const at = std::ranges::find(wears.there, aura, &std::pair<std::uint32_t, spells::DiminishingGroup>::first);
    if (at != wears.there.end()) // it was there, and begins again: it holds once
        wears.its.ended(at->second, now);
    else
        wears.there.emplace_back(aura, group);
    wears.its.began(group, now, times);
}

void immunities(Subjects& to)
{
    to.carries<Wears>();
    to.lands(&show_flag);
    to.hears<AuraPut>(&came);
    to.hears<AuraGone>(&went);
}

} // namespace cm::map::world
