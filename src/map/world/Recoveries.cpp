// SPDX-License-Identifier: MIT
#include "map/world/Recoveries.h"

#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Opcode;
using std::chrono::milliseconds;

namespace
{

struct AfterCombat
{
    std::uint32_t spell = 0;
    spells::ItemRecovery item{};
};
struct Recovering // goes with it
{
    spells::Cooldowns cooldowns;
    std::vector<AfterCombat> after_combat{};
};

void enter(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto const& character = r.get<Character>(who);
    auto& cooldowns = r.emplace<Recovering>(who).cooldowns;
    auto const now = time_of(m.now());
    // What went by since they were written, by the hour of the server.
    auto const written = std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    for (auto const& row : character.rows.character_spell_cooldown)
    {
        constexpr std::int64_t longest = std::int64_t{365} * 24 * 3600 * 1000; // whatever the row says
        auto const away = written - std::clamp<std::int64_t>(row.saved_at, 0, written);
        auto const end = [&](std::int64_t left) { return left > away ? now + std::min<std::int64_t>(left - away, longest) : 0; };
        spells::Cooldown one{.spell = static_cast<std::uint32_t>(row.spell_id), .item = static_cast<std::uint32_t>(row.item_entry),
            .category = static_cast<std::uint32_t>(row.category_id), .spell_end = end(row.remaining_ms), .category_end = end(row.category_remaining_ms)};
        if (one.spell_end != 0 || one.category_end != 0)
            cooldowns.restore(one);
    }
}

std::vector<gen::CharacterSpellCooldownRow> cooldown_rows(MapCopy const& m, entt::entity who)
{
    auto const now = time_of(m.now());
    auto const saved = std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::vector<gen::CharacterSpellCooldownRow> out;
    for (auto const& one : m.registry().get<Recovering>(who).cooldowns.all())
    {
        // Held until its aura ends: the aura is kept, and begins it.
        gen::CharacterSpellCooldownRow const row{.spell_id = static_cast<std::int32_t>(one.spell), .item_entry = static_cast<std::int32_t>(one.item),
            .category_id = static_cast<std::int32_t>(one.category), .remaining_ms = std::max<std::int64_t>(one.spell_end - now, 0),
            .category_remaining_ms = std::max<std::int64_t>(one.category_end - now, 0), .saved_at = saved};
        // One row for each spell: that of the item that holds it the longest.
        if (one.held || (row.remaining_ms == 0 && row.category_remaining_ms == 0))
            continue;
        auto const same = std::ranges::find(out, row.spell_id, &gen::CharacterSpellCooldownRow::spell_id);
        if (same == out.end())
            out.push_back(row);
        else if (std::max(same->remaining_ms, same->category_remaining_ms) < std::max(row.remaining_ms, row.category_remaining_ms))
            *same = row;
    }
    return out;
}

void land(MapCopy& m, entt::entity who)
{
    // Its client is told of them with its book, from its rows.
    m.registry().get<Character>(who).rows.character_spell_cooldown = cooldown_rows(m, who);
}

void save(MapCopy const& m, entt::entity who, Character& to)
{
    to.rows.character_spell_cooldown = cooldown_rows(m, who);
}

void fight_is_over(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Recovering>(who);
    if (its == nullptr)
        return;
    for (auto const& one : std::exchange(its->after_combat, {}))
        if (auto const* const spell = spell_of(m, one.spell);
            spell != nullptr && its->cooldowns.event(one.spell, spells::recovery(magic(m)->spells, *spell, caster_of(m, who, *spell), one.item), time_of(m.now())))
            m.send(who, Opcode::SMSG_COOLDOWN_EVENT, client::write_cooldown_event(one.spell, m.ref(who).guid));
}

void combat_ended(MapCopy& m, CombatEnded const& it)
{
    if (auto const who = m.find(it.who); who != entt::null)
        fight_is_over(m, who);
}

} // namespace

spells::Time time_of(Clock::time_point at)
{
    return std::chrono::duration_cast<milliseconds>(at.time_since_epoch()).count();
}

spells::Cooldowns& cooldowns_of(MapCopy& m, entt::entity who)
{
    return m.registry().get<Recovering>(who).cooldowns;
}
spells::Cooldowns const& cooldowns_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Recovering>(who).cooldowns;
}

void recovers_after_combat(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell)
{
    auto const item = cast.item ? cast.item->recovery : spells::ItemRecovery{};
    if (cast.triggered || !spells::recovery(magic(m)->spells, spell, caster_of(m, who, spell), item).after_combat)
        return;
    m.registry().get<Recovering>(who).after_combat.push_back({.spell = spell.id, .item = item});
    if (!in_combat(m, who))
        fight_is_over(m, who);
}

void aura_ended(MapCopy& m, std::uint64_t caster, gamedata::Spell const& spell)
{
    auto const who = m.find(caster);
    auto* const recovering = who == entt::null ? nullptr : m.registry().try_get<Recovering>(who);
    if (recovering == nullptr || (spell.attributes & spells::attribute::recovery_on_event) == 0)
        return;
    if (recovering->cooldowns.event(spell.id, spells::recovery(magic(m)->spells, spell, caster_of(m, who, spell)), time_of(m.now())))
        m.send(who, Opcode::SMSG_COOLDOWN_EVENT, client::write_cooldown_event(spell.id, caster));
}

void recoveries(Subjects& to)
{
    to.carries<Recovering>();
    to.enters(&enter);
    to.lands(&land);
    to.saves(&save);
    to.hears<CombatEnded>(&combat_ended);
}

} // namespace cm::map::world
