// SPDX-License-Identifier: MIT
#include "map/world/Death.h"

#include "game/client/packets/Death.h"
#include "game/spells/Attributes.h"
#include "game/spells/CastResult.h"
#include "map/world/Aboard.h"
#include "map/world/Auras.h"
#include "map/world/Blows.h"
#include "map/world/Bodies.h"
#include "map/world/Book.h"
#include "map/world/Chat.h"
#include "map/world/Controls.h"
#include "map/world/Effects.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Groups.h"
#include "map/world/Happenings.h"
#include "map/world/Logout.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using rules::Rule;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr auto fades_after = 1s;         // a ghost, for those who saw it die
constexpr auto ask_again = 1s;           // for the number of its corpse
constexpr auto an_offer_lasts = 60s;     // its client declines it then
constexpr float corpse_reach = 40.5F;    // the client shows its button at 40, and does not check
constexpr std::uint32_t release_timer = 0x08;     // PLAYER_FIELD_BYTES
constexpr std::uint32_t timers = 3;               // breath, tiredness, fire
constexpr std::uint8_t night_elf = 4;
constexpr std::uint32_t ghost_spell = 8326;

struct Dead // not released
{
    Clock::time_point release;
};
struct Ghost
{
    std::uint32_t map = 0; // of its corpse
    Place body;
};
struct Deaths // the last ones
{
    std::uint8_t counted = 0;
    Clock::time_point last;
    Clock::time_point corpse; // it can be taken back from then on
};
struct Fading // a ghost, for those who saw it die
{
    Clock::time_point until;
};
struct Offer // to live again
{
    std::uint64_t from = 0;
    Destination to;
    Restored with;
    bool after_the_delay = true;
    Clock::time_point at;
};

template <class T>
bool is(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<T>(who);
}

void mark(MapCopy& m, entt::entity who, Field field, std::uint32_t bit, bool on)
{
    auto const before = m.get(who, field);
    m.set(who, field, on ? before | bit : before & ~bit, m.by(who));
}

// 1.12.1 has this byte elsewhere.
std::uint32_t seen_as_a_ghost()
{
    return client::since(link::Expansion::tbc) ? 0x00010000U : 0x01000000U; // UNIT_FIELD_BYTES_1
}

gamedata::Graveyard const* graveyard_of(MapCopy const& m, entt::entity who)
{
    auto const& at = m.place(who);
    auto const& player = m.registry().get<Player>(who);
    return m.shared().tables->graveyards(m.shared().version).nearest(m.key().map, player.zone, at.x, at.y, at.z, player.side);
}

void stop_timers(MapCopy const& m, entt::entity who)
{
    for (std::uint32_t which = 0; which < timers; ++which)
        m.send(who, Opcode::SMSG_STOP_MIRROR_TIMER, client::write_stop_mirror_timer(which));
}

void walk_on_water(MapCopy& m, entt::entity who, bool on)
{
    auto const counter = next_order(m, who);
    m.send(who, on ? Opcode::SMSG_MOVE_WATER_WALK : Opcode::SMSG_MOVE_LAND_WALK, client::write_move_order({.guid = m.ref(who).guid, .counter = counter}));
}

void save_soon(MapCopy const& m, entt::entity who)
{
    if (auto const& moved = m.shared().handlers.moved)
        moved(static_cast<Guid>(m.ref(who).guid));
}

// The most a ghost waits.
milliseconds longest_delay(MapCopy const& m)
{
    return static_cast<int>(m.shared().game.of(Rule::death_delay_count)) * time_of(m, Rule::death_delay_step);
}

