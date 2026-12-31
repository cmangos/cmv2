// SPDX-License-Identifier: MIT
#include "map/world/Procs.h"

#include "game/rewards/Kills.h"
#include "game/spells/Attributes.h"
#include "game/spells/Procs.h"
#include "game/spells/Targets.h"
#include "map/world/AuraDisplay.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Items.h"
#include "map/world/Resisting.h"
#include "map/world/Shared.h"
#include "map/world/Situation.h"
#include "map/world/SpellDamage.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"
#include "map/world/WeaponBlows.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Field;
using spells::ProcAct;
using spells::ProcEvent;
using spells::ProcSide;
using spells::ProcTo;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr auto beat = 5s;
constexpr std::uint16_t shown = 0x100; // the places of those the client is told of; below, the passives, that were there first

struct Listening // goes with it from map to map
{
    struct Aura
    {
        std::uint32_t id = 0;
        std::uint16_t place = 0;
        std::uint8_t effects = 0; // as it was given to `its`, with the next two
        std::uint16_t charges = 0;
        std::array<std::int32_t, 3> amounts{};
        bool spent = false; // its last charge, but it is still there
    };
    spells::Procs its;
    std::vector<Aura> all; // each that has something to listen for, acting or not
    std::shared_ptr<Tables const> tables; // those `its` points into
    bool stale = true;
    std::uint64_t looks = 0; // deadlines
    std::uint64_t beats = 0;
};

// Something that was set off, by values: it may be done later.
struct Going
{
    EntityRef self;
    EntityRef other;
    Life life = Life::alive; // of who has the aura, then
    std::uint32_t aura = 0;
    std::uint32_t spell = 0; // of the aura
    std::uint64_t caster = 0;
    std::uint8_t effect = 0;
    ProcAct act = ProcAct::nothing;
    ProcTo to = ProcTo::self;
    bool spends = false;
    std::uint32_t cast = 0;
    bool starts = false; // its start is told
    std::optional<std::int32_t> amount{};
};
struct Awaiting // of who has the aura
{
    std::vector<std::pair<std::uint64_t, Going>> all; // by deadline
};

Aura* find_aura(MapCopy& m, entt::entity who, std::uint32_t id)
{
    auto* const auras = m.registry().try_get<Auras>(who);
    if (auras == nullptr)
        return nullptr;
    auto const at = std::ranges::find(auras->all, id, &Aura::id);
    return at == auras->all.end() ? nullptr : &*at;
}

// --- Who listens ---

std::uint16_t own_place(std::vector<Listening::Aura> const& all)
{
    std::uint16_t place = 0;
    while (std::ranges::contains(all, place, &Listening::Aura::place))
        ++place;
    return place;
}

void on_beat(MapCopy& m, entt::entity who, Deadline const& deadline);

void look_at_its_auras(MapCopy& m, entt::entity who, Listening& now)
{
    auto const& tables = m.shared().tables;
    if (now.tables != tables)
    {
        now.its.clear();
        now.all.clear();
        now.tables = tables;
        now.stale = true;
    }
    if (!std::exchange(now.stale, false))
        return;
    auto const* const table = tables->procs(m.shared().version);
    if (table == nullptr)
        return;
    auto const& auras = m.registry().get<Auras>(who).all;
    std::erase_if(now.all, [&](Listening::Aura const& one) {
        if (std::ranges::contains(auras, one.id, &Aura::id))
            return false;
        now.its.take(one.place);
        return true;
    });
    for (auto const& aura : auras)
    {
        auto const lines = table->of(aura.spell);
        if (lines.empty())
            continue;
        auto at = std::ranges::find(now.all, aura.id, &Listening::Aura::id);
        bool const known = at != now.all.end();
        if (!known)
        {
            now.all.push_back({.id = aura.id, .place = aura.slot == Aura::no_slot || aura.origin != Aura::Origin::cast ? own_place(now.all) : static_cast<std::uint16_t>(shown + aura.slot)});
            at = std::prev(now.all.end());
        }
        at->spent = at->spent && aura.charges == 0;
        auto const effects = at->spent || !acts(m, who, aura, *lines.front().aura) ? std::uint8_t{0} : aura.effects;
        auto amounts = aura.amounts;
        for (auto& amount : amounts)
            amount *= aura.stacks;
        if (known && at->effects == effects && at->charges == aura.charges && at->amounts == amounts)
            continue;
        at->effects = effects;
        at->charges = aura.charges;
        at->amounts = amounts;
        now.its.put({.place = at->place, .lines = lines, .effects = effects, .charges = aura.charges, .caster = aura.caster, .amounts = amounts});
    }
    if ((now.its.events() & spells::proc_event::heartbeat) == 0)
        now.beats = 0;
    else if (now.beats == 0)
        now.beats = m.later(m.now() + beat, who, &on_beat);
}

