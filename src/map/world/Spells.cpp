// SPDX-License-Identifier: MIT
#include "map/world/Spells.h"

#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Bodies.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Stats.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace cm::map::world
{

namespace f = client::move_flag;
namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;
using link::Expansion;
using spells::CastResult;
using spells::Refusal;
using std::chrono::milliseconds;

namespace
{

constexpr std::uint8_t warrior = 1;
constexpr std::uint8_t death_knight = 6;
constexpr std::uint32_t in_combat = 0x00080000; // UNIT_FIELD_FLAGS
constexpr auto rune_comes_back = std::chrono::seconds{10};
constexpr std::uint32_t too_far_above = 10; // levels: a rank is not for who is that much under it
constexpr std::uint32_t travels = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::falling_far;

struct Cast // the one it casts, or channels
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0;
    client::SpellTargets targets;
    EntityRef on; // nothing: no unit
    std::optional<ByItem> item;
    Clock::time_point since;
    Clock::time_point until;
    std::uint64_t deadline = 0;
    Place from;
    bool channels = false;
    std::uint8_t pushed = 0; // times
};

struct Recovering // goes with it
{
    spells::Cooldowns cooldowns;
};

struct Changing // its spells; goes with it
{
    spells::Modifiers now;
};
struct ModifiersTold // to its client, that is there
{
    std::vector<spells::Modifiers::Total> all;
};

struct RuneSet // a death knight's
{
    spells::Runes runes{{{0}, {0}, {1}, {1}, {2}, {2}}};
    std::array<Clock::time_point, 6> back{};
};

struct NotDone // spells said in the log already: of the map
{
    std::vector<std::uint32_t> said;
};

spells::Time time_of(Clock::time_point at)
{
    return std::chrono::duration_cast<milliseconds>(at.time_since_epoch()).count();
}

// The family of the spells of a class (SpellClassSet).
std::uint8_t family_of(std::uint8_t class_id)
{
    constexpr std::array<std::uint8_t, 12> families{0, 4, 10, 9, 8, 6, 15, 11, 3, 5, 0, 7};
    return class_id < families.size() ? families.at(class_id) : std::uint8_t{0};
}

class HasAuras final : public spells::Auras
{
public:
    HasAuras(MapCopy const& m, entt::entity who) : m_map(m), m_who(who) {}
    [[nodiscard]] bool has(std::uint32_t spell) const override { return has_aura(m_map, m_who, spell); }
    // A corpse has none, and other fields at this place.
    [[nodiscard]] std::uint32_t states() const override { return m_map.registry().all_of<Player>(m_who) ? m_map.get(m_who, Field::UNIT_FIELD_AURASTATE) : 0; }

private:
    MapCopy const& m_map;
    entt::entity m_who;
};

// All that a check asks of one who casts and of whom it casts on.
struct Situation
{
    spells::Caster caster;
    spells::CasterState state;
    std::optional<spells::TargetState> target;
};

spells::Caster caster_of(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    auto const& known = *magic(m);
    auto const& identity = m.registry().get<Character>(who).identity;
    spells::Caster out;
    std::optional<std::uint32_t> skill;
    if (auto const from = spells::skill_of(known.spells, spell.id, identity.race, identity.class_id); from && known.skills.is_profession(*from))
        skill = skill_value(m, who, *from);
    out.level = spells::spell_level(spell, level_of(m, who), skill);
    if (auto const* const stats = stats_of(m, who))
    {
        out.cast_speed = stats->cast_time_factor;
        out.ranged_attack_ms = stats->attacks[cm::stats::attack::ranged].time_ms;
    }
    if (auto const* const changing = m.registry().try_get<Changing>(who))
        out.modifiers = &changing->now;
    return out;
}

spells::Powers powers_of(MapCopy const& m, entt::entity who)
{
    spells::Powers out;
    out.health = m.get(who, Field::UNIT_FIELD_HEALTH);
    out.base_health = m.get(who, Field::UNIT_FIELD_BASE_HEALTH);
    out.base_mana = m.get(who, Field::UNIT_FIELD_BASE_MANA);
    for (std::uint8_t power = 0; power < out.now.size(); ++power)
        out.now.at(power) = power_now(m, who, power);
    return out;
}

bool is_in_front(Place const& of, Place const& what)
{
    auto const angle = std::atan2(what.y - of.y, what.x - of.x) - of.orientation;
    return std::cos(angle) >= 0; // half of what is around
}

spells::TargetState target_state(MapCopy const& m, entt::entity who, entt::entity on)
{
    auto const& r = m.registry();
    auto const& here = m.place(who);
    auto const& there = m.place(on);
    spells::TargetState out;
    bool const itself = who == on;
    auto const* const other = r.try_get<Player>(on);
    auto const* const corpse = r.try_get<Corpse>(on);
    out.aimed.itself = itself;
    out.aimed.helpable = (other != nullptr ? other->side : corpse->side) == r.get<Player>(who).side;
    out.aimed.attackable = false; // nobody fights yet
    out.aimed.in_party = itself;  // the groups are not known here
    out.aimed.in_raid = itself;
    out.aimed.alive = other != nullptr && life_of(m, on) == Life::alive;
    out.level = other != nullptr ? m.get(on, Field::UNIT_FIELD_LEVEL) : 1;
    out.player = true; // or what is left of one
    out.in_combat = other != nullptr && (m.get(on, Field::UNIT_FIELD_FLAGS) & in_combat) != 0;
    out.seen = itself || contains(r.get<Sight>(who).seen, m.ref(on).guid);
    out.in_sight = itself || in_line_of_sight(m, here, there);
    out.in_front = itself || is_in_front(here, there);
    auto const dx = here.x - there.x;
    auto const dy = here.y - there.y;
    auto const dz = here.z - there.z;
    out.distance = std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
    out.aim.friendly = out.aimed.helpable;
    out.aim.target_is_player = out.player;
    auto const runs = [&](entt::entity one) {
        auto const flags = r.get<Motion>(one).last.flags;
        return (flags & (f::forward | f::strafe_left | f::strafe_right)) != 0 && (flags & f::walk) == 0;
    };
    out.aim.both_run = !itself && r.all_of<Motion>(on) && runs(who) && runs(on);
    out.aim.target_reach = 1.5F;
    return out;
}

Situation situation(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, entt::entity on, bool by_item)
{
    auto const& r = m.registry();
    Situation out;
    out.caster = caster_of(m, who, spell);
    auto& state = out.state;
    state.known = by_item || knows(m, who, spell.id);
    state.casting = r.all_of<Cast>(who);
    state.alive = life_of(m, who) == Life::alive;
    state.standing = stand_state(m, who) == 0;
    state.in_combat = (m.get(who, Field::UNIT_FIELD_FLAGS) & in_combat) != 0;
    state.form = r.get<Auras>(who).form;
    state.warrior = r.get<Character>(who).identity.class_id == warrior;
    state.moving = (r.get<Motion>(who).last.flags & travels) != 0;
    state.powers = powers_of(m, who);
    if (auto const* const runes = r.try_get<RuneSet>(who))
        state.runes = runes->runes;
    if (on != entt::null)
        out.target = target_state(m, who, on);
    return out;
}

void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, Refusal const& why)
{
    m.send(who, Opcode::SMSG_CAST_RESULT, client::write_cast_refused(spell, count, why));
}

