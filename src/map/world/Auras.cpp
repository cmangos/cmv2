// SPDX-License-Identifier: MIT
#include "map/world/Auras.h"

#include "game/client/packets/Auras.h"
#include "game/client/packets/Vitals.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraDisplay.h"
#include "map/world/AuraRules.h"
#include "map/world/AuraWeighing.h"
#include "map/world/Book.h"
#include "map/world/Controls.h"
#include "map/world/Emotes.h"
#include "map/world/MoveModes.h"
#include "map/world/OwnAuras.h"
#include "map/world/Recoveries.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Speeds.h"
#include "map/world/SpellDamage.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"
#include "map/world/Ticks.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr std::uint8_t warrior = 1;
constexpr std::uint32_t battle_stance = 2457;
constexpr std::uint32_t ends_out_of_the_world = 0x00080000; // Spell::aura_interrupt_flags: at a change of map, at a logout

constexpr std::int64_t longest_kept = std::int64_t{365} * 24 * 3600 * 1000; // ms: no aura lasts longer, whatever its row says

Auras& auras_of(MapCopy& m, entt::entity who)
{
    return m.registry().get<Auras>(who);
}
Auras const& auras_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Auras>(who);
}

void it_is_gone(MapCopy& m, entt::entity who, Aura const& aura, Ending why)
{
    if (aura.origin == Aura::Origin::cast)
        happened(m, AuraGone{.on = m.ref(who), .caster = aura.caster, .aura = aura.id, .spell = aura.spell, .harmful = aura.harmful, .why = why});
}

// --- To come and to go ---

void wake(MapCopy& m, entt::entity who, Deadline const& deadline);

// The nearest of its ticks and of its ends: one deadline is enough. One set before that comes sooner does as well: it looks again then.
void wake_in_time(MapCopy& m, entt::entity who)
{
    auto& auras = auras_of(m, who);
    std::optional<Clock::time_point> nearest;
    auto const look = [&](Clock::time_point at) { nearest = nearest ? std::min(*nearest, at) : at; };
    for (auto const& aura : auras.all)
    {
        for (std::size_t i = 0; i < 3; ++i)
            if (aura.periods.at(i) != 0 && (!aura.lasts || aura.next.at(i) <= aura.until))
                look(aura.next.at(i));
        if (aura.lasts)
            look(aura.until);
    }
    if (!nearest || (!auras.wakes.empty() && auras.wakes.back() <= *nearest))
        return;
    auras.wakes.push_back(*nearest);
    m.later(*nearest, who, &wake);
}

// Shorter with haste, its time and that between two ticks are each rounded: as many ticks as there would have been, the last one before the end.
std::uint32_t fitted(std::uint32_t period, std::optional<milliseconds> lasts)
{
    if (period == 0 || !lasts || lasts->count() < period)
        return period;
    auto const all = lasts->count();
    auto const ticks = (all + period / 2) / period;
    auto const over = ticks * period - all;
    return over > 0 && over <= ticks ? static_cast<std::uint32_t>(all / ticks) : period;
}

void leave_form(MapCopy& m, entt::entity who, Ending why)
{
    auto& auras = auras_of(m, who);
    std::erase_if(auras.all, [&](Aura const& aura) {
        if (aura.origin != Aura::Origin::form && (auras.form_aura == 0 || aura.id != auras.form_aura))
            return false;
        it_is_gone(m, who, aura, why);
        return true;
    });
    auras.form = 0;
    auras.form_aura = 0;
}

void take_form(MapCopy& m, entt::entity who, std::uint8_t form, std::uint32_t aura)
{
    auto& auras = auras_of(m, who);
    auras.form = form;
    auras.form_aura = aura;
    auto const& with = m.shared().forms().spells;
    auto const its = with.find(form);
    if (its == with.end())
        return;
    for (auto const id : its->second)
        if (auto const* const passive = spell_of(m, id); passive != nullptr)
            add_own(m, who, *passive, Aura::Origin::form);
}