// --- What is done ---

entt::entity whom_it_is_for(MapCopy const& m, entt::entity self, Going const& it)
{
    switch (it.to)
    {
    case ProcTo::side:
    case ProcTo::self: return self;
    case ProcTo::other: return m.find(it.other);
    case ProcTo::caster: return m.find(it.caster);
    case ProcTo::pet: return entt::null; // nobody has one
    }
    return entt::null;
}

void cast_it(MapCopy& m, entt::entity self, Going const& it)
{
    auto const* const spell = spell_of(m, it.cast);
    auto const on = whom_it_is_for(m, self, it);
    if (spell == nullptr || on == entt::null || !m.registry().all_of<Player>(on) || (on != self && life_of(m, on) != Life::alive))
        return;
    if (spells::target_needed(*spell).where != spells::Where::target)
    {
        cast_by_a_proc(m, on, {.spell = it.cast, .on = entt::null, .amount = it.amount, .starts = it.starts}); // for its own caster, whoever that is
        return;
    }
    // Neither one that harms on a friend, nor one that helps on an enemy.
    if (is_helpful(*spell) == may_strike(m, self, on))
        return;
    cast_by_a_proc(m, self, {.spell = it.cast, .on = on, .amount = it.amount, .starts = it.starts});
}

// The damage is of the aura itself: no spell is cast.
void strike_it(MapCopy& m, entt::entity self, Going const& it)
{
    auto const* const spell = spell_of(m, it.spell);
    auto const on = whom_it_is_for(m, self, it);
    if (spell == nullptr || on == entt::null || on == self || !may_strike(m, self, on))
        return;
    auto const how = caster_of(m, self, *spell);
    if (auto const why = missed_by(m, self, on, *spell, how, {.hostile = true, .immune = false}))
    {
        strike(m, {.by = self, .on = on, .hit = {.kind = Hit::Kind::magic, .spell = spell->id, .schools = spells::schools_of(*spell), .missed = why, .by_a_proc = true}});
        return;
    }
    harm(m, {.spell = *spell, .by = self, .on = on, .level = level_of(m, self), .amount = damage_of(m, self, *spell, it.effect, how, it.amount.value_or(0)), .by_a_proc = true});
}

void renew_it(MapCopy& m, entt::entity self, Going const& it)
{
    auto const* const table = m.shared().tables->procs(m.shared().version);
    auto const on = whom_it_is_for(m, self, it);
    if (table == nullptr || on == entt::null)
        return;
    auto const lines = table->of(it.spell);
    auto const line = std::ranges::find(lines, it.effect, &spells::ProcLine::effect);
    if (line == lines.end())
        return;
    auto const which = table->renewed_by(*line);
    auto const mine = m.ref(self).guid;
    std::vector<std::pair<std::uint32_t, Clock::duration>> out;
    for (auto const& aura : m.registry().get<Auras>(on).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast && aura.caster == mine && aura.lasts ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && spells::is_set_off_by(which.family, which.mask, *spell))
            out.emplace_back(aura.spell, aura.until - (m.now() + *aura.lasts));
    for (auto const& [spell, less] : out)
        shorten_aura(m, on, spell, mine, std::chrono::floor<milliseconds>(less)); // below zero: longer
}

// Its last charge was spent when that was decided; it ends now.
void end_if_spent(MapCopy& m, entt::entity who, std::uint32_t id)
{
    auto const* const aura = find_aura(m, who, id);
    if (aura == nullptr)
        return;
    if (aura->charges != 0) // or it was cast again meanwhile
        return show_auras(m, who);
    remove_aura(m, who, id, Ending::over);
    settle(m, who);
}

void do_it(MapCopy& m, Going const& it)
{
    auto const self = m.find(it.self);
    if (self == entt::null)
        return;
    switch (life_of(m, self) == it.life ? it.act : ProcAct::nothing)
    {
    case ProcAct::cast: cast_it(m, self, it); break;
    case ProcAct::strike: strike_it(m, self, it); break;
    case ProcAct::renew: renew_it(m, self, it); break;
    case ProcAct::nothing:
    case ProcAct::spend:
    case ProcAct::breaks:
    case ProcAct::script: break;
    }
    if (it.spends)
        end_if_spent(m, self, it.aura);
}