// How long before its corpse, from now on.
Clock::duration count_a_death(MapCopy& m, entt::entity who)
{
    auto const now = m.now();
    auto* const before = m.registry().try_get<Deaths>(who);
    Deaths its{.counted = 0, .last = now, .corpse = now};
    if (before != nullptr)
    {
        // The last one too, but for as long as one lasts beyond those before it.
        Clock::duration const forgotten_after = time_of(m, Rule::death_delay_forget);
        auto const left = (before->counted + 1) * forgotten_after - (now - before->last);
        if (left > 0s)
            its.counted = static_cast<std::uint8_t>(std::min<std::int64_t>(static_cast<std::int64_t>(m.shared().game.of(Rule::death_delay_count)), (left + forgotten_after - Clock::duration{1}) / forgotten_after));
    }
    auto const wait = its.counted * time_of(m, Rule::death_delay_step);
    its.corpse += wait;
    m.registry().emplace_or_replace<Deaths>(who, its);
    return wait;
}

std::uint32_t ms_before_its_corpse(MapCopy const& m, entt::entity who)
{
    auto const* const deaths = m.registry().try_get<Deaths>(who);
    if (deaths == nullptr || deaths->corpse <= m.now())
        return 0;
    return static_cast<std::uint32_t>(std::chrono::ceil<milliseconds>(deaths->corpse - m.now()).count());
}

void lose_its_auras(MapCopy& m, entt::entity who)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && (spell->attributes_ex_c & spells::attribute_ex_c::lasts_in_death) == 0)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id, Ending::death);
    settle(m, who);
}

void empty_its_powers(MapCopy& m, entt::entity who)
{
    for (std::uint8_t const power : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{3}, std::uint8_t{6}})
        if (auto const has = power_now(m, who, power); has != 0)
            change_power(m, who, power, -std::int64_t{has});
}

// What a ghost is, whatever it was.
void haunt(MapCopy& m, entt::entity who)
{
    auto const& character = m.registry().get<Character>(who);
    auto const& body = character.rows.character_corpse.value();
    m.registry().emplace_or_replace<Ghost>(who, Ghost{.map = static_cast<std::uint32_t>(body.map_id),
                                                    .body = {static_cast<float>(body.pos_x), static_cast<float>(body.pos_y), static_cast<float>(body.pos_z), 0}});
    m.set(who, Field::UNIT_FIELD_HEALTH, 1, m.by(who));
    empty_its_powers(m, who);
    mark(m, who, Field::PLAYER_FLAGS, player_flag::ghost, true);
    mark(m, who, Field::UNIT_FIELD_BYTES_1, seen_as_a_ghost(), true);
    put_by_itself(m, who, ghost_spell);
    if (character.identity.race == night_elf)
        put_by_itself(m, who, wisp_spell);
    settle(m, who);
    m.look_again(who);
}

// What one has that takes its corpse back.
Restored by_its_corpse(MapCopy const& m, entt::entity who)
{
    auto const part = [&](std::uint32_t most) { return static_cast<std::uint32_t>(m.shared().game.of(Rule::death_corpse_part) * most); };
    return {.health = std::max(part(m.get(who, Field::UNIT_FIELD_MAXHEALTH)), 1U), .mana = part(power_most(m, who, 0)), .energy = part(power_most(m, who, 3))};
}

// Its corpse would stay above the sea, out of the reach of a ghost: it lives again at once, at its graveyard; or where it lies, when none is known.
void live_again_ashore(MapCopy& m, entt::entity who)
{
    auto const* const at = graveyard_of(m, who);
    auto const orientation = m.place(who).orientation;
    revive(m, who, by_its_corpse(m, who));
    if (at != nullptr)
        send_to(m, who, {.map = at->map, .place = {at->x, at->y, at->z, orientation}});
}

void its_time_is_over(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    if (auto const* const dead = m.registry().try_get<Dead>(who); dead != nullptr && dead->release <= m.now())
        release(m, who);
}

// --- What its client asks ---

void on_release(MapCopy& m, entt::entity who, Packet const& /*packet*/)
{
    release(m, who); // a ghost asks too, and one that lives: nothing then
}