// Once for each spell and each map.
void say_not_done(MapCopy& m, gamedata::Spell const& spell, std::string const& why)
{
    auto& said = m.registry().ctx().emplace<NotDone>().said;
    if (std::ranges::contains(said, spell.id))
        return;
    said.push_back(spell.id);
    m.shared().log.info("the spell {} ({}) is refused: {}", spell.id, spell.name, why);
}

// What the checks ask, then what they leave to who has the world.
Refusal refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, Situation& now, spells::Request request, entt::entity on,
    std::optional<ByItem> const& item)
{
    HasAuras const mine{m, who};
    std::optional<HasAuras> its;
    now.state.auras = &mine;
    auto const* const carrying = m.registry().try_get<Carrying>(who);
    now.state.belongings = carrying == nullptr ? nullptr : carrying->its.get();
    if (now.target)
    {
        its.emplace(m, on);
        now.target->auras = &*its;
        request.target = &*now.target;
    }
    request.now = time_of(m.now());
    if (item)
    {
        request.item = item->kind;
        request.item_recovery = item->recovery;
    }
    if (auto const refused = spells::check(magic(m)->spells, spell, now.caster, now.state, m.registry().get<Recovering>(who).cooldowns, request))
        return refused;
    if (spells::has_effect(spell, spell_effect::teleport) && !has_a_home(m, who))
        return {CastResult::bad_targets};
    if (raises_the_dead(spell) && (!now.target || now.target->aimed.alive || !now.target->aimed.helpable))
        return {now.target && now.target->aimed.alive ? CastResult::target_not_dead : CastResult::bad_targets};
    auto const whom = now.target ? on : who;
    if (!is_helpful(spell) || !std::ranges::any_of(spell.effect, puts_an_aura))
        return {};
    if (whom != who && spell.spell_level > m.get(whom, Field::UNIT_FIELD_LEVEL) + too_far_above)
        return {CastResult::lowlevel};
    if (has_a_better(m, whom, spell, m.ref(who).guid))
        return {CastResult::aura_bounced};
    return {};
}

