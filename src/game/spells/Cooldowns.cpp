// SPDX-License-Identifier: MIT
#include "game/spells/Cooldowns.h"

#include <algorithm>

namespace cm::spells
{

void Cooldowns::start(std::uint32_t spell, std::uint32_t item, Recovery const& recovery, Time now)
{
    if (recovery.global_ms > 0)
    {
        auto const end = now + recovery.global_ms;
        auto const same = std::ranges::find(m_globals, recovery.global_category, &Global::category);
        if (same == m_globals.end())
            m_globals.push_back({recovery.global_category, end});
        else
            same->end = std::max(same->end, end);
    }
    if (!recovery.on_event && recovery.spell_ms == 0 && recovery.category_ms == 0)
        return;
    Cooldown made{.spell = spell, .item = item, .category = recovery.category, .every_spell = recovery.every_spell,
                  .held = recovery.on_event};
    if (made.held) // those of its category wait with it
        made.category_end = recovery.category_ms > 0 ? never : 0;
    else
    {
        made.spell_end = recovery.spell_ms > 0 ? now + recovery.spell_ms : 0;
        made.category_end = recovery.category_ms > 0 ? now + recovery.category_ms : 0;
    }
    restore(made);
}

void Cooldowns::restore(Cooldown const& cooldown)
{
    std::erase_if(m_cooldowns, [&](Cooldown const& c) { return c.spell == cooldown.spell && c.item == cooldown.item; });
    m_cooldowns.push_back(cooldown);
}

bool Cooldowns::event(std::uint32_t spell, Recovery const& recovery, Time now)
{
    auto const held = std::ranges::find_if(m_cooldowns, [&](Cooldown const& c) { return c.spell == spell && c.held; });
    if (held == m_cooldowns.end())
        return false;
    held->held = false;
    held->spell_end = recovery.spell_ms > 0 ? now + recovery.spell_ms : 0;
    held->category_end = recovery.category_ms > 0 ? now + recovery.category_ms : 0;
    if (held->spell_end == 0 && held->category_end == 0)
        m_cooldowns.erase(held);
    return true;
}

void Cooldowns::clear(std::uint32_t spell)
{
    std::erase_if(m_cooldowns, [&](Cooldown const& c) { return c.spell == spell; });
}

void Cooldowns::clear_all()
{
    m_cooldowns.clear();
    m_globals.clear();
    m_locks.clear();
}

void Cooldowns::clear_global(std::uint32_t category)
{
    std::erase_if(m_globals, [&](Global const& g) { return g.category == category; });
}

void Cooldowns::lock_schools(std::uint8_t schools, Time end)
{
    m_locks.push_back({schools, end});
}

Time Cooldowns::left(gamedata::Spell const& spell, std::uint32_t item, std::uint32_t category, Time now) const noexcept
{
    if (category == 0)
        category = spell.category;
    Time end = now;
    for (auto const& c : m_cooldowns)
    {
        if (c.spell == spell.id && c.item == item)
        {
            if (c.held)
                return never;
            end = std::max(end, c.spell_end);
        }
        if ((c.category != 0 && c.category == category) || c.every_spell)
            end = std::max(end, c.category_end);
    }
    // Only what a silence stops is of a school that can be closed.
    if (spell.prevention_type == prevention::silence)
        for (auto const& lock : m_locks)
            if ((lock.schools & schools_of(spell)) != 0)
                end = std::max(end, lock.end);
    return end - now;
}

Time Cooldowns::global_left(gamedata::Spell const& spell, Time now) const noexcept
{
    if (spell.start_recovery_category == 0 && spell.start_recovery_time == 0)
        return 0;
    auto const same = std::ranges::find(m_globals, spell.start_recovery_category, &Global::category);
    return same == m_globals.end() ? 0 : std::max<Time>(0, same->end - now);
}

void Cooldowns::forget_ended(Time now)
{
    std::erase_if(m_cooldowns, [&](Cooldown const& c) { return !c.held && c.spell_end <= now && c.category_end <= now; });
    std::erase_if(m_globals, [&](Global const& g) { return g.end <= now; });
    std::erase_if(m_locks, [&](Lock const& lock) { return lock.end <= now; });
}

} // namespace cm::spells