// The ticks due, then those that end.
void wake(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    auto const now = m.now();
    std::erase_if(auras_of(m, who).wakes, [&](Clock::time_point at) { return at <= now; });
    // By their numbers: a tick may change the list.
    std::vector<std::uint32_t> ids;
    for (auto const& aura : auras_of(m, who).all)
        ids.push_back(aura.id);
    bool ended = false;
    for (auto const id : ids)
    {
        auto const find = [&]() -> Aura* {
            auto& all = auras_of(m, who).all;
            auto const at = std::ranges::find(all, id, &Aura::id);
            return at == all.end() ? nullptr : &*at;
        };
        for (std::size_t i = 0; i < 3; ++i)
            for (auto* aura = find(); aura != nullptr && aura->periods.at(i) != 0 && aura->next.at(i) <= now &&
                                      (!aura->lasts || aura->next.at(i) <= aura->until);
                 aura = find())
            {
                aura->next.at(i) += milliseconds{aura->periods.at(i)};
                auto const copy = *aura;
                if (auto const* const spell = (copy.effects >> i & 1U) != 0 ? spell_of(m, copy.spell) : nullptr) // one that is beaten keeps its hours
                    tick(m, who, copy, *spell, i);
            }
        if (auto const* const aura = find(); aura != nullptr && aura->lasts && aura->until <= now)
            ended = remove_aura(m, who, id, Ending::over) || ended;
    }
    if (ended)
        settle(m, who);
    wake_in_time(m, who);
}

// --- With its player ---

void load(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto& auras = r.emplace<Auras>(who);
    auto const& character = r.get<Character>(who);
    auto const& rows = character.rows;
    auto const now = m.now();
    if (magic(m) == nullptr)
    {
        auras.unknown = rows.character_aura;
        auras.unknown_effects = rows.character_aura_effect;
        return;
    }
    std::vector<std::pair<gen::CharacterAuraRow, gamedata::Spell const*>> kept;
    for (auto const& row : rows.character_aura)
        if (auto const* const spell = spell_of(m, static_cast<std::uint32_t>(row.spell_id)))
            kept.emplace_back(row, spell);
        else
            auras.unknown.push_back(row);
    std::ranges::stable_sort(kept, {}, [](auto const& one) { return one.first.aura_index; }); // as they came: of two that are equal it counts
    for (auto const& [row, spell] : kept)
    {
        auto const form = form_of(*spell);
        bool const ends = row.max_duration_ms > 0;
        if (spells::is_passive(*spell) || (ends && row.remaining_ms <= 0) || (spell->aura_interrupt_flags & ends_out_of_the_world) != 0 ||
            (form != 0 && (auras.form != 0 || !knows(m, who, spell->id))))
            continue;
        Aura aura;
        aura.id = ++auras.last_id;
        aura.spell = spell->id;
        aura.caster = row.caster_guid;
        aura.stacks = static_cast<std::uint8_t>(std::clamp<int>(row.stack_count, 1, 255));
        aura.level = level_of(m, who); // its caster's is not kept
        aura.bears = damage_it_bears(m, who, *spell); // what it had borne is not kept
        if (spell->proc_charges != 0) // all of them, when none was written
            aura.charges = static_cast<std::uint16_t>(std::clamp<std::int64_t>(row.charges > 0 ? std::int64_t{row.charges} : std::int64_t{spell->proc_charges}, 1, UINT16_MAX));
        if (ends)
        {
            aura.lasts = milliseconds{std::min(row.max_duration_ms, longest_kept)};
            aura.until = now + std::min(milliseconds{std::min(row.remaining_ms, longest_kept)}, *aura.lasts);
        }
        for (auto const& effect : rows.character_aura_effect)
        {
            if (effect.aura_index != row.aura_index || effect.effect_index < 0 || effect.effect_index >= 3)
                continue;
            auto const i = static_cast<std::size_t>(effect.effect_index);
            if (spell->effect_aura.at(i) == 0)
                continue;
            aura.laid = static_cast<std::uint8_t>(aura.laid | 1U << i);
            aura.amounts.at(i) = effect.base_points;
            aura.periods.at(i) = static_cast<std::uint32_t>(std::max(effect.periodic_time_ms, 0));
            if (aura.periods.at(i) == 0)
                continue;
            // As it would have ticked: from its end back.
            milliseconds const period{aura.periods.at(i)};
            aura.next.at(i) = now + period;
            if (ends)
            {
                auto const after = *aura.lasts % period; // the last one
                auto const left = std::chrono::duration_cast<milliseconds>(aura.until - now) - after;
                if (left > 0ms && left % period != 0ms)
                    aura.next.at(i) = now + left % period;
            }
        }
        if (aura.laid == 0)
            continue;
        aura.harmful = aura_harms(*spell, aura.laid, false); // whose enemy it was is not kept
        // By the rules of today: those it was kept with may have been others.
        aura.slot = free_slot(auras, aura.harmful);
        auto const welcome = welcome_of(m, who, aura);
        if (welcome.refused)
            continue;
        std::erase_if(auras.all, [&](Aura const& other) {
            return other.id == welcome.instead_of || std::ranges::contains(welcome.family, other.id) || std::ranges::contains(welcome.beaten, other.id);
        });
        aura.effects = welcome.acting;
        aura.slot = free_slot(auras, aura.harmful);
        auras.all.push_back(aura);
        if (form != 0)
            take_form(m, who, form, aura.id);
    }
    for (auto const& effect : rows.character_aura_effect)
        if (std::ranges::contains(auras.unknown, effect.aura_index, &gen::CharacterAuraRow::aura_index))
            auras.unknown_effects.push_back(effect);
    if (character.identity.class_id == warrior && auras.form == 0 && knows(m, who, battle_stance))
        put_aura(m, who, {.spell = *spell_of(m, battle_stance), .caster = m.ref(who).guid, .level = level_of(m, who), .effects = aura_effects(*spell_of(m, battle_stance))});
    for (auto const& row : rows.character_spell)
        if (auto const* const spell = row.active && !row.disabled ? spell_of(m, static_cast<std::uint32_t>(row.spell_id)) : nullptr;
            spell != nullptr && spells::is_passive(*spell))
            put_passive(m, who, *spell);
}