client::CastHead head_of(MapCopy const& m, entt::entity who, Cast const& cast, std::uint32_t flags)
{
    auto const guid = m.ref(who).guid;
    return {.source = cast.item ? cast.item->guid : guid, .caster = guid, .spell = cast.spell, .count = cast.count, .flags = flags};
}

// 3.3.5a: its client begins no global cooldown when it hears of the spell, it did when it asked. The official servers do not say so of
// those of one second: a rogue's, a cat's.
std::uint32_t recovery_flag(gamedata::Spell const& spell)
{
    constexpr std::uint32_t one_second = 1000;
    return client::since(Expansion::wotlk) && spell.start_recovery_time != one_second ? client::cast_flag::no_global : 0U;
}

void tell_start(MapCopy const& m, std::vector<std::uint64_t> to, entt::entity who, Cast const& cast, gamedata::Spell const& spell, std::uint32_t ms)
{
    client::SpellStart start;
    start.head = head_of(m, who, cast, client::cast_flag::start | recovery_flag(spell));
    start.cast_ms = ms;
    start.targets = cast.targets;
    if (auto const body = client::write_spell_start(start))
        m.send(std::move(to), Opcode::SMSG_SPELL_START, *body);
}

// --- Its end ---

void tell_failed(MapCopy const& m, entt::entity who, Cast const& cast, Refusal const& why)
{
    auto const guid = m.ref(who).guid;
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILURE, client::write_spell_failure(guid, cast.spell, cast.count, why.result));
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILED_OTHER, client::write_spell_failed_other(guid, cast.spell, cast.count, why.result));
    refuse(m, who, cast.spell, cast.count, why);
}

// 1.12.1's packets of a channel say nobody's name: for its own client alone.
void tell_channel(MapCopy const& m, entt::entity who, Opcode opcode, Bytes const& body)
{
    if (client::since(Expansion::tbc))
        m.send(watchers(m, who, true), opcode, body);
    else
        m.send(who, opcode, body);
}

void show_channel(MapCopy& m, entt::entity who, std::uint64_t object, std::uint32_t spell)
{
    m.set(who, Field::UNIT_FIELD_CHANNEL_OBJECT, static_cast<std::uint32_t>(object), m.by(who));
    m.set(who, Field::UNIT_FIELD_CHANNEL_OBJECT, static_cast<std::uint32_t>(object >> 32U), m.by(who), 1);
    m.set(who, Field::UNIT_CHANNEL_SPELL, spell, m.by(who));
    m.set(who, Field::UNIT_FIELD_CHANNEL_SPELL, spell, m.by(who)); // the same, in 3.3.5a
}

