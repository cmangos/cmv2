// SPDX-License-Identifier: MIT
#include "map/world/Auras.h"

#include "game/client/packets/Auras.h"
#include "game/client/packets/Spells.h"
#include "game/client/packets/Vitals.h"
#include "game/spells/Attributes.h"
#include "game/spells/Formulas.h"
#include "map/world/AuraRules.h"
#include "map/world/Book.h"
#include "map/world/Emotes.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Speeds.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <bitset>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;
using std::chrono::milliseconds;

namespace
{

constexpr std::uint8_t warrior = 1;
constexpr std::uint32_t battle_stance = 2457;
constexpr std::uint32_t ends_out_of_the_world = 0x00080000; // Spell::aura_interrupt_flags: at a change of map, at a logout
constexpr std::uint32_t ends_by_moving = spells::aura_interrupt::moving | spells::aura_interrupt::turning | spells::aura_interrupt::standing;

constexpr std::int64_t longest_kept = std::int64_t{365} * 24 * 3600 * 1000; // ms: no aura lasts longer, whatever its row says

// What its clients were told of its auras, by slot. Its own has its player when it is there.
struct Told
{
    struct One
    {
        std::uint8_t slot = 0;
        std::uint32_t id = 0;
        std::uint32_t spell = 0;
        std::uint8_t stacks = 0;
        std::uint64_t caster = 0;
        Clock::time_point until{};
        friend bool operator==(One const&, One const&) = default;
    };
    std::vector<One> all;
};

// One of its auras ends when it moves, turns or stands up.
struct Fragile
{
    Place from;
};

Auras& auras_of(MapCopy& m, entt::entity who)
{
    return m.registry().get<Auras>(who);
}
Auras const& auras_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Auras>(who);
}

std::uint8_t free_slot(Auras const& auras, bool harmful)
{
    std::bitset<256> taken;
    for (auto const& aura : auras.all)
        taken.set(aura.slot);
    // In 3.3.5a any slot will do: a flag says that it harms.
    bool const apart = harmful && client::before(link::Expansion::wotlk);
    for (unsigned slot = apart ? client::buff_slots() : 0U, end = harmful ? client::aura_slots() : client::buff_slots(); slot < end; ++slot)
        if (!taken.test(slot))
            return static_cast<std::uint8_t>(slot);
    return Aura::no_slot;
}

// Of those its unit shows.
client::ShownAura shown_as(MapCopy const& m, Aura const& aura, gamedata::Spell const& spell, Clock::time_point now)
{
    client::ShownAura out;
    out.slot = aura.slot;
    out.spell = aura.spell;
    out.effects = aura.effects;
    out.level = aura.level;
    out.stacks = spell.cumulative_aura != 0 ? aura.stacks : 0;
    out.cancelable = !aura.harmful && (spell.attributes & spells::attribute::not_cancelable) == 0;
    out.harmful = aura.harmful;
    out.caster = aura.caster;
    if (auto const left = left_of(aura, now))
    {
        out.max_ms = static_cast<std::int32_t>(aura.lasts->count());
        out.left_ms = static_cast<std::int32_t>(left->count());
    }
    (void)m;
    return out;
}

std::vector<client::ShownAura> all_shown(MapCopy const& m, entt::entity who)
{
    std::vector<client::ShownAura> out;
    for (auto const& aura : auras_of(m, who).all)
        if (auto const* const spell = aura.slot != Aura::no_slot ? spell_of(m, aura.spell) : nullptr)
            out.push_back(shown_as(m, aura, *spell, m.now()));
    std::ranges::sort(out, {}, &client::ShownAura::slot);
    return out;
}

void set_byte(MapCopy& m, entt::entity who, Field field, unsigned byte, std::uint8_t value)
{
    auto const shift = 8 * byte;
    m.set(who, field, (m.get(who, field) & ~(0xFFU << shift)) | std::uint32_t{value} << shift, m.by(who));
}