void on_where_is_my_corpse(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    std::optional<client::WorldPlace> at;
    if (auto const* const ghost = m.registry().try_get<Ghost>(who))
        at = client::WorldPlace{.map = ghost->map, .x = ghost->body.x, .y = ghost->body.y, .z = ghost->body.z};
    m.send(who, Opcode::MSG_CORPSE_QUERY, client::write_corpse_place(at));
}

void on_reclaim(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const* const ghost = m.registry().try_get<Ghost>(who);
    // It names it, or not when it does not see it: it has only one.
    if (!client::read_reclaim_corpse(packet.body) || ghost == nullptr || is_landing(m, who) || ghost->map != m.key().map || ms_before_its_corpse(m, who) != 0 ||
        !within(m.place(who), ghost->body, corpse_reach))
        return;
    revive(m, who, by_its_corpse(m, who));
}

void on_answer(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const answer = client::read_resurrect_response(packet.body);
    auto const* const its = m.registry().try_get<Offer>(who);
    if (!answer || its == nullptr)
        return;
    auto const offer = *its;
    if (answer->accepted && answer->from != offer.from)
        return; // of an older one
    m.registry().remove<Offer>(who);
    if (!answer->accepted || life_of(m, who) == Life::alive || (offer.after_the_delay && ms_before_its_corpse(m, who) != 0))
        return;
    if (client::present(Opcode::SMSG_PRE_RESURRECT))
        m.send(watchers(m, who, true), Opcode::SMSG_PRE_RESURRECT, client::write_pre_resurrect(m.ref(who).guid));
    revive(m, who, offer.with);
    send_to(m, who, offer.to);
}

// It says it obeyed: where it is counts.
void on_water_walk_ack(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_water_walk_ack(packet.body);
    if (ack && ack->guid == m.ref(who).guid && ack->movement && !stands_rooted(m, who))
        // It falls, from no height: as a heartbeat, the clients of the others would play that fall with the speed of its last jump.
        move(m, who, *ack->movement, Opcode::MSG_MOVE_WATER_WALK, true);
}

// --- With its player ---

void enter(MapCopy& m, entt::entity who)
{
    auto const& character = m.registry().get<Character>(who);
    if (auto const& body = character.rows.character_corpse)
    {
        auto const now = std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        auto const waited = milliseconds{std::clamp<std::int64_t>(now - body->created_at, 0, longest_delay(m).count())};
        haunt(m, who);
        m.registry().emplace<Deaths>(who, Deaths{.counted = 0, .last = m.now(), .corpse = m.now() + longest_delay(m) - waited});
        lay_body(m, who);
        return;
    }
    // One that never played has none written.
    if (character.progress.health > 0 || character.progress.played_total == 0)
        return;
    m.registry().emplace<Dead>(who, Dead{.release = m.now() + time_of(m, Rule::death_release_time)});
    m.set(who, Field::UNIT_FIELD_HEALTH, 0, m.by(who));
    empty_its_powers(m, who);
}

void land(MapCopy& m, entt::entity who)
{
    if (auto const* const dead = m.registry().try_get<Dead>(who); dead != nullptr && !is_on_the_road(m, who))
    {
        m.later(std::max(dead->release, m.now()), who, &its_time_is_over);
    }
}

void arrive(MapCopy& m, entt::entity who)
{
    if (!is<Ghost>(m, who))
        return;
    m.send(who, Opcode::SMSG_CORPSE_RECLAIM_DELAY, client::write_reclaim_delay(ms_before_its_corpse(m, who)));
    walk_on_water(m, who, true);
}

// --- Its commands ---

// It, or the one that is named; entt::null: nobody of that name plays.
std::pair<MapCopy*, entt::entity> whom(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const name = words.rest();
    if (name.empty())
        return {&m, who};
    if (auto const found = player_named(m, name); found.first != nullptr)
        return found;
    system_line(m, who, "Nobody of this name is in the world.");
    return {&m, entt::null};
}

// .die [name]
void die_now(MapCopy& m, entt::entity who, Arguments& words)
{
    if (auto const [map, one] = whom(m, who, words); one != entt::null)
        die(*map, one);
}

