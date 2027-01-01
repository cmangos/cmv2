// SPDX-License-Identifier: MIT
#include "map/world/AuraDisplay.h"

#include "game/client/packets/Auras.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Charges.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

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
        std::uint8_t effects = 0; // that act
        std::uint8_t count = 0;   // shown on it
        std::uint8_t puts = 0;    // 2.4.3, of what makes no pile: put again, it is another one
        friend bool operator==(One const&, One const&) = default;
    };
    std::vector<One> all;
};

Auras const& auras_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Auras>(who);
}

// Of those its unit shows.
client::ShownAura shown_as(MapCopy const& m, Aura const& aura, gamedata::Spell const& spell, Clock::time_point now)
{
    client::ShownAura out;
    out.slot = aura.slot;
    out.spell = aura.spell;
    out.effects = aura.effects;
    out.level = aura.level;
    out.stacks = shown_count(m, aura, spell);
    out.cancelable = !aura.harmful && (spell.attributes & spells::attribute::not_cancelable) == 0;
    out.harmful = aura.harmful;
    out.caster = aura.caster;
    if (auto const left = left_of(aura, now))
    {
        out.max_ms = static_cast<std::int32_t>(aura.lasts->count());
        out.left_ms = static_cast<std::int32_t>(left->count());
    }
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

std::vector<Told::One> told_now(MapCopy const& m, Auras const& auras)
{
    bool const tells_ends = client::since(link::Expansion::tbc) && client::before(link::Expansion::wotlk);
    std::vector<Told::One> out;
    for (auto const& aura : auras.all)
        if (auto const* const spell = aura.slot != Aura::no_slot ? spell_of(m, aura.spell) : nullptr)
            out.push_back({aura.slot, aura.id, aura.spell, aura.stacks, aura.caster, aura.until, aura.effects, shown_count(m, aura, *spell),
                tells_ends && spell->cumulative_aura <= 1 ? aura.puts : std::uint8_t{0}});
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

// 2.4.3: to who put it, before anything else of it, that its time is over. Likewise when it is put again and is no pile: its client would say else that it
// was renewed, the next time that it comes.
void tell_over(MapCopy const& m, entt::entity who, Told::One const& one)
{
    if (client::before(link::Expansion::tbc) || client::since(link::Expansion::wotlk))
        return;
    auto const caster = m.find(one.caster);
    if (caster == entt::null || !m.registry().all_of<Client>(caster))
        return;
    auto const guid = m.ref(who).guid;
    if (caster == who || contains(m.registry().get<Sight>(caster).seen, guid))
        m.send(caster, Opcode::SMSG_CLEAR_EXTRA_AURA_INFO, client::write_clear_extra_aura_info(guid, one.spell));
}

void tell_changes(MapCopy& m, entt::entity who)
{
    auto* const told = m.registry().try_get<Told>(who);
    if (told == nullptr)
        return; // its arrival tells them all
    auto now = told_now(m, auras_of(m, who));
    if (now == told->all)
        return;
    auto const shown = all_shown(m, who);
    std::vector<client::ShownAura> changes;
    for (auto const& one : told->all)
        if (auto const there = std::ranges::find(now, one.slot, &Told::One::slot); there == now.end() || there->id != one.id || there->puts != one.puts)
            tell_over(m, who, one);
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
        if (before != told->all.end())
        {
            auto as_before = one;
            as_before.effects = before->effects;
            as_before.count = before->count;
            if (as_before == *before)
                continue; // put out, or acting again, or a charge less: its time is what it was
        }
        tell_time(m, who, aura, before != told->all.end() && before->id == one.id && before->stacks == one.stacks && before->puts == one.puts);
    }
    std::ranges::sort(changes, {}, &client::ShownAura::slot);
    if (client::since(link::Expansion::wotlk) && !changes.empty())
        m.send(watchers(m, who, true), Opcode::SMSG_AURA_UPDATE, client::write_aura_update(m.ref(who).guid, changes));
    told->all = std::move(now);
}

void arrive(MapCopy& m, entt::entity who)
{
    auto const& auras = auras_of(m, who);
    m.registry().emplace<Told>(who, told_now(m, auras));
    auto const shown = all_shown(m, who);
    // Told when there is none too, as the official servers do. 3.3.5a's client clears there its table of the kinds of auras a unit has; until
    // then it holds what was in its memory, and one bit of it (the aura 273) takes the clothes off all the others it sees.
    if (client::since(link::Expansion::wotlk))
        return m.send(who, Opcode::SMSG_AURA_UPDATE_ALL, client::write_aura_update_all(m.ref(who).guid, shown));
    for (auto const& aura : shown)
        tell_time(m, who, aura, false);
}

// 0: none of its own.
std::uint32_t looks_of_form(MapCopy const& m, entt::entity who)
{
    auto const form = auras_of(m, who).form;
    if (form == 0)
        return 0;
    auto const& identity = m.registry().get<Character>(who).identity;
    auto const face = m.get(who, Field::PLAYER_BYTES); // its skin, its face, its hair, the colour of that
    auto const* const spells = magic(m);
    auto const* const row = spells == nullptr ? nullptr : spells->spells.forms.find(form);
    return m.shared().forms().display(form,
        {.race = identity.race, .gender = identity.gender, .hair_colour = static_cast<std::uint8_t>(face >> 24U), .skin = static_cast<std::uint8_t>(face),
            .of_the_horde = m.registry().get<Player>(who).side == link::Faction::horde},
        row);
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
    if (client::since(link::Expansion::wotlk)) // none, too: see above
        m.send(viewer, Opcode::SMSG_AURA_UPDATE_ALL, client::write_aura_update_all(guid, shown));
    else if (!shown.empty())
        m.send(viewer, Opcode::SMSG_INIT_EXTRA_AURA_INFO, client::write_init_extra_aura_info(guid, shown));
}

} // namespace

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