void show_form(MapCopy& m, entt::entity who)
{
    auto const form = auras_of(m, who).form;
    if (client::since(link::Expansion::tbc))
        set_byte(m, who, Field::UNIT_FIELD_BYTES_2, 3, form);
    else
        set_byte(m, who, Field::UNIT_FIELD_BYTES_1, 2, form);
    auto const& identity = m.registry().get<Character>(who).identity;
    constexpr std::uint32_t wisp = 10045;
    auto const looks = has_aura(m, who, wisp_spell) ? wisp : looks_of_form(form, identity.race);
    m.set(who, Field::UNIT_FIELD_DISPLAYID, looks != 0 ? looks : m.get(who, Field::UNIT_FIELD_NATIVEDISPLAYID), m.by(who));
    set_byte(m, who, Field::UNIT_FIELD_BYTES_0, 3, power_of_form(form).value_or(power_of_class(identity.class_id)));
}

// Before 3.3.5a: every slot made again, a word at a time; what did not change is not told.
void show_slots(MapCopy& m, entt::entity who)
{
    constexpr std::size_t most = 56;
    std::array<std::uint32_t, most> ids{};
    std::array<std::uint32_t, most / 4> flags{};
    std::array<std::uint32_t, most / 4> levels{};
    std::array<std::uint32_t, most / 4> applications{};
    std::size_t const bits = client::since(link::Expansion::tbc) ? 8 : 4;
    std::size_t const per_word = 32 / bits;
    std::size_t const slots = std::min<std::size_t>(client::aura_slots(), most);
    for (auto const& aura : all_shown(m, who))
    {
        std::size_t const slot = aura.slot;
        ids.at(slot) = aura.spell;
        flags.at(slot / per_word) |= std::uint32_t{client::aura_flags(aura, aura.caster == m.ref(who).guid)} << (bits * (slot % per_word));
        levels.at(slot / 4) |= std::uint32_t{aura.level} << (8 * (slot % 4));
        applications.at(slot / 4) |= std::uint32_t{client::aura_applications(aura)} << (8 * (slot % 4));
    }
    auto const set = [&](Field field, std::span<const std::uint32_t> words) {
        for (std::size_t i = 0; i < words.size(); ++i)
            m.set(who, field, words[i], m.by(who), static_cast<std::uint16_t>(i));
    };
    set(Field::UNIT_FIELD_AURA, std::span{ids}.first(slots));
    set(Field::UNIT_FIELD_AURAFLAGS, std::span{flags}.first(slots / per_word));
    set(Field::UNIT_FIELD_AURALEVELS, std::span{levels}.first(slots / 4));
    set(Field::UNIT_FIELD_AURAAPPLICATIONS, std::span{applications}.first(slots / 4));
}

std::vector<Told::One> told_now(Auras const& auras)
{
    std::vector<Told::One> out;
    for (auto const& aura : auras.all)
        if (aura.slot != Aura::no_slot)
            out.push_back({aura.slot, aura.id, aura.spell, aura.stacks, aura.caster, aura.until});
    std::ranges::sort(out, {}, &Told::One::slot);
    return out;
}

// To its player and, in 2.4.3, to who put it.
void tell_time(MapCopy const& m, entt::entity who, client::ShownAura const& aura, bool again)
{
    if (client::since(link::Expansion::wotlk))
        return;
    m.send(who, Opcode::SMSG_UPDATE_AURA_DURATION, client::write_update_aura_duration(aura));
    if (client::before(link::Expansion::tbc))
        return;
    auto const guid = m.ref(who).guid;
    auto const caster = m.find(aura.caster);
    if (caster == entt::null || !m.registry().all_of<Client>(caster))
        return;
    if (caster != who && !contains(m.registry().get<Sight>(caster).seen, guid))
        return;
    m.send(caster, again ? Opcode::SMSG_SET_EXTRA_AURA_INFO_NEED_UPDATE : Opcode::SMSG_SET_EXTRA_AURA_INFO, client::write_set_extra_aura_info(guid, aura));
}