void on_batch(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const awaiting = m.registry().try_get<Awaiting>(who);
    if (awaiting == nullptr)
        return;
    auto const at = std::ranges::find(awaiting->all, deadline.number, [](auto const& one) { return one.first; });
    if (at == awaiting->all.end())
        return;
    auto const it = at->second;
    awaiting->all.erase(at); // before it is done: it may set others off
    do_it(m, it);
}

// --- What is asked ---

struct Happened
{
    ProcEvent what;
    entt::entity by = entt::null; // nobody: it is gone, or the world
    entt::entity on = entt::null; // nobody
};
struct Decided
{
    Going it;
    bool instant = false;
};

std::uint32_t mana_of_its_class(MapCopy const& m, entt::entity who)
{
    auto const& identity = m.registry().get<Character>(who).identity;
    auto const* const base = m.shared().base_stats();
    auto const its = base == nullptr ? std::nullopt : base->of(identity.race, identity.class_id, level_of(m, who));
    return its ? its->mana : 0;
}

void ask(MapCopy& m, ProcSide side, Happened const& it, std::vector<Decided>& out)
{
    auto const self = side == ProcSide::done ? it.by : it.on;
    auto const other = side == ProcSide::done ? it.on : it.by;
    auto& r = m.registry();
    if (self == entt::null || !r.all_of<Player>(self))
        return;
    auto* const its = r.try_get<Listening>(self);
    if (its == nullptr)
        return;
    look_at_its_auras(m, self, *its);
    auto const version = m.shared().version;
    if ((spells::events_of(it.what, side, version) & its->its.events()) == 0)
        return; // nearly always

    auto const arms = armed(m, self);
    auto const* const stats = stats_of(m, self);
    std::vector<spells::Equipped> worn;
    for (auto const& one : world::worn(m, self).items)
        if (!one.broken && one.item != nullptr && one.slot < 19)
            worn.push_back({.slot = one.slot, .item_class = one.item->item_class, .subclass = one.item->item_subclass});
    spells::ProcBearer bearer{.id = m.ref(self).guid, .sitting = stand_state(m, self) != 0, .outdoors = is_outdoors(m, self), .worn = worn,
        .health = m.get(self, Field::UNIT_FIELD_MAXHEALTH), .mana = power_most(m, self, 0), .modifiers = modifiers_of(m, self)};
    for (std::size_t hand = 0; hand < arms.hands.size(); ++hand)
        if (arms.hands.at(hand).written_ms != 0)
            bearer.weapon_ms.at(hand) = arms.hands.at(hand).written_ms;
    if (stats != nullptr)
    {
        bearer.attack_power = static_cast<std::uint32_t>(std::max(static_cast<double>(stats->attack_power.total), 0.0));
        for (std::size_t hand = 0; hand < bearer.weapon_damage.size(); ++hand)
            bearer.weapon_damage.at(hand) = static_cast<std::uint32_t>(std::max((stats->attacks.at(hand).min + stats->attacks.at(hand).max) / 2, 0.0F));
    }
    spells::ProcOther another{.id = bearer.id, .health = bearer.health};
    if (other != entt::null && r.all_of<Player>(other))
        another = {.id = m.ref(other).guid, .health = m.get(other, Field::UNIT_FIELD_MAXHEALTH), .mana = mana_of_its_class(m, other)};

    std::vector<spells::Proc> procs;
    auto const now = std::chrono::duration_cast<milliseconds>(m.now().time_since_epoch()).count();
    its->its.happen(version, side, it.what, bearer, another, static_cast<std::uint64_t>(now), [&] { return static_cast<double>(roll(m)); }, procs);
    for (auto const& proc : procs)
    {
        auto const listens = std::ranges::find(its->all, proc.place, &Listening::Aura::place);
        auto* const aura = listens == its->all.end() ? nullptr : find_aura(m, self, listens->id);
        if (aura == nullptr)
            continue;
        if (proc.spends)
        {
            aura->charges = its->its.charges(proc.place);
            listens->charges = aura->charges;
            listens->spent = aura->charges == 0;
        }
        out.push_back({.it = {.self = m.ref(self), .other = other == entt::null ? EntityRef{} : m.ref(other), .life = life_of(m, self), .aura = aura->id,
                                 .spell = aura->spell, .caster = aura->caster, .effect = proc.line == nullptr ? std::uint8_t{0} : proc.line->effect, .act = proc.act,
                                 .to = proc.to, .spends = proc.spends, .cast = proc.cast, .starts = proc.named, .amount = proc.amount},
            .instant = proc.instant});
    }
}