void end_channel(MapCopy& m, entt::entity who)
{
    auto const cast = m.registry().get<Cast>(who);
    m.registry().remove<Cast>(who);
    auto const guid = m.ref(who).guid;
    tell_channel(m, who, Opcode::MSG_CHANNEL_UPDATE, client::write_channel_update(guid, 0));
    show_channel(m, who, 0, 0);
    if (cast.until <= m.now())
        return; // its time was over: so is that of what it held
    std::vector<entt::entity> all{who};
    if (auto const on = cast.on ? m.find(cast.on) : entt::null; on != entt::null && on != who)
        all.push_back(on);
    for (auto const on : all)
    {
        std::vector<std::uint32_t> held;
        for (auto const& aura : m.registry().get<Auras>(on).all)
            if (aura.origin == Aura::Origin::cast && aura.spell == cast.spell && aura.caster == guid)
                held.push_back(aura.id);
        for (auto const id : held)
            remove_aura(m, on, id);
        if (!held.empty())
            settle(m, on);
    }
}

void channel_over(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const cast = m.registry().try_get<Cast>(who); cast != nullptr && cast->channels && cast->deadline == deadline.number)
        end_channel(m, who);
}

void take_runes(MapCopy& m, entt::entity who, std::array<std::uint8_t, 3> const& asked, client::SpellGo& go);

// Everything went well: it is paid, done, told. `at_once`: nobody heard of it yet.
void finish(MapCopy& m, entt::entity who, Cast cast, gamedata::Spell const& spell, bool at_once)
{
    auto& r = m.registry();
    auto const& data = magic(m)->spells;
    auto const guid = m.ref(who).guid;
    auto const on = cast.on ? m.find(cast.on) : entt::null;
    bool const on_unit = on != entt::null && on != who;
    auto const caster = caster_of(m, who, spell);

    client::SpellGo go;
    go.head = head_of(m, who, cast, client::cast_flag::go | recovery_flag(spell));
    go.server_ms = m.now_ms();
    go.targets = cast.targets;
    if (!cast.item)
    {
        auto const cost = spells::cost(data, spell, caster, powers_of(m, who));
        take_runes(m, who, cost.runes, go);
        if (cost.runic_power_won != 0)
            change_power(m, who, 6, cost.runic_power_won);
        if (cost.power == spells::power::health)
            change_health(m, who, -std::int64_t{cost.amount});
        else if (cost.power >= 0 && cost.amount != 0)
        {
            pay(m, who, static_cast<std::uint8_t>(cost.power), cost.amount);
            if (client::since(Expansion::wotlk)) // which tells its client what is left
                go.power_left = power_now(m, who, static_cast<std::uint8_t>(cost.power));
            if (cost.power == spells::power::mana)
                spent_mana(m, who);
        }
    }
    auto const reach = spells::reach_of(spell, on_unit);
    if (reach.caster != 0)
        go.hits.push_back(guid);
    if (on_unit && reach.target != 0)
        go.hits.push_back(m.ref(on).guid);

    auto recovery = spells::recovery(data, spell, caster, cast.item ? cast.item->recovery : spells::ItemRecovery{});
    recovery.global_ms = 0; // it runs since the start
    r.get<Recovering>(who).cooldowns.start(spell.id, cast.item ? cast.item->kind : 0, recovery, time_of(m.now()));

    if (spells::is_channelled(spell))
        if (auto const lasts = spells::duration(data, spell, caster); lasts && *lasts != 0)
        {
            cast.channels = true;
            cast.since = m.now();
            cast.until = m.now() + milliseconds{*lasts};
            cast.from = m.place(who);
            cast.deadline = m.later(cast.until, who, &channel_over);
            r.emplace_or_replace<Cast>(who, cast);
            auto const object = on_unit ? m.ref(on).guid : guid;
            show_channel(m, who, object, spell.id);
            tell_channel(m, who, Opcode::MSG_CHANNEL_START, client::write_channel_start(guid, spell.id, *lasts));
        }
    do_effects(m, {.spell = spell, .caster = who, .target = on_unit ? on : who, .on_unit = on_unit, .how = caster});
    // What it did is told first, as the official servers: the channel, the auras, what was healed; then the cast.
    if (at_once)
        tell_start(m, watchers(m, who, true), who, cast, spell, 0);
    if (auto const done = client::write_cast_done(spell.id)) // 1.12.1: before the end, else its bar stays
        m.send(who, Opcode::SMSG_CAST_RESULT, *done);
    if (auto const body = client::write_spell_go(go))
        m.send(watchers(m, who, true), Opcode::SMSG_SPELL_GO, *body);
    if (spells::has_effect(spell, spell_effect::teleport))
        go_home(m, who); // last: it may be elsewhere then
}