void tell_changes(MapCopy& m, entt::entity who)
{
    auto* const told = m.registry().try_get<Told>(who);
    if (told == nullptr)
        return; // its arrival tells them all
    auto now = told_now(auras_of(m, who));
    if (now == told->all)
        return;
    auto const shown = all_shown(m, who);
    std::vector<client::ShownAura> changes;
    for (auto const& one : told->all)
        if (!std::ranges::contains(now, one.slot, &Told::One::slot))
            changes.push_back({.slot = one.slot});
    for (auto const& one : now)
    {
        auto const before = std::ranges::find(told->all, one.slot, &Told::One::slot);
        if (before != told->all.end() && *before == one)
            continue;
        auto const& aura = *std::ranges::find(shown, one.slot, &client::ShownAura::slot);
        changes.push_back(aura);
        tell_time(m, who, aura, before != told->all.end() && before->id == one.id && before->stacks == one.stacks);
    }
    if (client::since(link::Expansion::wotlk) && !changes.empty())
        m.send(watchers(m, who, true), Opcode::SMSG_AURA_UPDATE, client::write_aura_update(m.ref(who).guid, changes));
    told->all = std::move(now);
}

// --- To come and to go ---

void wake(MapCopy& m, entt::entity who, Deadline const& deadline);

void set_clocks(MapCopy& m, entt::entity who, Aura const& aura)
{
    for (std::size_t i = 0; i < 3; ++i)
        if (aura.periods.at(i) != 0)
            m.later(aura.next.at(i), who, &wake);
    if (aura.lasts)
        m.later(aura.until, who, &wake);
}

void leave_form(MapCopy& m, entt::entity who)
{
    auto& auras = auras_of(m, who);
    std::erase_if(auras.all, [&](Aura const& aura) { return aura.origin == Aura::Origin::form || (auras.form_aura != 0 && aura.id == auras.form_aura); });
    auras.form = 0;
    auras.form_aura = 0;
}

std::array<std::int32_t, 3> amounts_of(gamedata::Spell const& spell, std::uint8_t level)
{
    std::array<std::int32_t, 3> out{};
    spells::Caster caster;
    caster.level = spells::spell_level(spell, level);
    for (std::size_t i = 0; i < 3; ++i)
        out.at(i) = spells::amount(spell, i, caster).at(0);
    return out;
}

std::uint8_t aura_effects(gamedata::Spell const& spell)
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect_aura.at(i) != 0 && puts_an_aura(spell.effect.at(i)))
            out = static_cast<std::uint8_t>(out | 1U << i);
    return out;
}

void add_own(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Aura::Origin origin, WornSpell const& worn = {})
{
    auto effects = aura_effects(spell);
    for (std::size_t i = 0; i < 3; ++i)
        if (!acts_on_who_has_it(spell.effect.at(i)))
            effects = static_cast<std::uint8_t>(effects & ~(1U << i));
    if (effects == 0)
        return;
    auto const level = level_of(m, who);
    auto& auras = auras_of(m, who);
    Aura aura;
    aura.id = ++auras.last_id;
    aura.spell = spell.id;
    aura.caster = m.ref(who).guid;
    aura.origin = origin;
    aura.effects = effects;
    aura.level = level;
    aura.amounts = amounts_of(spell, level);
    aura.source = worn.source;
    if (passive_is_shown(m.shared().version, spell))
        aura.slot = free_slot(auras, false);
    if (worn.amount != 0)
    {
        aura.fixed = true;
        aura.amounts.fill(worn.amount);
    }
    auras.all.push_back(aura);
}

void take_form(MapCopy& m, entt::entity who, std::uint8_t form, std::uint32_t aura)
{
    auto& auras = auras_of(m, who);
    auras.form = form;
    auras.form_aura = aura;
    for (auto const id : passives_of_form(form))
        if (auto const* const passive = id != 0 ? spell_of(m, id) : nullptr)
            add_own(m, who, *passive, Aura::Origin::form);
}