void happen(MapCopy& m, Happened const& it, bool done = true, bool taken = true)
{
    std::vector<Decided> all;
    if (done)
        ask(m, ProcSide::done, it, all);
    if (taken)
        ask(m, ProcSide::taken, it, all);
    if (all.empty())
        return;
    for (auto const& one : all)
        if (one.instant)
            do_it(m, one.it);
    auto const delay = time_of(m, rules::Rule::proc_delay);
    for (auto const& one : all)
    {
        auto const self = one.instant ? entt::entity{entt::null} : m.find(one.it.self);
        if (self == entt::null)
            continue;
        // The spells come with the batches, a blow of a weapon between two of them: it waits for the one after the next.
        auto const wait = it.what.kind == ProcEvent::Kind::blow && it.what.spell == nullptr
                              ? delay + std::chrono::duration_cast<milliseconds>(delay * static_cast<double>(roll(m)))
                              : delay;
        auto const number = m.later(m.now() + wait, self, &on_batch);
        m.registry().get_or_emplace<Awaiting>(self).all.emplace_back(number, one.it);
    }
}

std::uint16_t how(std::optional<client::Miss> const& missed, bool critical)
{
    namespace on = spells::proc_on;
    if (!missed)
        return critical ? on::crit : on::hit;
    switch (*missed)
    {
    case client::Miss::missed: return on::miss;
    case client::Miss::resisted: return on::resist;
    case client::Miss::dodged: return on::dodge;
    case client::Miss::parried: return on::parry;
    case client::Miss::blocked: return on::block;
    case client::Miss::evaded: return on::evade;
    case client::Miss::immune:
    case client::Miss::immune_too: return on::immune;
    case client::Miss::deflected: return on::deflect;
    case client::Miss::absorbed: return on::absorb;
    case client::Miss::reflected: return on::reflect;
    }
    return on::miss;
}

void before_a_blow(MapCopy& m, Blow const& blow)
{
    auto const& hit = blow.hit;
    if (hit.kind == Hit::Kind::shield || hit.kind == Hit::Kind::world || !hit.from.sets_off)
        return;
    ProcEvent what{.kind = hit.kind == Hit::Kind::tick ? ProcEvent::Kind::tick : ProcEvent::Kind::blow, .hand = static_cast<ProcEvent::Hand>(hit.hand),
        .by_a_proc = hit.by_a_proc, .schools = hit.schools, .shares = hit.from.shares, .on = how(hit.missed, hit.critical),
        .spell = hit.spell == 0 ? nullptr : spell_of(m, hit.spell), .cast = hit.from.number, .damage = hit.damage, .absorbed = hit.absorbed, .blocked = hit.blocked,
        .cost = hit.from.cost};
    if (!hit.missed && hit.resisted > 0 && hit.damage == 0 && hit.absorbed == 0 && hit.blocked == 0)
        what.on = spells::proc_on::resist;
    happen(m, {.what = what, .by = blow.by, .on = blow.on});
}

void after_a_spell(MapCopy& m, SpellLanded const& it)
{
    auto const* const spell = spell_of(m, it.spell);
    if (spell == nullptr || !it.from.sets_off)
        return;
    happen(m, {.what = {.kind = it.tick ? ProcEvent::Kind::tick : ProcEvent::Kind::blow, .hand = static_cast<ProcEvent::Hand>(hand_of(*spell)), .helpful = !it.harmful,
                   .by_a_proc = it.by_a_proc, .schools = spells::schools_of(*spell), .shares = it.from.shares, .on = how({}, it.critical), .spell = spell,
                   .cast = it.from.number, .healed = it.healed, .gained = it.gained, .cost = it.from.cost},
                  .by = m.find(it.by), .on = m.find(it.on)});
}

void at_a_departure(MapCopy& m, SpellGone const& it)
{
    auto const* const spell = spell_of(m, it.spell);
    if (spell == nullptr || !it.from.sets_off)
        return;
    happen(m, {.what = {.kind = ProcEvent::Kind::cast, .hand = static_cast<ProcEvent::Hand>(hand_of(*spell)), .helpful = !it.harmful, .by_a_proc = it.by_a_proc,
                   .schools = spells::schools_of(*spell), .on = spells::proc_on::cast, .spell = spell, .cast = it.from.number, .cost = it.from.cost},
                  .by = m.find(it.by), .on = m.find(it.on)},
        true, false);
}

