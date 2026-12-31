// SPDX-License-Identifier: MIT
#include "map/world/Spells.h"

#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Blows.h"
#include "map/world/Bodies.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"
#include "map/world/Later.h"
#include "map/world/Moves.h"
#include "map/world/Recoveries.h"
#include "map/world/Runes.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/SpellDamage.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"
#include "map/world/Talents.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace cm::map::world
{

namespace f = client::move_flag;
using client::Field;
using client::Opcode;
using link::Expansion;
using spells::CastResult;
using spells::Refusal;
using std::chrono::milliseconds;

namespace
{

constexpr std::uint8_t warrior = 1;
constexpr std::uint32_t all_or_none = 0x04000000; // Spell::attributes_ex: missed by one, it does nothing to anybody
constexpr std::uint32_t too_far_above = 10; // levels: a rank is not for who is that much under it
constexpr std::uint32_t travels = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::falling_far;

struct NotDone // spells said in the log already: of the map
{
    std::vector<std::uint32_t> said;
};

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
    bool const strikes = may_strike(m, who, on);
    out.aimed.helpable = !strikes && (other != nullptr ? other->side : corpse->side) == r.get<Player>(who).side;
    out.aimed.attackable = strikes;
    out.aimed.in_party = itself;  // the groups are not known here
    out.aimed.in_raid = itself;
    out.aimed.alive = other != nullptr && life_of(m, on) == Life::alive;
    out.level = other != nullptr ? m.get(on, Field::UNIT_FIELD_LEVEL) : 1;
    out.player = true; // or what is left of one
    out.in_combat = other != nullptr && in_combat(m, on);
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
    state.in_combat = in_combat(m, who);
    state.form = r.get<Auras>(who).form;
    state.warrior = r.get<Character>(who).identity.class_id == warrior;
    state.moving = (r.get<Motion>(who).last.flags & travels) != 0;
    state.powers = powers_of(m, who);
    if (auto const runes = runes_of(m, who))
        state.runes = *runes;
    if (on != entt::null)
        out.target = target_state(m, who, on);
    return out;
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
    if (auto const refused = spells::check(magic(m)->spells, spell, now.caster, now.state, cooldowns_of(m, who), request))
        return refused;
    if (spells::has_effect(spell, spell_effect::teleport) && !has_a_home(m, who))
        return {CastResult::bad_targets};
    if (raises_the_dead(spell) && (!now.target || now.target->aimed.alive || !now.target->aimed.helpable))
        return {now.target && now.target->aimed.alive ? CastResult::target_not_dead : CastResult::bad_targets};
    if (item && item->used_up != 0 && !has_item(m, who, item->used_up))
        return {CastResult::item_gone};
    if (spells::has_effect(spell, spell_effect::duel))
        if (auto const why = duel_refusal(m, who, on); why != CastResult::none)
            return {why};
    if (now.target && on != who && !now.target->aimed.attackable)
        for (std::size_t i = 0; i < 3; ++i)
            if (spell.effect.at(i) == spell_effect::damage && (spells::reach_of(spell, true).target >> i & 1U) != 0)
                return {CastResult::bad_targets};
    if (auto const why = glyph_refusal(m, who, spell, item ? item->socket : 0))
        return why;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect.at(i) == spell_effect::set_of_talents && spells::amount(spell, i, now.caster).at(0) > sets_of_talents(m, who))
            return {CastResult::spell_unavailable};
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

// From centre to centre, however near: measured, the official servers had no least distance.
Clock::duration flight(Place const& from, Place const& to, float speed)
{
    auto const yards = std::hypot(from.x - to.x, from.y - to.y, from.z - to.z);
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>{static_cast<double>(yards) / static_cast<double>(speed)});
}

// Everything went well: it is paid, done, told. `at_once`: nobody heard of it yet.
void finish(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell, bool at_once)
{
    auto const& data = magic(m)->spells;
    auto const guid = m.ref(who).guid;
    auto const on = cast.on ? m.find(cast.on) : entt::null;
    bool const on_unit = on != entt::null && on != who;
    auto const caster = caster_of(m, who, spell);

    client::SpellGo go;
    go.head = head_of(m, who, cast, client::cast_flag::go | recovery_flag(spell));
    go.server_ms = m.now_ms();
    go.targets = cast.targets;
    if (cast.item && cast.item->used_up != 0 && !settle(m, who, Deal{.losses = {{.item = cast.item->used_up, .count = 1}}}))
        return tell_failed(m, who, cast, {CastResult::item_gone});
    if (!cast.item)
    {
        auto const cost = spells::cost(data, spell, caster, powers_of(m, who));
        take_runes(m, who, cost.runes, go);
        if (cost.runic_power_won != 0)
            change_power(m, who, 6, cost.runic_power_won);
        if (cost.power == spells::power::health)
            spend_health(m, who, cost.amount);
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
    bool const hostile = on_unit && !is_helpful(spell) && may_strike(m, who, on);
    std::optional<SentSpell> sent; // to the other one
    if (on_unit && reach.target != 0)
        sent = settled(m, {.spell = spell, .caster = who, .on = on, .effects = reach.target, .how = caster, .hostile = hostile});
    bool const missed = sent && sent->missed;
    bool const itself = reach.caster != 0 && !(missed && (spell.attributes_ex & all_or_none) != 0);
    if (itself)
        go.hits.push_back(guid);
    if (missed)
    {
        go.misses.push_back({.target = m.ref(on).guid, .why = *sent->missed});
        go.head.flags |= client::cast_flag::misses;
    }
    else if (sent)
        go.hits.push_back(m.ref(on).guid);

    auto recovery = spells::recovery(data, spell, caster, cast.item ? cast.item->recovery : spells::ItemRecovery{});
    recovery.global_ms = 0; // it runs since the start
    cooldowns_of(m, who).start(spell.id, cast.item ? cast.item->kind : 0, recovery, time_of(m.now()));

    if (hostile)
        fight(m, who, on); // from its departure on, whatever becomes of it
    if (spells::is_channelled(spell) && !missed)
        if (auto const lasts = spells::duration(data, spell, caster); lasts && *lasts != 0)
            begin_channel(m, who, cast, *lasts);
    // As the official servers: what it does to who casts is told before the cast, with the channel; what it does to another, after, at the next turn or
    // when its flight is over.
    if (itself)
    {
        auto own = settled(m, {.spell = spell, .caster = who, .on = who, .effects = reach.caster, .how = caster});
        own.socket = cast.item ? cast.item->socket : 0;
        land_spell(m, who, who, own);
    }
    if (at_once)
        tell_start(m, watchers(m, who, true), who, cast, spell, 0);
    if (auto const done = client::write_cast_done(spell.id)) // 1.12.1: before the end, else its bar stays
        m.send(who, Opcode::SMSG_CAST_RESULT, *done);
    if (auto const body = client::write_spell_go(go))
        m.send(watchers(m, who, true), Opcode::SMSG_SPELL_GO, *body);
    if (sent)
        send_later(m, who, on, m.now() + (sent->flies ? flight(m.place(who), m.place(on), spell.speed) : Clock::duration{}), *sent, &land_spell);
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
    finish(m, who, cast, *spell, false);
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

} // namespace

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
    out.modifiers = modifiers_of(m, who);
    return out;
}