// A tick: what comes back every few seconds.
void tick(MapCopy& m, entt::entity who, Aura const& aura, gamedata::Spell const& spell, std::size_t effect)
{
    if (m.get(who, Field::UNIT_FIELD_HEALTH) == 0)
        return;
    auto const kind = spell.effect_aura.at(effect);
    auto const amount = std::int64_t{aura.amounts.at(effect)} * aura.stacks;
    client::Gain gain{.target = m.ref(who).guid, .caster = aura.caster, .spell = aura.spell};
    auto const part = [&](std::uint32_t most) { return static_cast<std::int64_t>(most) * amount / 100; };
    if (kind == aura_kind::heals || kind == aura_kind::heals_a_part)
    {
        auto const heal = std::max<std::int64_t>(kind == aura_kind::heals ? amount : part(m.get(who, Field::UNIT_FIELD_MAXHEALTH)), 0);
        gain.amount = static_cast<std::uint32_t>(heal);
        gain.too_much = static_cast<std::uint32_t>(heal - change_health(m, who, heal));
        return m.send(watchers(m, who, true), Opcode::SMSG_PERIODICAURALOG, client::write_periodic_heal_log(gain, kind));
    }
    if (kind != aura_kind::gives_power && kind != aura_kind::gives_a_part_of_mana)
        return;
    auto const power = static_cast<std::uint8_t>(kind == aura_kind::gives_power ? std::clamp(spell.effect_misc_value.at(effect), 0, 6) : 0);
    if (power_most(m, who, power) == 0)
        return;
    auto const given = std::max<std::int64_t>(kind == aura_kind::gives_power ? amount : part(power_most(m, who, power)), 0);
    change_power(m, who, power, given);
    gain.amount = static_cast<std::uint32_t>(given);
    m.send(watchers(m, who, true), Opcode::SMSG_PERIODICAURALOG, client::write_periodic_energize_log(gain, kind, power));
}

// The ticks due, then those that end.
void wake(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    auto const now = m.now();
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
                m.later(aura->next.at(i), who, &wake);
                auto const copy = *aura;
                if (auto const* const spell = spell_of(m, copy.spell))
                    tick(m, who, copy, *spell, i);
            }
        if (auto const* const aura = find(); aura != nullptr && aura->lasts && aura->until <= now)
            ended = remove_aura(m, who, id) || ended;
    }
    if (ended)
        settle(m, who);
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
    for (auto const& row : rows.character_aura)
    {
        auto const* const spell = spell_of(m, static_cast<std::uint32_t>(row.spell_id));
        if (spell == nullptr)
        {
            auras.unknown.push_back(row);
            continue;
        }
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
        aura.harmful = !is_helpful(*spell);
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
            aura.effects = static_cast<std::uint8_t>(aura.effects | 1U << i);
            aura.amounts.at(i) = effect.base_points;
            aura.periods.at(i) = static_cast<std::uint32_t>(std::max(effect.periodic_time_ms, 0));
            if (aura.periods.at(i) == 0)
                continue;
            // As it would have ticked: the last one falls on its end.
            milliseconds const period{aura.periods.at(i)};
            aura.next.at(i) = now + (ends ? std::chrono::duration_cast<milliseconds>(aura.until - now) % period : period);
            if (aura.next.at(i) == now)
                aura.next.at(i) += period;
        }
        if (aura.effects == 0)
            continue;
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
        set_clocks(m, who, aura);
    }
}

void arrive(MapCopy& m, entt::entity who)
{
    auto const& auras = auras_of(m, who);
    m.registry().emplace<Told>(who, told_now(auras));
    auto const shown = all_shown(m, who);
    if (shown.empty())
        return;
    if (client::since(link::Expansion::wotlk))
        return m.send(who, Opcode::SMSG_AURA_UPDATE_ALL, client::write_aura_update_all(m.ref(who).guid, shown));
    for (auto const& aura : shown)
        tell_time(m, who, aura, false);
}

// One that comes to see it, and has just been told of it.
void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const* const auras = m.registry().try_get<Auras>(what);
    if (auras == nullptr || client::before(link::Expansion::tbc))
        return;
    auto shown = all_shown(m, what);
    auto const guid = m.ref(what).guid;
    if (client::before(link::Expansion::wotlk)) // those it cast alone
        std::erase_if(shown, [&](auto const& one) { return one.caster != m.ref(viewer).guid; });
    if (shown.empty())
        return;
    if (client::since(link::Expansion::wotlk))
        m.send(viewer, Opcode::SMSG_AURA_UPDATE_ALL, client::write_aura_update_all(guid, shown));
    else
        m.send(viewer, Opcode::SMSG_INIT_EXTRA_AURA_INFO, client::write_init_extra_aura_info(guid, shown));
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
            .stack_count = aura.stacks, .charges = 0, .max_duration_ms = left ? aura.lasts->count() : -1, .remaining_ms = left ? left->count() : -1});
        for (std::int16_t i = 0; i < 3; ++i)
            if ((aura.effects >> i & 1U) != 0)
                rows.character_aura_effect.push_back({.aura_index = index, .effect_index = i, .base_points = aura.amounts.at(static_cast<std::size_t>(i)),
                    .periodic_time_ms = static_cast<std::int32_t>(aura.periods.at(static_cast<std::size_t>(i)))});
    }
}