void cast_over(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto const* const at = m.registry().try_get<Cast>(who);
    if (at == nullptr || at->channels || at->deadline != deadline.number)
        return;
    auto cast = *at;
    m.registry().remove<Cast>(who);
    auto const* const spell = spell_of(m, cast.spell);
    if (spell == nullptr) // the tables were changed meanwhile
        return tell_failed(m, who, cast, {CastResult::interrupted});
    auto const on = cast.on ? m.find(cast.on) : entt::null;
    if (cast.on && on == entt::null)
        return tell_failed(m, who, cast, {CastResult::bad_targets});
    auto now = situation(m, who, *spell, on, cast.item.has_value());
    auto const& here = m.place(who);
    now.state.moving = now.state.moving || here.x != cast.from.x || here.y != cast.from.y || here.z != cast.from.z;
    auto const ms = static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(cast.until - cast.since).count());
    if (auto const refused = refusal(m, who, *spell, now, {.finishing = true, .cast_ms = ms}, on, cast.item))
        return tell_failed(m, who, cast, refused);
    finish(m, who, std::move(cast), *spell, false);
}

// --- Runes ---

void rune_back(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    if (auto* const its = m.registry().try_get<RuneSet>(who))
        for (std::size_t i = 0; i < its->runes.size(); ++i)
            its->runes.at(i).ready = its->runes.at(i).ready || its->back.at(i) <= m.now();
}

std::uint8_t ready_runes(spells::Runes const& runes)
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < runes.size(); ++i)
        out = static_cast<std::uint8_t>(out | (runes.at(i).ready ? 1U << i : 0U));
    return out;
}

void take_runes(MapCopy& m, entt::entity who, std::array<std::uint8_t, 3> const& asked, client::SpellGo& go)
{
    auto* const its = m.registry().try_get<RuneSet>(who);
    if (its == nullptr || asked == std::array<std::uint8_t, 3>{})
        return;
    client::RunesUsed used{.before = ready_runes(its->runes), .after = 0, .back = {}};
    auto const taken = spells::choose_runes(its->runes, asked).value_or(0);
    for (std::size_t i = 0; i < its->runes.size(); ++i)
        if ((taken >> i & 1U) != 0)
        {
            its->runes.at(i).ready = false;
            its->back.at(i) = m.now() + rune_comes_back;
            used.back.push_back(0);
        }
    used.after = ready_runes(its->runes);
    go.runes = std::move(used);
    m.later(m.now() + rune_comes_back, who, &rune_back);
}

// --- What its client asks ---

void on_cast(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const request = client::read_cast_spell(packet.body))
        cast(m, who, *request);
}

void on_cancel_cast(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_cancel_cast(packet.body);
    auto const* const cast = m.registry().try_get<Cast>(who);
    if (asked && cast != nullptr && !cast->channels && cast->spell == asked->spell)
        stop_casting(m, who, CastResult::interrupted);
}

void on_cancel_channel(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_cancel_spell(packet.body);
    if (auto const* const cast = m.registry().try_get<Cast>(who); asked && cast != nullptr && cast->channels && cast->spell == *asked)
        end_channel(m, who);
}

// Those who cast and took a step.
void look_at_their_steps(MapCopy& m)
{
    std::vector<entt::entity> stopped;
    for (auto&& [who, cast] : m.registry().view<Cast>().each())
    {
        auto const& here = m.place(who);
        auto const* const spell = spell_of(m, cast.spell);
        if (spell == nullptr || (here.x == cast.from.x && here.y == cast.from.y && here.z == cast.from.z))
            continue;
        if (cast.channels ? (spell->channel_interrupt_flags & spells::aura_interrupt::moving) != 0
                          : (spell->interrupt_flags & spells::interrupt::moving) != 0)
            stopped.push_back(who);
    }
    for (auto const who : stopped)
        stop_casting(m, who, CastResult::interrupted);
}