// .revive [name]
void revive_now(MapCopy& m, entt::entity who, Arguments& words)
{
    if (auto const [map, one] = whom(m, who, words); one != entt::null)
        revive(*map, one, {.health = map->get(one, Field::UNIT_FIELD_MAXHEALTH), .mana = power_most(*map, one, 0), .energy = power_most(*map, one, 3)});
}

} // namespace

Life life_of(MapCopy const& m, entt::entity who)
{
    if ((m.get(who, Field::PLAYER_FLAGS) & player_flag::ghost) != 0)
        return Life::ghost;
    return m.get(who, Field::UNIT_FIELD_HEALTH) == 0 ? Life::dead : Life::alive;
}

void die(MapCopy& m, entt::entity who, Killer const& killer)
{
    if (life_of(m, who) != Life::alive)
        return;
    auto& r = m.registry();
    stop_casting(m, who, spells::CastResult::interrupted);
    r.remove<Offer>(who);
    r.emplace<Dead>(who, Dead{.release = m.now() + time_of(m, Rule::death_release_time)});
    m.later(m.now() + time_of(m, Rule::death_release_time), who, &its_time_is_over);
    hold(m, who, Hold::death, true);
    stand(m, who, 0);
    m.set(who, Field::UNIT_NPC_EMOTESTATE, 0, m.by(who));
    if (client::since(link::Expansion::tbc))
        m.send(who, Opcode::SMSG_STANDSTATE_UPDATE, client::write_stand_state_update(0));
    stop_timers(m, who);
    if (count_a_death(m, who) > 0s)
        m.send(who, Opcode::SMSG_CORPSE_RECLAIM_DELAY, client::write_reclaim_delay(ms_before_its_corpse(m, who)));
    if (auto const* const at = graveyard_of(m, who))
        m.send(who, Opcode::SMSG_DEATH_RELEASE_LOC, client::write_release_place(client::WorldPlace{.map = at->map, .x = at->x, .y = at->y, .z = at->z}));
    lose_its_auras(m, who);
    empty_its_powers(m, who);
    stop_fighting(m, who);
    m.set(who, Field::UNIT_FIELD_HEALTH, 0, m.by(who));
    mark(m, who, Field::PLAYER_FIELD_BYTES, release_timer, true); // in the same update: its client reads it when its health falls
    save_soon(m, who);
    happened(m, Died{.who = m.ref(who), .by = killer.by, .spell = killer.spell});
}

void release(MapCopy& m, entt::entity who)
{
    if (life_of(m, who) != Life::dead)
        return;
    if (is_aboard(m, who))
        return live_again_ashore(m, who);
    auto& r = m.registry();
    auto const number = m.shared().bodies.numbers.take();
    if (number == 0)
    {
        r.get<Dead>(who).release = m.now() + ask_again;
        m.later(m.now() + ask_again, who, &its_time_is_over);
        return;
    }
    r.remove<Dead>(who);
    auto const at = m.place(who);
    auto const now = std::chrono::duration_cast<milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    r.get<Character>(who).rows.character_corpse = link::msg::gen::CharacterCorpseRow{.corpse_id = static_cast<std::int64_t>(number), .map_id = static_cast<std::int32_t>(m.key().map),
        .instance_id = {}, .pos_x = at.x, .pos_y = at.y, .pos_z = at.z, .orientation = at.orientation, .corpse_type = 1, .phase_mask = 1, .created_at = now};
    auto const* const graveyard = graveyard_of(m, who);
    if (client::present(Opcode::SMSG_PRE_RESURRECT))
        m.send(watchers(m, who, true), Opcode::SMSG_PRE_RESURRECT, client::write_pre_resurrect(m.ref(who).guid));
    hold(m, who, Hold::death, false);
    haunt(m, who);
    // They are told what it is now, and lose it a moment later, as from the official servers: a client that kept it dead would show it getting
    // up when it comes back. However far its graveyard is.
    m.registry().emplace_or_replace<Fading>(who, Fading{.until = m.now() + fades_after});
    m.later(m.now() + fades_after, who, [](MapCopy& map, entt::entity whose, Deadline const&) { map.look_again(whose); });
    walk_on_water(m, who, true);
    stop_timers(m, who);
    lay_body(m, who);
    if (graveyard != nullptr)
        send_to(m, who, {.map = graveyard->map, .place = {graveyard->x, graveyard->y, graveyard->z, at.orientation}});
    save_soon(m, who);
}