// --- What ends them ---

void on_cancel(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const id = client::read_cancel_spell(packet.body);
    auto const* const spell = id ? spell_of(m, *id) : nullptr;
    if (spell == nullptr || (spell->attributes & spells::attribute::not_cancelable) != 0 || !is_helpful(*spell))
        return;
    if (form_of(*spell) != 0 && m.registry().get<Character>(who).identity.class_id == warrior)
        return; // never without a stance
    remove_auras_of(m, who, *id);
    settle(m, who);
}

void look_at_the_fragile(MapCopy& m)
{
    std::vector<entt::entity> all; // to take one away may change who is among them
    for (auto const who : m.registry().view<Fragile>())
        all.push_back(who);
    for (auto const who : all)
    {
        auto const& from = m.registry().get<Fragile>(who).from;
        auto const& here = m.place(who);
        std::uint32_t did = 0;
        if (from.x != here.x || from.y != here.y || from.z != here.z)
            did |= spells::aura_interrupt::moving;
        if (from.orientation != here.orientation)
            did |= spells::aura_interrupt::turning;
        if (stand_state(m, who) == 0)
            did |= spells::aura_interrupt::standing;
        std::vector<std::uint32_t> out;
        for (auto const& aura : auras_of(m, who).all)
            if (auto const* const spell = spell_of(m, aura.spell);
                aura.origin == Aura::Origin::cast && spell != nullptr && (spell->aura_interrupt_flags & did) != 0)
                out.push_back(aura.id);
        for (auto const id : out)
            remove_aura(m, who, id);
        if (!out.empty())
            settle(m, who);
    }
}

void mark_fragile(MapCopy& m, entt::entity who)
{
    bool const fragile = std::ranges::any_of(auras_of(m, who).all, [&](Aura const& aura) {
        auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        return spell != nullptr && (spell->aura_interrupt_flags & ends_by_moving) != 0;
    });
    if (!fragile)
        m.registry().remove<Fragile>(who);
    else if (!m.registry().all_of<Fragile>(who))
        m.registry().emplace<Fragile>(who, m.place(who));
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

void put_aura(MapCopy& m, entt::entity on, AuraCast const& cast)
{
    if (cast.effects == 0)
        return;
    auto const now = m.now();
    auto const form = form_of(cast.spell);
    if (form != 0)
        leave_form(m, on);
    auto& auras = auras_of(m, on);
    Aura aura;
    aura.slot = Aura::no_slot;
    std::vector<std::uint32_t> gone;
    for (auto const& other : auras.all)
    {
        auto const* const spell = other.origin == Aura::Origin::cast ? spell_of(m, other.spell) : nullptr;
        if (spell == nullptr || !takes_the_place(cast.spell, *spell, cast.caster == other.caster))
            continue;
        if (other.spell == cast.spell.id && other.caster == cast.caster) // the same, once more
        {
            aura.id = other.id;
            aura.slot = other.slot;
            aura.stacks = static_cast<std::uint8_t>(std::min<unsigned>(other.stacks + 1U, std::clamp<unsigned>(cast.spell.cumulative_aura, 1, 255)));
        }
        gone.push_back(other.id);
    }
    std::erase_if(auras.all, [&](Aura const& other) { return std::ranges::contains(gone, other.id); });
    if (aura.id == 0)
    {
        aura.id = ++auras.last_id;
        aura.slot = free_slot(auras, cast.harmful);
    }
    aura.spell = cast.spell.id;
    aura.caster = cast.caster;
    aura.effects = cast.effects;
    aura.level = cast.level;
    aura.harmful = cast.harmful;
    aura.amounts = cast.amounts;
    aura.periods = cast.periods;
    aura.lasts = cast.lasts;
    if (cast.lasts)
        aura.until = now + *cast.lasts;
    for (std::size_t i = 0; i < 3; ++i)
        aura.next.at(i) = now + milliseconds{aura.periods.at(i)};
    auras.all.push_back(aura);
    set_clocks(m, on, aura);
    if (form != 0)
        take_form(m, on, form, aura.id);
    if ((cast.spell.aura_interrupt_flags & spells::aura_interrupt::standing) != 0 && stand_state(m, on) == 0)
        stand(m, on, 1);
}

void put_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const its = spell_of(m, spell);
    if (its == nullptr)
        return;
    auto const level = level_of(m, who);
    put_aura(m, who, {.spell = *its, .caster = m.ref(who).guid, .level = level, .effects = aura_effects(*its), .harmful = !is_helpful(*its),
        .amounts = amounts_of(*its, level)});
}

