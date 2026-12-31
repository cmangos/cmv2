// SPDX-License-Identifier: MIT
#include "map/world/Ground.h"

#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Effects.h"
#include "map/world/Enemies.h"
#include "map/world/Fighting.h"
#include "map/world/Immunities.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"
#include "map/world/Ticks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace cm::map::world
{

using client::Field;
using std::chrono::milliseconds;

namespace
{

constexpr milliseconds between_looks{400};
constexpr std::uint64_t ground_guid_high = 0xF100;
constexpr std::uint32_t object_and_ground = 0x41; // OBJECT_FIELD_TYPE
constexpr std::uint32_t with_a_spell = 1;         // DYNAMICOBJECT_BYTES: what an area is, not a far sight

struct Inside
{
    EntityRef who;
    std::uint32_t aura = 0; // Aura::id
};
struct Patch // of a Ground
{
    std::uint32_t spell = 0;
    EntityRef caster;
    std::uint8_t effects = 0;
    std::uint8_t level = 1;
    float radius = 0;
    std::array<double, 3> amounts{}; // before what its caster adds
    std::array<milliseconds, 3> periods{}; // 0: it does not tick
    std::array<Clock::time_point, 3> next{};
    Clock::time_point look;
    Clock::time_point until;
    std::uint64_t deadline = 0; // the only one that counts
    std::vector<Inside> inside;
};
struct Grounds // of who laid them, in their order
{
    struct One
    {
        EntityRef area;
        std::uint32_t spell = 0;
        bool channelled = false;
    };
    std::vector<One> all;
};
struct Numbers // of a map
{
    std::uint32_t last = 0;
};

std::uint64_t new_guid(MapCopy& m)
{
    auto& numbers = m.registry().ctx().emplace<Numbers>();
    for (;;)
        if (auto const guid = ground_guid_high << 48U | ++numbers.last; numbers.last != 0 && m.find(guid) == entt::null)
            return guid;
}

Fields fields_of(std::uint64_t guid, Laid const& what, std::uint64_t caster, float radius)
{
    Fields f;
    f.set_guid(Field::OBJECT_FIELD_GUID, guid);
    f.set(Field::OBJECT_FIELD_TYPE, object_and_ground);
    f.set(Field::OBJECT_FIELD_ENTRY, what.spell.id);
    f.set_float(Field::OBJECT_FIELD_SCALE_X, 1);
    f.set_guid(Field::DYNAMICOBJECT_CASTER, caster);
    f.set(Field::DYNAMICOBJECT_BYTES, with_a_spell);
    f.set(Field::DYNAMICOBJECT_SPELLID, what.spell.id);
    f.set_float(Field::DYNAMICOBJECT_RADIUS, radius);
    f.set_float(Field::DYNAMICOBJECT_POS_X, what.at.x); // these three before 3.3.5a
    f.set_float(Field::DYNAMICOBJECT_POS_Y, what.at.y);
    f.set_float(Field::DYNAMICOBJECT_POS_Z, what.at.z);
    f.set(Field::DYNAMICOBJECT_CASTTIME, what.since_ms); // since 2.4.3
    return f;
}

Aura const* its_aura(MapCopy const& m, Inside const& one)
{
    auto const who = m.find(one.who);
    auto const* const auras = who == entt::null ? nullptr : m.registry().try_get<Auras>(who);
    if (auras == nullptr)
        return nullptr;
    auto const at = std::ranges::find(auras->all, one.aura, &Aura::id);
    return at == auras->all.end() ? nullptr : &*at;
}

// The amounts of its effects, as its caster is now.
std::array<std::int32_t, 3> amounts_now(MapCopy const& m, Patch const& area, gamedata::Spell const& spell, entt::entity caster)
{
    std::array<std::int32_t, 3> out{};
    auto const how = caster_of(m, caster, spell);
    for (std::size_t i = 0; i < out.size(); ++i)
        if ((area.effects >> i & 1U) != 0)
            out.at(i) = static_cast<std::int32_t>(std::lround(aura_amount(m, caster, spell, i, how, area.amounts.at(i))));
    return out;
}

// Another one of the same caster and of the same spell has this very aura there.
bool kept_by_another(MapCopy const& m, entt::entity except, Patch const& area, Inside const& one)
{
    auto const caster = m.find(area.caster);
    auto const* const its = caster == entt::null ? nullptr : m.registry().try_get<Grounds>(caster);
    return its != nullptr && std::ranges::any_of(its->all, [&](Grounds::One const& other) {
        auto const there = other.spell == area.spell ? m.find(other.area) : entt::null;
        return there != entt::null && there != except &&
               std::ranges::any_of(m.registry().get<Patch>(there).inside, [&](Inside const& its_own) { return its_own.who == one.who && its_own.aura == one.aura; });
    });
}

void goes_out(MapCopy& m, entt::entity ground, Patch const& area, Inside const& one)
{
    if (its_aura(m, one) == nullptr || kept_by_another(m, ground, area, one))
        return;
    auto const who = m.find(one.who);
    remove_aura(m, who, one.aura, Ending::over);
    settle(m, who);
}

// Its number; 0: something keeps it away.
std::uint32_t comes_in(MapCopy& m, Patch const& area, gamedata::Spell const& spell, entt::entity caster, entt::entity who)
{
    auto const stopped = stopped_by_immunity(m, caster, who, spell, area.effects, true);
    auto const effects = static_cast<std::uint8_t>(area.effects & ~stopped.effects);
    if (stopped.whole || effects == 0)
        return 0;
    // No time and no period: this area says when, not the aura.
    auto const its = put_aura(m, who,
        {.spell = spell, .caster = area.caster.guid, .level = area.level, .effects = effects, .harmful = true, .amounts = amounts_now(m, area, spell, caster)});
    if (its == 0)
        return 0; // a better one is there
    purge(m, who, spell);
    settle(m, who);
    return its;
}

void look_around(MapCopy& m, entt::entity ground)
{
    auto const area = m.registry().get<Patch>(ground); // a copy: what is done here may lay another
    auto const* const spell = spell_of(m, area.spell);
    auto const caster = m.find(area.caster);
    if (spell == nullptr || caster == entt::null)
        return;
    auto const there = enemies_within(m, caster, m.place(ground), area.radius, looks(*spell, false));
    std::vector<Inside> now;
    now.reserve(there.size());
    for (auto const who : there)
    {
        auto const ref = m.ref(who);
        auto const before = std::ranges::find(area.inside, ref, &Inside::who);
        if (before != area.inside.end() && its_aura(m, *before) != nullptr)
            now.push_back(*before);
        else
        {
            if (before == area.inside.end() && (spell->attributes_ex & spells::attribute_ex::no_threat) == 0)
                fight(m, caster, who);
            now.push_back({.who = ref, .aura = comes_in(m, area, *spell, caster, who)});
        }
    }
    m.registry().get<Patch>(ground).inside = now;
    for (auto const& one : area.inside)
        if (!std::ranges::contains(now, one.who, &Inside::who))
            goes_out(m, ground, area, one);
}

void tick_there(MapCopy& m, entt::entity ground, std::size_t effect)
{
    auto const area = m.registry().get<Patch>(ground);
    auto const* const spell = spell_of(m, area.spell);
    auto const caster = m.find(area.caster);
    if (spell == nullptr || caster == entt::null)
        return;
    auto const amounts = amounts_now(m, area, *spell, caster);
    for (auto const& one : area.inside)
        if (auto const* const aura = its_aura(m, one); aura != nullptr && (aura->effects >> effect & 1U) != 0)
        {
            auto copy = *aura;
            copy.amounts = amounts;
            tick(m, m.find(one.who), copy, *spell, effect);
        }
}

void due(MapCopy& m, entt::entity ground, Deadline const& deadline);

void wake_in_time(MapCopy& m, entt::entity ground)
{
    auto& area = m.registry().get<Patch>(ground);
    auto at = std::min(area.look, area.until);
    for (std::size_t i = 0; i < area.next.size(); ++i)
        if (area.periods.at(i) != milliseconds{0} && area.next.at(i) <= area.until)
            at = std::min(at, area.next.at(i));
    area.deadline = m.later(at, ground, &due);
}

void take(MapCopy& m, entt::entity ground)
{
    auto const area = m.registry().get<Patch>(ground);
    if (auto const caster = m.find(area.caster); caster != entt::null)
        if (auto* const its = m.registry().try_get<Grounds>(caster))
            std::erase_if(its->all, [&, ref = m.ref(ground)](Grounds::One const& one) { return one.area == ref; });
    for (auto const& one : area.inside)
        goes_out(m, ground, area, one);
    m.remove(ground);
}

void due(MapCopy& m, entt::entity ground, Deadline const& deadline)
{
    auto const area = [&]() -> Patch& { return m.registry().get<Patch>(ground); };
    if (area().deadline != deadline.number)
        return;
    for (std::size_t i = 0; i < 3; ++i)
        while (area().periods.at(i) != milliseconds{0} && area().next.at(i) <= m.now() && area().next.at(i) <= area().until)
        {
            area().next.at(i) += area().periods.at(i);
            tick_there(m, ground, i);
        }
    if (area().until <= m.now())
        return take(m, ground);
    if (area().look <= m.now())
    {
        look_around(m, ground);
        while (area().look <= m.now())
            area().look += between_looks;
    }
    wake_in_time(m, ground);
}

std::vector<entt::entity> those_of(MapCopy const& m, entt::entity caster, std::uint32_t spell) // 0: any
{
    std::vector<entt::entity> out;
    if (auto const* const its = m.registry().try_get<Grounds>(caster))
        for (auto const& one : its->all)
            if (auto const there = spell == 0 || one.spell == spell ? m.find(one.area) : entt::null; there != entt::null)
                out.push_back(there);
    return out;
}

// Those it laid go with it; so do the auras of those it stands in: they are no aura to be kept, nor to be taken to another map.
void leaves(MapCopy& m, entt::entity who)
{
    for (auto const ground : those_of(m, who, 0))
        take(m, ground);
    bool some = false;
    for (auto const ground : m.registry().view<Patch>())
    {
        auto& inside = m.registry().get<Patch>(ground).inside;
        auto const at = std::ranges::find(inside, m.ref(who), &Inside::who);
        if (at == inside.end())
            continue;
        some = remove_aura(m, who, at->aura) || some;
        inside.erase(at);
    }
    if (some)
        settle(m, who);
}

// Not kept: nothing would take it away when its player comes back.
void saves(MapCopy const& m, entt::entity who, Character& to)
{
    auto& rows = to.rows;
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        if (spell == nullptr || std::ranges::none_of(std::array{0U, 1U, 2U}, [&](std::size_t i) { return (aura.laid >> i & 1U) != 0 && spell->effect.at(i) == spell_effect::ground; }))
            continue;
        auto const row = std::ranges::find_if(rows.character_aura, [&](auto const& one) { return static_cast<std::uint32_t>(one.spell_id) == aura.spell && one.caster_guid == aura.caster; });
        if (row == rows.character_aura.end())
            continue;
        std::erase_if(rows.character_aura_effect, [index = row->aura_index](auto const& effect) { return effect.aura_index == index; });
        rows.character_aura.erase(row);
    }
}

} // namespace