void enter(MapCopy& m, entt::entity who)
{
    load(m, who);
    if (magic(m) != nullptr)
        settle(m, who);
}

void land(MapCopy& m, entt::entity who)
{
    if (is_on_the_road(m, who))
        return;
    auto const away = time_on_the_road(m, who);
    for (auto& aura : auras_of(m, who).all)
    {
        aura.until += away;
        for (auto& next : aura.next)
            next += away;
    }
    auras_of(m, who).wakes.clear(); // those of the map it left stayed there
    wake_in_time(m, who);
}

void depart(MapCopy& m, entt::entity who)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : auras_of(m, who).all)
        if (auto const* const spell = spell_of(m, aura.spell);
            aura.origin == Aura::Origin::cast && spell != nullptr && (spell->aura_interrupt_flags & ends_out_of_the_world) != 0)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

void save(MapCopy const& m, entt::entity who, Character& to)
{
    auto const& auras = auras_of(m, who);
    auto const now = is_on_the_road(m, who) ? m.now() - time_on_the_road(m, who) : m.now();
    auto& rows = to.rows;
    rows.character_aura = auras.unknown;
    rows.character_aura_effect = auras.unknown_effects;
    std::int16_t index = 0;
    for (auto const& aura : auras.all)
    {
        auto const left = left_of(aura, now);
        if (aura.origin != Aura::Origin::cast || (left && left->count() <= 0) || rows.character_aura.size() >= gen::character_aura_domain.max_rows)
            continue;
        while (std::ranges::contains(rows.character_aura, index, &gen::CharacterAuraRow::aura_index))
            ++index;
        rows.character_aura.push_back({.aura_index = index, .spell_id = static_cast<std::int32_t>(aura.spell), .caster_guid = aura.caster, .item_id = {},
            .stack_count = aura.stacks, .charges = static_cast<std::int16_t>(std::min<int>(aura.charges, INT16_MAX)), .max_duration_ms = left ? aura.lasts->count() : -1, .remaining_ms = left ? left->count() : -1});
        for (std::int16_t i = 0; i < 3; ++i)
            if ((aura.laid >> i & 1U) != 0)
                rows.character_aura_effect.push_back({.aura_index = index, .effect_index = i, .base_points = aura.amounts.at(static_cast<std::size_t>(i)),
                    .periodic_time_ms = static_cast<std::int32_t>(aura.periods.at(static_cast<std::size_t>(i)))});
    }
}

} // namespace