void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, Refusal const& why)
{
    m.send(who, Opcode::SMSG_CAST_RESULT, client::write_cast_refused(spell, count, why));
}

bool in_line_of_sight(MapCopy const& m, Place const& from, Place const& to)
{
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    if (terrain == nullptr)
        return true;
    // From eyes to eyes, whoever they are: the size of a player is not known here.
    constexpr double eyes = 2;
    auto const eyes_of = [](Place const& at) { return terrain::Vec{static_cast<double>(at.x), static_cast<double>(at.y), static_cast<double>(at.z) + eyes}; };
    return terrain->sees(m.key().map, eyes_of(from), eyes_of(to));
}

void cast_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto const* const its = spell_of(m, spell))
        finish(m, who, {.spell = spell, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = m.place(who)}, *its, true);
}

std::string not_done_here(gamedata::Spell const& spell, Expansion version, bool on_unit, bool carries)
{
    if (spells::is_next_swing(spell) || spells::is_auto_repeat(spell))
        return "it goes with the blows";
    if (!carries && (std::ranges::any_of(spell.reagent, [](auto const item) { return item > 0; }) || spell.totem != std::array<std::uint32_t, 2>{} ||
                        spell.required_totem_category != std::array<std::uint16_t, 2>{}))
        return "it takes something, or asks for a tool";
    if (auto const why = left_to_a_script(spell); !why.empty())
        return std::format("no row says all it does: {}", why);
    auto const reach = spells::reach_of(spell, on_unit);
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const effect = spell.effect.at(i);
        if (effect == 0)
            continue;
        bool const harms = effect == spell_effect::damage || (effect == spell_effect::aura && harms_by_ticks(spell.effect_aura.at(i)));
        if (harms && spell.defense_type > of_magic)
            return "it strikes as a weapon does, and none does yet";
        if (harms && ((spell.attributes_ex & spells::attribute_ex::finishing) != 0 || spell.effect_points_per_combo.at(i) != 0))
            return "nobody has combo points yet";
        if (does_nothing(spell, i))
            continue;
        if (!is_done_here(spell, i))
            return std::format("nothing does its effect {} yet", effect);
        auto const kind = spell.effect_aura.at(i);
        if (effect == spell_effect::aura && !is_handled(version, kind))
            return std::format("nothing does its aura {} yet", kind);
        if (effect == spell_effect::aura && spell.proc_charges != 0 && (kind == aura_kind::modifies || kind == aura_kind::modifies_a_part))
            return "nothing counts its charges yet";
        // Those two know the place that their second target speaks of: one's home, that of the flag of a duel.
        if (effect != spell_effect::teleport && effect != spell_effect::duel && ((reach.pet | reach.world | reach.unknown) >> i & 1U) != 0)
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
    cooldowns_of(m, who).start(
        spell->id, item ? item->kind : 0, {.global_category = recovery.global_category, .global_ms = recovery.global_ms}, time_of(m.now()));
    if (ms == 0)
    {
        finish(m, who, begun, *spell, true);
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
        cooldowns_of(m, who).clear_global(spell->start_recovery_category);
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
    if (cast->channels)
        return push_channel_back(m, who);
    if ((spell->interrupt_flags & spells::interrupt::pushed_back) == 0)
        return;
    // Never longer than it was at first.
    auto const more = std::min<Clock::duration>(milliseconds{wotlk ? 500 : blow_before_wotlk(cast->pushed)}, m.now() - cast->since);
    ++cast->pushed;
    cast->since += more;
    cast->until += more;
    cast->deadline = m.later(cast->until, who, &cast_over);
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_DELAYED,
        client::write_spell_delayed(m.ref(who).guid, static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(more).count())));
}

void spells(Subjects& to)
{
    to.packet(Opcode::CMSG_CAST_SPELL, &on_cast);
    to.packet(Opcode::CMSG_CANCEL_CAST, &on_cancel_cast);
    to.carries<Carrying>();
    to.departs([](MapCopy& m, entt::entity who) { stop_casting(m, who, CastResult::interrupted); });
    to.seen(&seen);
    to.step(Step::act, &look_at_their_steps);
}

} // namespace cm::map::world