entt::entity lay(MapCopy& m, Laid const& what)
{
    auto const& data = magic(m)->spells;
    auto const lasts = spells::duration(data, what.spell, what.how);
    if (!lasts || *lasts == 0 || what.effects == 0)
        return entt::null;
    Patch area{.spell = what.spell.id, .caster = m.ref(what.caster), .effects = what.effects, .level = level_of(m, what.caster), .look = m.now(), .until = m.now() + milliseconds{*lasts}, .inside = {}};
    for (std::size_t i = 0; i < 3; ++i)
    {
        if ((what.effects >> i & 1U) == 0)
            continue;
        area.radius = std::max(area.radius, spells::radius(data, what.spell, i, what.how));
        area.amounts.at(i) = spells::amount(what.spell, i, what.how).at(roll(m));
        area.periods.at(i) = milliseconds{spells::period(what.spell, i, what.how)};
        area.next.at(i) = m.now() + area.periods.at(i);
    }
    auto const guid = new_guid(m);
    auto const ground = m.add(guid, what.at, fields_of(guid, what, area.caster.guid, area.radius));
    m.told(ground); // whoever sees it is told all of it
    auto& r = m.registry();
    r.emplace<Ground>(ground, Ground{.facing = what.at.orientation});
    r.emplace<Patch>(ground, std::move(area));
    r.get_or_emplace<Grounds>(what.caster).all.push_back({.area = m.ref(ground), .spell = what.spell.id, .channelled = spells::is_channelled(what.spell)});
    wake_in_time(m, ground);
    if (auto const* const held = r.try_get<Cast>(what.caster); held != nullptr && held->channels && held->spell == what.spell.id)
        m.set_guid(what.caster, Field::UNIT_FIELD_CHANNEL_OBJECT, guid, m.by(what.caster));
    return ground;
}

void lift(MapCopy& m, entt::entity caster, std::uint32_t spell)
{
    for (auto const ground : those_of(m, caster, spell))
        take(m, ground);
}

void shorten_ground(MapCopy& m, entt::entity caster, std::uint32_t spell, milliseconds less)
{
    for (auto const ground : those_of(m, caster, spell))
    {
        auto& area = m.registry().get<Patch>(ground);
        area.until = std::max(area.until - less, m.now());
        wake_in_time(m, ground);
    }
}

std::optional<Place> ground_of_channel(MapCopy const& m, entt::entity caster)
{
    auto const* const its = m.registry().try_get<Grounds>(caster);
    if (its == nullptr)
        return std::nullopt;
    for (auto at = its->all.rbegin(); at != its->all.rend(); ++at)
        if (auto const there = at->channelled ? m.find(at->area) : entt::null; there != entt::null)
            return m.place(there);
    return std::nullopt;
}

void ground(Subjects& to)
{
    to.leaves(&leaves);
    to.departs(&leaves);
    to.saves(&saves); // after auras
}

} // namespace cm::map::world