void show_form(MapCopy& m, entt::entity who)
{
    auto const form = auras_of(m, who).form;
    if (client::since(link::Expansion::tbc))
        set_byte(m, who, Field::UNIT_FIELD_BYTES_2, 3, form);
    else
        set_byte(m, who, Field::UNIT_FIELD_BYTES_1, 2, form);
    show_looks(m, who);
    count_powers(m, who); // those of the form it had
    set_byte(m, who, Field::UNIT_FIELD_BYTES_0, 3, power_of_form(form).value_or(power_of_class(m.registry().get<Character>(who).identity.class_id)));
}

void show_looks(MapCopy& m, entt::entity who)
{
    constexpr std::uint32_t wisp = 10045;
    auto looks = has_aura(m, who, wisp_spell) ? wisp : looks_of_form(m, who);
    each_effect(m, who, aura_kind::transforms, [&](std::int64_t, std::uint32_t entry, auto const&...) { // the last one
        if (auto const its = looks_of_creature(entry); its != 0)
            looks = its;
    });
    auto const now = looks != 0 ? looks : m.get(who, Field::UNIT_FIELD_NATIVEDISPLAYID);
    bool const others = now != m.get(who, Field::UNIT_FIELD_DISPLAYID);
    m.set(who, Field::UNIT_FIELD_DISPLAYID, now, m.by(who));
    show_body(m, who, others);
}

ToldBody body_of(Shared const& shared, std::uint32_t display, float times)
{
    auto const shape = shared.tables->shapes(shared.version).of(display);
    auto const& bodies = shared.tables_of_rules().bodies;
    auto const at = bodies.find(shape.model);
    auto const body = at == bodies.end() ? gamedata::Body{} : at->second;
    // 1.12.1's client is told the whole size; the others find that of the model by themselves. In 3.x all the players strike as far.
    return {.size = shared.version == link::Expansion::classic ? shape.size * times : times, .radius = static_cast<float>(body.radius) * shape.size * times,
        .reach = shared.version == link::Expansion::wotlk ? static_cast<float>(gamedata::Body{}.reach) : static_cast<float>(body.reach) * shape.size * times};
}

void show_body(MapCopy& m, entt::entity who, bool other_looks)
{
    // Those of a kind add up.
    std::array<std::int64_t, 2> more{};
    if (m.registry().all_of<Auras>(who))
        for (std::size_t i = 0; i < more.size(); ++i)
            each_effect(m, who, i == 0 ? aura_kind::makes_bigger : aura_kind::makes_bigger_too, [&](std::int64_t amount, auto const&...) { more.at(i) += amount; });
    constexpr float least = 0.1F;
    auto const times = std::max(static_cast<float>(100 + more[0]) / 100 * static_cast<float>(100 + more[1]) / 100, least);
    auto const real = [&](Field field, float value) { m.set(who, field, std::bit_cast<std::uint32_t>(value), m.by(who)); };
    auto const body = body_of(m.shared(), m.get(who, Field::UNIT_FIELD_DISPLAYID), times);
    real(Field::OBJECT_FIELD_SCALE_X, body.size);
    if (client::before(link::Expansion::wotlk) && !other_looks)
        return; // a spell that makes it bigger does not change how far it strikes, until it looks like something else: so did the official servers
    real(Field::UNIT_FIELD_BOUNDINGRADIUS, body.radius);
    real(Field::UNIT_FIELD_COMBATREACH, body.reach);
}

void show_auras(MapCopy& m, entt::entity who)
{
    if (client::before(link::Expansion::wotlk))
        show_slots(m, who);
    tell_changes(m, who);
}

void aura_display(Subjects& to)
{
    to.arrived(&arrive);
    to.seen(&seen);
}

} // namespace cm::map::world