void at_a_death(MapCopy& m, Died const& it)
{
    auto const who = m.find(it.who);
    if (who == entt::null || !m.registry().all_of<Player>(who))
        return;
    if (auto const by = m.find(it.by); by != entt::null && by != who)
        happen(m, {.what = {.kind = ProcEvent::Kind::kill, .rewarding = !are_fighting(m, by, who) && !rewards::is_gray(level_of(m, by), level_of(m, who))}, .by = by, .on = who},
            true, false);
    happen(m, {.what = {.kind = ProcEvent::Kind::death}, .by = entt::null, .on = who}, false, true);
}

void on_beat(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const its = m.registry().try_get<Listening>(who);
    if (its == nullptr || its->beats != deadline.number)
        return;
    its->beats = m.later(m.now() + beat, who, &on_beat);
    if (life_of(m, who) == Life::alive)
        happen(m, {.what = {.kind = ProcEvent::Kind::heartbeat}, .by = who, .on = entt::null}, true, false);
}

// For those of every few seconds: nothing else would look at them.
void look(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto* const its = m.registry().try_get<Listening>(who); its != nullptr && its->looks == deadline.number)
    {
        its->looks = 0;
        look_at_its_auras(m, who, *its);
    }
}

// --- With its player ---

// What is left of their charges, in the rows of its auras.
void enter(MapCopy& m, entt::entity who)
{
    if (magic(m) == nullptr)
        return;
    auto const& rows = m.registry().get<Character>(who).rows.character_aura;
    for (auto& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        if (spell == nullptr || spell->proc_charges == 0)
            continue;
        auto const row = std::ranges::find_if(rows, [&](auto const& one) { return static_cast<std::uint32_t>(one.spell_id) == aura.spell && one.caster_guid == aura.caster; });
        auto const kept = row == rows.end() ? 0 : std::int64_t{row->charges};
        aura.charges = static_cast<std::uint16_t>(std::clamp<std::int64_t>(kept > 0 ? kept : std::int64_t{spell->proc_charges}, 0, UINT16_MAX)); // all of them, when none was written
    }
    its_auras_changed(m, who);
}

void save(MapCopy const& m, entt::entity who, Character& to)
{
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (aura.origin == Aura::Origin::cast && aura.charges != 0)
            for (auto& row : to.rows.character_aura)
                if (static_cast<std::uint32_t>(row.spell_id) == aura.spell && row.caster_guid == aura.caster)
                    row.charges = static_cast<decltype(row.charges)>(std::min<std::int64_t>(aura.charges, INT16_MAX));
}

void land(MapCopy& m, entt::entity who)
{
    if (auto* const its = m.registry().try_get<Listening>(who))
    {
        its->beats = 0; // its deadlines stayed on the map it left
        its->looks = 0;
    }
    its_auras_changed(m, who);
}

// What was to be set off is lost with the map; an aura without any charge left is not kept.
void leave(MapCopy& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Listening>(who);
    if (its == nullptr)
        return;
    std::vector<std::uint32_t> spent;
    for (auto const& one : its->all)
        if (one.spent)
            spent.push_back(one.id);
    for (auto const id : spent)
        end_if_spent(m, who, id);
}

} // namespace

void its_auras_changed(MapCopy& m, entt::entity who)
{
    auto& its = m.registry().get_or_emplace<Listening>(who);
    its.stale = true;
    if (its.looks == 0)
        its.looks = m.later(m.now(), who, &look);
}

bool spend_a_charge(MapCopy& m, entt::entity who, std::uint32_t id)
{
    auto* const aura = find_aura(m, who, id);
    if (aura == nullptr || aura->charges == 0)
        return false;
    --aura->charges;
    its_auras_changed(m, who);
    end_if_spent(m, who, id);
    return true;
}

void procs(Subjects& to)
{
    to.carries<Listening>();
    to.enters(&enter);
    to.lands(&land);
    to.dresses(&its_auras_changed);
    to.departs(&leave);
    to.leaves(&leave);
    to.saves(&save);
    to.strikes(&before_a_blow);
    to.hears<SpellLanded>(&after_a_spell);
    to.hears<SpellGone>(&at_a_departure);
    to.hears<Died>(&at_a_death);
}

} // namespace cm::map::world