// --- With its player ---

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
        auto const end = [&](std::int64_t left) { return left > away ? now + std::min(left - away, longest) : 0; };
        spells::Cooldown one{.spell = static_cast<std::uint32_t>(row.spell_id), .item = static_cast<std::uint32_t>(row.item_entry),
            .category = static_cast<std::uint32_t>(row.category_id), .spell_end = end(row.remaining_ms), .category_end = end(row.category_remaining_ms)};
        if (one.spell_end != 0 || one.category_end != 0)
            cooldowns.restore(one);
    }
    r.emplace<Changing>(who, Changing{spells::Modifiers{family_of(character.identity.class_id)}});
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
    auto& r = m.registry();
    // Its client is told of them with its book, from its rows.
    r.get<Character>(who).rows.character_spell_cooldown = cooldown_rows(m, who);
    if (client::since(Expansion::wotlk) && r.get<Character>(who).identity.class_id == death_knight)
        r.emplace<RuneSet>(who);
}

void tell_modifier(MapCopy const& m, entt::entity who, spells::Modifiers::Total const& total)
{
    if (auto const body = client::write_spell_modifier(total.bit, total.op, total.value))
        m.send(who, total.percent ? Opcode::SMSG_SET_PCT_SPELL_MODIFIER : Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, *body);
}

void arrive(MapCopy& m, entt::entity who)
{
    m.registry().emplace<ModifiersTold>(who);
    refresh_modifiers(m, who);
}

// One that comes to see it while it casts.
void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const* const cast = m.registry().try_get<Cast>(what);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (spell == nullptr || cast->until <= m.now())
        return;
    auto const ms = [](Clock::duration time) { return static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(time).count()); };
    auto const left = ms(cast->until - m.now());
    if (client::since(Expansion::wotlk))
    {
        if (auto const body = client::write_resume_cast_bar(m.ref(what).guid, cast->on.guid, cast->spell, left, ms(cast->until - cast->since)))
            m.send(viewer, Opcode::SMSG_RESUME_CAST_BAR, *body);
    }
    else if (!cast->channels) // a channel is in its fields
        tell_start(m, {m.registry().get<Client>(viewer).session}, what, *cast, *spell, left);
}

void save(MapCopy const& m, entt::entity who, Character& to)
{
    to.rows.character_spell_cooldown = cooldown_rows(m, who);
}

} // namespace

bool in_line_of_sight(MapCopy const& /*m*/, Place const& /*from*/, Place const& /*to*/)
{
    return true;
}

std::string not_done_here(gamedata::Spell const& spell, Expansion version, bool on_unit, bool carries)
{
    if (spells::is_next_swing(spell) || spells::is_auto_repeat(spell))
        return "it goes with the blows";
    if (!carries && (std::ranges::any_of(spell.reagent, [](auto const item) { return item > 0; }) || spell.totem != std::array<std::uint32_t, 2>{} ||
                        spell.required_totem_category != std::array<std::uint16_t, 2>{}))
        return "it takes something, or asks for a tool";
    auto const reach = spells::reach_of(spell, on_unit);
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const effect = spell.effect.at(i);
        if (effect == 0)
            continue;
        if (!is_done_here(spell, i))
            return std::format("nothing does its effect {} yet", effect);
        auto const kind = spell.effect_aura.at(i);
        if (effect == spell_effect::aura && !is_handled(version, kind))
            return std::format("nothing does its aura {} yet", kind);
        if (effect == spell_effect::aura && spell.proc_charges != 0 && (kind == aura_kind::modifies || kind == aura_kind::modifies_a_part))
            return "nothing counts its charges yet";
        if (effect != spell_effect::teleport && ((reach.pet | reach.world | reach.unknown) >> i & 1U) != 0)
            return std::format("whom its effect {} is for is not known here ({}, {})", effect, spell.implicit_target_a.at(i), spell.implicit_target_b.at(i));
    }
    return {};
}