std::uint8_t form_of(gamedata::Spell const& spell) noexcept
{
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect_aura.at(i) == aura_kind::form && spell.effect_misc_value.at(i) > 0 && spell.effect_misc_value.at(i) <= last_form)
            return static_cast<std::uint8_t>(spell.effect_misc_value.at(i));
    return 0;
}

std::optional<milliseconds> left_of(Aura const& aura, Clock::time_point now) noexcept
{
    if (!aura.lasts)
        return std::nullopt;
    return std::max(std::chrono::ceil<milliseconds>(aura.until - now), milliseconds{0});
}

std::uint32_t put_aura(MapCopy& m, entt::entity on, AuraCast const& cast)
{
    if (cast.effects == 0)
        return 0;
    auto const now = m.now();
    auto& auras = auras_of(m, on);
    Aura aura;
    aura.spell = cast.spell.id;
    aura.caster = cast.caster;
    aura.laid = cast.effects;
    aura.level = cast.level;
    aura.harmful = cast.harmful;
    aura.amounts = cast.amounts;
    aura.lasts = cast.lasts;
    aura.slot = free_slot(auras, cast.harmful);
    auto const welcome = welcome_of(m, on, aura);
    if (welcome.refused)
        return 0;
    aura.effects = welcome.acting;
    aura.bears = damage_it_bears(m, on, cast.spell); // whole again, when it was there

    auto const form = form_of(cast.spell);
    if (form != 0) // the same one too: it is taken anew
        remove_aura(m, on, auras.form_aura, Ending::replaced);
    for (auto const id : welcome.family)
        remove_aura(m, on, id, Ending::replaced);
    auto const same = std::ranges::find(auras.all, welcome.instead_of, &Aura::id);
    bool const again = same != auras.all.end();
    if (again)
    {
        aura.id = same->id;
        aura.slot = same->slot;
        aura.periods = same->periods;
        aura.puts = static_cast<std::uint8_t>(same->puts + 1U);
        aura.next = same->next;
        aura.stacks = static_cast<std::uint8_t>(std::min<unsigned>(same->stacks + 1U, std::clamp<unsigned>(cast.spell.cumulative_aura, 1, 255)));
        if (same->caster != cast.caster) // a pile stays its first one's
        {
            aura.caster = same->caster;
            aura.level = same->level;
        }
        auras.all.erase(same);
    }
    else
    {
        aura.id = ++auras.last_id;
        aura.slot = free_slot(auras, cast.harmful);
    }
    for (auto const id : welcome.beaten)
        remove_aura(m, on, id, Ending::replaced);
    if (aura.slot == Aura::no_slot) // they were all taken
        aura.slot = free_slot(auras, cast.harmful);

    bool const keeps_its_pace = again && cast.spell.cumulative_aura != 0;
    bool const at_once = client::since(link::Expansion::tbc) && (cast.spell.attributes_ex_e & spells::attribute_ex_e::ticks_at_once) != 0;
    if (cast.lasts)
        aura.until = now + *cast.lasts;
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const period = fitted(cast.periods.at(i), cast.lasts);
        auto const whole = now + milliseconds{period};
        if (keeps_its_pace && aura.periods.at(i) != 0)
            aura.next.at(i) = std::min(aura.next.at(i), whole);
        else
            aura.next.at(i) = at_once ? now : whole;
        aura.periods.at(i) = period;
    }
    auras.all.push_back(aura);
    wake_in_time(m, on);
    if (form != 0)
    {
        take_form(m, on, form, aura.id);
        begins_a_form(m, on, form);
    }
    if ((cast.spell.aura_interrupt_flags & spells::aura_interrupt::standing) != 0 && stand_state(m, on) == 0)
        stand(m, on, 1);
    happened(m, AuraPut{.on = m.ref(on), .caster = aura.caster, .aura = aura.id, .spell = aura.spell, .stacks = aura.stacks, .harmful = aura.harmful, .again = again});
    return aura.id;
}