void revive(MapCopy& m, entt::entity who, Restored const& with)
{
    auto const was = life_of(m, who);
    if (was == Life::alive)
        return;
    auto& r = m.registry();
    r.remove<Dead, Ghost, Offer, Fading>(who);
    m.send(who, Opcode::SMSG_DEATH_RELEASE_LOC, client::write_release_place({}));
    if (was == Life::ghost)
    {
        for (auto const spell : {ghost_spell, wisp_spell})
            remove_auras_of(m, who, spell);
        settle(m, who);
        walk_on_water(m, who, false);
        leave_bones(m, who);
    }
    else
    {
        hold(m, who, Hold::death, false);
        stop_timers(m, who);
    }
    mark(m, who, Field::PLAYER_FLAGS, player_flag::ghost, false);
    mark(m, who, Field::UNIT_FIELD_BYTES_1, seen_as_a_ghost(), false);
    m.set(who, Field::UNIT_FIELD_HEALTH, std::clamp(with.health, 1U, std::max(m.get(who, Field::UNIT_FIELD_MAXHEALTH), 1U)), m.by(who));
    change_power(m, who, 0, std::int64_t{with.mana} - power_now(m, who, 0));
    change_power(m, who, 3, std::int64_t{with.energy} - power_now(m, who, 3));
    m.look_again(who);
    save_soon(m, who);
    happened(m, LivesAgain{.who = m.ref(who)});
}

void fall(MapCopy& m, entt::entity who, float height)
{
    constexpr float harmless = 14.57F; // yards: what is lost beyond them was measured on the official servers
    constexpr std::uint16_t feather_fall = 105;
    constexpr std::uint16_t hovers = 106;
    constexpr std::uint16_t safe_fall = 144;
    auto const safe = yards_of(m, Rule::fall_safe_height);
    if (height < safe || life_of(m, who) != Life::alive)
        return;
    height -= safe - harmless;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = spell_of(m, aura.spell); spell != nullptr && acts(m, who, aura, *spell))
            for (std::size_t i = 0; i < 3; ++i)
            {
                auto const kind = (aura.effects >> i & 1U) != 0 ? spell->effect_aura.at(i) : std::uint16_t{0};
                if (kind == feather_fall || kind == hovers)
                    return;
                if (kind == safe_fall)
                    height -= static_cast<float>(aura.amounts.at(i));
            }
    auto const most = m.get(who, Field::UNIT_FIELD_MAXHEALTH);
    auto const part = std::min((0.018F * height - 0.2426F) * static_cast<float>(m.shared().game.of(Rule::fall_damage)), 1.0F);
    auto const damage = part <= 0 ? 0U : static_cast<std::uint32_t>(part * static_cast<float>(most));
    if (damage == 0)
        return;
    strike(m, {.on = who, .hit = {.kind = Hit::Kind::world, .damage = damage}}, [&](MapCopy& there, Taken const& /*taken*/) {
        there.send(watchers(there, who, true), Opcode::SMSG_ENVIRONMENTALDAMAGELOG, client::write_fall_damage(there.ref(who).guid, damage));
    });
}

entt::entity body_of(MapCopy const& m, std::uint64_t guid)
{
    auto const body = m.find(guid);
    if (body == entt::null)
        return entt::null;
    auto const* const corpse = m.registry().try_get<Corpse>(body);
    return (corpse != nullptr ? !corpse->bones : is<Player>(m, body) && life_of(m, body) == Life::dead) ? body : entt::null;
}