bool cast(MapCopy& m, entt::entity who, client::CastRequest const& request, std::optional<ByItem> const& item)
{
    auto& r = m.registry();
    auto const* const spell = spell_of(m, request.spell);
    if (spell == nullptr)
        return refuse(m, who, request.spell, request.count, {magic(m) == nullptr ? CastResult::spell_unavailable : CastResult::not_known}), false;
    bool const raises = raises_the_dead(*spell);
    auto const units = client::target_flag::unit | (raises ? client::target_flag::friend_corpse | client::target_flag::enemy_corpse : 0U);
    bool const names_a_unit = (request.targets.mask & units) != 0 && request.targets.object != 0;
    auto on = names_a_unit ? m.find(request.targets.object) : entt::null;
    if (on != entt::null && !r.all_of<Player>(on) && (!raises || body_of(m, request.targets.object) == entt::null))
        on = entt::null; // a corpse, for a spell that has nothing to do with one; or bones
    if (names_a_unit && on == entt::null)
        return refuse(m, who, request.spell, request.count, {CastResult::bad_targets}), false;
    // What needs no unit is for who casts, whomever its client names.
    if (!raises && spells::target_needed(*spell).where != spells::Where::target)
        on = entt::null;
    bool const on_unit = on != entt::null && on != who;
    if ((item || knows(m, who, spell->id)) && !spells::is_passive(*spell))
        if (auto const why = not_done_here(*spell, m.shared().version, on_unit, r.all_of<Carrying>(who)); !why.empty())
        {
            say_not_done(m, *spell, why);
            return refuse(m, who, request.spell, request.count, {CastResult::spell_unavailable}), false;
        }
    auto now = situation(m, who, *spell, on, item.has_value());
    auto const& data = magic(m)->spells;
    auto const ms = spells::cast_time(data, *spell, now.caster);
    if (is_landing(m, who))
        now.state.moving = false; // its client is not there yet
    if (auto const refused = refusal(m, who, *spell, now, {.cast_ms = ms}, on, item))
        return refuse(m, who, request.spell, request.count, refused), false;

    Cast begun{.spell = spell->id, .count = request.count, .targets = request.targets, .on = on == entt::null ? EntityRef{} : m.ref(on), .item = item,
        .since = m.now(), .until = m.now() + milliseconds{ms}, .from = m.place(who)};
    auto const recovery = spells::recovery(data, *spell, now.caster, item ? item->recovery : spells::ItemRecovery{});
    r.get<Recovering>(who).cooldowns.start(
        spell->id, item ? item->kind : 0, {.global_category = recovery.global_category, .global_ms = recovery.global_ms}, time_of(m.now()));
    if (ms == 0)
    {
        finish(m, who, std::move(begun), *spell, true);
        return true;
    }
    tell_start(m, watchers(m, who, true), who, begun, *spell, ms);
    begun.deadline = m.later(begun.until, who, &cast_over);
    r.emplace_or_replace<Cast>(who, std::move(begun));
    return true;
}

bool is_casting(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Cast>(who);
}

bool stop_casting(MapCopy& m, entt::entity who, CastResult why)
{
    auto const* const at = m.registry().try_get<Cast>(who);
    if (at == nullptr)
        return false;
    if (at->channels)
    {
        end_channel(m, who);
        return true;
    }
    auto const cast = *at;
    m.registry().remove<Cast>(who);
    if (auto const* const spell = spell_of(m, cast.spell)) // what did not happen gives it back
        m.registry().get<Recovering>(who).cooldowns.clear_global(spell->start_recovery_category);
    tell_failed(m, who, cast, {why});
    return true;
}