void put_passive(MapCopy& m, entt::entity who, gamedata::Spell const& spell)
{
    if (!std::ranges::any_of(auras_of(m, who).all, [&](Aura const& aura) { return aura.origin == Aura::Origin::passive && aura.spell == spell.id; }))
        add_own(m, who, spell, Aura::Origin::passive);
}

void forget_passive(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto* const auras = m.registry().try_get<Auras>(who))
        std::erase_if(auras->all, [&](Aura const& aura) { return aura.origin == Aura::Origin::passive && aura.spell == spell; });
}

void wear_spells(MapCopy& m, entt::entity who, std::vector<WornSpell> spells)
{
    std::erase_if(auras_of(m, who).all, [&](Aura const& aura) {
        if (aura.origin != Aura::Origin::worn)
            return false;
        auto const there = std::ranges::find_if(spells, [&](WornSpell const& one) {
            return one.source == aura.source && one.spell == aura.spell && (one.amount != 0) == aura.fixed &&
                   (one.amount == 0 || std::ranges::contains(aura.amounts, one.amount));
        });
        if (there == spells.end())
            return true;
        spells.erase(there);
        return false;
    });
    for (auto const& one : spells)
        if (auto const* const spell = spell_of(m, one.spell))
            add_own(m, who, *spell, Aura::Origin::worn, one);
}

bool remove_aura(MapCopy& m, entt::entity who, std::uint32_t id)
{
    auto& auras = auras_of(m, who);
    auto const at = std::ranges::find(auras.all, id, &Aura::id);
    if (at == auras.all.end())
        return false;
    auto const gone = *at;
    if (gone.id == auras.form_aura)
        leave_form(m, who);
    else
        auras.all.erase(at);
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

void settle(MapCopy& m, entt::entity who)
{
    show_form(m, who);
    if (client::before(link::Expansion::wotlk))
        show_slots(m, who);
    refresh_stats(m, who);
    refresh_speeds(m, who);
    refresh_modifiers(m, who);
    tell_changes(m, who);
    mark_fragile(m, who);
}

void level_passives(MapCopy& m, entt::entity who)
{
    auto const level = level_of(m, who);
    for (auto& aura : auras_of(m, who).all)
        if (auto const* const spell = aura.origin != Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr)
        {
            aura.level = level;
            if (!aura.fixed)
                aura.amounts = amounts_of(*spell, level);
        }
}

bool has_aura(MapCopy const& m, entt::entity who, std::uint32_t spell)
{
    auto const* const auras = m.registry().try_get<Auras>(who);
    return auras != nullptr && std::ranges::contains(auras->all, spell, &Aura::spell);
}

bool has_a_better(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint64_t caster)
{
    auto const* const auras = m.registry().try_get<Auras>(who);
    return auras != nullptr && std::ranges::any_of(auras->all, [&](Aura const& aura) {
        auto const* const other = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        return other != nullptr && other->id != spell.id && same_line(spell, *other) && takes_the_place(spell, *other, aura.caster == caster) &&
               other->spell_level > spell.spell_level;
    });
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
    to.packet(Opcode::CMSG_CANCEL_AURA, &on_cancel);
    to.carries<Auras>();
    to.enters(&enter);
    to.lands(&land);
    to.arrived(&arrive);
    to.departs(&depart);
    to.saves(&save);
    to.seen(&seen);
    to.step(Step::act, &look_at_the_fragile);
}

} // namespace cm::map::world