bool raises_the_dead(gamedata::Spell const& spell) noexcept
{
    return std::ranges::any_of(spell.effect, [](std::uint8_t effect) { return effect == spell_effect::raise || effect == spell_effect::raise_a_part; });
}

void offer_life(MapCopy& m, entt::entity caster, entt::entity body, gamedata::Spell const& spell, std::size_t effect, std::int32_t amount)
{
    auto const* const corpse = m.registry().try_get<Corpse>(body);
    auto const owner = corpse != nullptr ? corpse->owner : static_cast<Guid>(m.ref(body).guid);
    auto const at = m.shared().players.find(owner);
    if (at == m.shared().players.end())
        return;
    auto& there = *at->second;
    auto const who = there.find(owner);
    if (life_of(there, who) == Life::alive)
        return;
    if (auto const* const before = there.registry().try_get<Offer>(who); before != nullptr && m.now() - before->at < an_offer_lasts)
        return; // it is asked already
    auto const given = static_cast<std::uint32_t>(std::max(amount, 1));
    Restored with{.health = given, .mana = static_cast<std::uint32_t>(std::max(spell.effect_misc_value.at(effect), 0)), .energy = power_most(there, who, 3)};
    if (spell.effect.at(effect) == spell_effect::raise_a_part)
    {
        auto const part = [&](std::uint32_t most) { return static_cast<std::uint32_t>(std::uint64_t{most} * std::min(given, 100U) / 100); };
        with.health = part(there.get(who, Field::UNIT_FIELD_MAXHEALTH));
        with.mana = part(power_most(there, who, 0));
    }
    bool const after_the_delay = (spell.attributes_ex_c & spells::attribute_ex_c::before_the_delay) == 0;
    auto const from = m.ref(caster).guid;
    there.registry().emplace_or_replace<Offer>(
        who, Offer{.from = from, .to = {.map = m.key().map, .place = m.place(caster)}, .with = with, .after_the_delay = after_the_delay, .at = m.now()});
    there.send(who, Opcode::SMSG_RESURRECT_REQUEST, client::write_resurrect_request({.from = from, .name = {}, .by_a_healer = false, .after_the_delay = after_the_delay}));
}

bool fades(MapCopy const& m, entt::entity ghost)
{
    auto const* const fading = m.registry().try_get<Fading>(ghost);
    return fading != nullptr && m.now() < fading->until;
}

bool may_see(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const& r = m.registry();
    auto const* const ghost = r.try_get<Ghost>(viewer);
    bool const of_a_ghost = r.all_of<Ghost>(what);
    if (same_group(m, viewer, what)) // a raid as a whole
        return true;
    if (ghost == nullptr)
    {
        if (!of_a_ghost)
            return true;
        return fades(m, what) && r.all_of<Sight>(viewer) && contains(r.get<Sight>(viewer).seen, m.ref(what).guid);
    }
    return of_a_ghost || r.all_of<Corpse>(what) || (ghost->map == m.key().map && within(m.place(viewer), ghost->body, yards_of(m, Rule::death_living_distance)));
}

void death(Subjects& to)
{
    to.packet(Opcode::CMSG_REPOP_REQUEST, &on_release);
    to.packet(Opcode::MSG_CORPSE_QUERY, &on_where_is_my_corpse);
    to.packet(Opcode::CMSG_RECLAIM_CORPSE, &on_reclaim);
    to.packet(Opcode::CMSG_RESURRECT_RESPONSE, &on_answer);
    to.packet(Opcode::CMSG_MOVE_WATER_WALK_ACK, &on_water_walk_ack);
    to.command({"die", &die_now});
    to.command({"revive", &revive_now});
    to.carries<Dead>();
    to.carries<Ghost>();
    to.carries<Deaths>();
    to.carries<Offer>();
    to.enters(&enter);
    to.lands(&land);
    to.arrived(&arrive);
    to.leaves(&take_body);
}

} // namespace cm::map::world