void push_back(MapCopy& m, entt::entity who)
{
    auto* const cast = m.registry().try_get<Cast>(who);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (spell == nullptr)
        return;
    bool const wotlk = client::since(Expansion::wotlk);
    if (wotlk && cast->pushed >= 2)
        return; // twice at most
    auto const guid = m.ref(who).guid;
    // Half a second, and a quarter of a channel, in 3.3.5a; before, a second the first time, then a fifth of one less each time.
    auto const before = std::max<int>(1000 - (200 * cast->pushed), 200);
    if (cast->channels)
    {
        if ((spell->channel_interrupt_flags & 0x4000U) == 0)
            return;
        auto const all = std::chrono::duration_cast<milliseconds>(cast->until - cast->since);
        auto const less = wotlk ? all / 4 : milliseconds{before};
        ++cast->pushed;
        cast->until = std::max(cast->until - less, m.now());
        cast->deadline = m.later(cast->until, who, &channel_over);
        auto const left = static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(cast->until - m.now()).count());
        return tell_channel(m, who, Opcode::MSG_CHANNEL_UPDATE, client::write_channel_update(guid, left));
    }
    if ((spell->interrupt_flags & spells::interrupt::pushed_back) == 0)
        return;
    // Never longer than it was at first.
    auto const more = std::min<Clock::duration>(milliseconds{wotlk ? 500 : before}, m.now() - cast->since);
    ++cast->pushed;
    cast->since += more;
    cast->until += more;
    cast->deadline = m.later(cast->until, who, &cast_over);
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_DELAYED,
        client::write_spell_delayed(guid, static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(more).count())));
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

void refresh_modifiers(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto const version = m.shared().version;
    spells::Modifiers now{family_of(r.get<Character>(who).identity.class_id)};
    for (auto const& aura : r.get<Auras>(who).all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !acts(m, who, aura, *spell))
            continue;
        std::array const masks{&spell->effect_spell_class_mask_a, &spell->effect_spell_class_mask_b, &spell->effect_spell_class_mask_c};
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto const kind = spell->effect_aura.at(i);
            if ((aura.effects >> i & 1U) == 0 || (kind != aura_kind::modifies && kind != aura_kind::modifies_a_part) || spell->effect_misc_value.at(i) < 0 ||
                spell->effect_misc_value.at(i) >= spells::modifier_ops(version))
                continue;
            auto const mask = client::since(Expansion::wotlk) ? *masks.at(i) : spells::ClassMask{spell->effect_item_type.at(i), 0, 0};
            now.add(version, static_cast<spells::Op>(spell->effect_misc_value.at(i)), kind == aura_kind::modifies_a_part, mask, aura.amounts.at(i) * aura.stacks);
        }
    }
    r.emplace_or_replace<Changing>(who, Changing{std::move(now)});
    auto* const told = r.try_get<ModifiersTold>(who);
    if (told == nullptr)
        return;
    auto const& changing = r.get<Changing>(who).now;
    std::vector<spells::Modifiers::Total> const all{changing.totals().begin(), changing.totals().end()};
    auto const same = [](spells::Modifiers::Total const& a, spells::Modifiers::Total const& b) {
        return a.bit == b.bit && a.op == b.op && a.percent == b.percent;
    };
    for (auto const& old : told->all)
        if (std::ranges::none_of(all, [&](auto const& one) { return same(one, old); }))
            tell_modifier(m, who, {old.bit, old.op, old.percent, 0});
    for (auto const& one : all)
        if (!std::ranges::contains(told->all, one))
            tell_modifier(m, who, one);
    told->all = all;
}

void spells(Subjects& to)
{
    to.packet(Opcode::CMSG_CAST_SPELL, &on_cast);
    to.packet(Opcode::CMSG_CANCEL_CAST, &on_cancel_cast);
    to.packet(Opcode::CMSG_CANCEL_CHANNELLING, &on_cancel_channel);
    to.carries<Recovering>();
    to.carries<Changing>();
    to.carries<Carrying>();
    to.enters(&enter);
    to.lands(&land);
    to.arrived(&arrive);
    to.departs([](MapCopy& m, entt::entity who) { stop_casting(m, who, CastResult::interrupted); });
    to.saves(&save);
    to.seen(&seen);
    to.step(Step::act, &look_at_their_steps);
}

} // namespace cm::map::world