void put_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const its = spell_of(m, spell);
    if (its == nullptr)
        return;
    auto const level = level_of(m, who);
    put_aura(m, who, {.spell = *its, .caster = m.ref(who).guid, .level = level, .effects = aura_effects(*its), .harmful = aura_harms(*its, aura_effects(*its), false),
        .amounts = amounts_of(*its, level, modifiers_of(m, who))});
}

bool remove_aura(MapCopy& m, entt::entity who, std::uint32_t id, Ending why)
{
    auto& auras = auras_of(m, who);
    auto const at = std::ranges::find(auras.all, id, &Aura::id);
    if (at == auras.all.end())
        return false;
    auto const gone = *at;
    if (gone.id == auras.form_aura)
        leave_form(m, who, why);
    else
    {
        auras.all.erase(at);
        it_is_gone(m, who, gone, why);
    }
    if (auto const* const spell = spell_of(m, gone.spell); spell != nullptr && !has_aura(m, who, gone.spell))
        aura_ended(m, gone.caster, *spell);
    return true;
}

void remove_auras_of(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : auras_of(m, who).all)
        if (aura.spell == spell && aura.origin == Aura::Origin::cast)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
}

void remove_its_own(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : auras_of(m, who).all)
        if (aura.spell == spell && aura.origin == Aura::Origin::cast && aura.caster == m.ref(who).guid)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
}

void shorten_aura(MapCopy& m, entt::entity who, std::uint32_t spell, std::uint64_t caster, milliseconds less)
{
    bool some = false;
    for (auto& aura : auras_of(m, who).all)
        if (aura.origin == Aura::Origin::cast && aura.spell == spell && aura.caster == caster && aura.lasts)
        {
            aura.until = std::max(aura.until - less, m.now());
            some = true;
        }
    if (!some)
        return;
    show_auras(m, who);
    wake_in_time(m, who);
}

void settle(MapCopy& m, entt::entity who)
{
    show_form(m, who);
    weigh_again(m, who);
    refresh_controls(m, who); // before what asks for the weapon it was disarmed of, and before its auras are told
    // A talent may change what another gives: again, until nothing moves. In the clients' data twice is enough.
    refresh_modifiers(m, who);
    for (int again = 0; again < 3; ++again)
    {
        bool const other_amounts = level_passives(m, who);
        if (!weigh_again(m, who) && !other_amounts)
            break;
        refresh_modifiers(m, who);
    }
    refresh_stats(m, who);
    refresh_speeds(m, who);
    refresh_move_modes(m, who);
    refresh_drive(m, who);
    tell_modifiers(m, who);
    show_auras(m, who);
    mark_fragile(m, who);
}

bool has_aura(MapCopy const& m, entt::entity who, std::uint32_t spell)
{
    auto const* const auras = m.registry().try_get<Auras>(who);
    return auras != nullptr && std::ranges::contains(auras->all, spell, &Aura::spell);
}

bool acts(MapCopy const& m, entt::entity who, Aura const& aura, gamedata::Spell const& spell)
{
    if (aura.origin == Aura::Origin::cast)
        return true;
    if (spell.caster_aura_state != 0 || attacks_for(m, who, spell) == 0)
        return false; // no such state yet: they come with the fight
    auto const form = auras_of(m, who).form;
    if (form != 0 && (spell.shapeshift_exclude[(form - 1U) / 32] >> ((form - 1U) % 32) & 1U) != 0)
        return false;
    if (spell.shapeshift_mask == std::array<std::uint32_t, 2>{})
        return true;
    if (form == 0)
        return (spell.attributes_ex_b & spells::attribute_ex_b::without_its_form) != 0;
    return (spell.shapeshift_mask[(form - 1U) / 32] >> ((form - 1U) % 32) & 1U) != 0;
}

void auras(Subjects& to)
{
    to.carries<Auras>();
    to.enters(&enter);
    to.lands(&land);
    to.departs(&depart);
    to.saves(&save);
}

} // namespace cm::map::world
