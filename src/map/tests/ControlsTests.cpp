// SPDX-License-Identifier: MIT
// What takes a player's control away: stunned, rooted, silenced, pacified, disarmed; in a duel of 1 and 2, before a third one.
#include "map/tests/ControlsPlay.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

BOOST_AUTO_TEST_SUITE(controls)

BOOST_DATA_TEST_CASE(stunned_then_free, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Held play{version};
    play.put(1, id::stun, 2);
    BOOST_TEST(play.flags(2) == unit::stunned);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 0U); // not of frost
    // Its root, then the aura; its flag comes with the fields.
    auto const names = play.names(2);
    BOOST_TEST(names.ends_with(wotlk ? "SMSG_FORCE_MOVE_ROOT SMSG_AURA_UPDATE" : "SMSG_FORCE_MOVE_ROOT SMSG_UPDATE_AURA_DURATION"), names);
    BOOST_TEST(play.heard(3, Opcode::SMSG_FORCE_MOVE_ROOT).empty());
    play.obey(true);
    auto const seen = play.heard(3, Opcode::MSG_MOVE_ROOT);
    BOOST_TEST_REQUIRE(seen.size() == 1U);
    BOOST_TEST((client::read_moved(seen[0])->movement.flags & f::root) != 0U);
    // It neither walks nor turns.
    play.told.clear();
    play.look(2, 1, home_x + 9, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.look(2, 1);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 3);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == std::numbers::pi_v<float>);
    play.turn();
    BOOST_TEST(play.names(3).empty());

    play.wait(version == Expansion::classic ? 15s : 10s);
    BOOST_TEST(!play.has(2, id::stun));
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 0U);
    BOOST_TEST(play.unroots() == 1U);
    if (wotlk)
        BOOST_TEST(play.names(2).contains("SMSG_FORCE_MOVE_UNROOT SMSG_AURA_UPDATE"), play.names(2));
    play.obey(false);
    play.look(2, 1, home_x + 4, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 4);
}

BOOST_DATA_TEST_CASE(who_is_rooted_looks_around, each_version, version)
{
    Held play{version};
    play.put(1, id::roots, 2);
    BOOST_TEST(play.has(2, id::roots));
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 8U); // frozen
    play.obey(true);
    play.told.clear();
    // A client that lies stays where it is.
    play.look(2, 1, home_x + 30, f::forward | f::turn_left, Opcode::MSG_MOVE_START_TURN_LEFT);
    auto const& place = play.map(2).place(play.entity(2));
    BOOST_TEST(place.x == home_x + 3);
    BOOST_TEST(place.orientation == 1.0F);
    auto const seen = play.heard(3, Opcode::MSG_MOVE_START_TURN_LEFT);
    BOOST_TEST_REQUIRE(seen.size() == 1U);
    auto const moved = client::read_moved(seen[0]).value().movement;
    BOOST_TEST(moved.x == home_x + 3);
    BOOST_TEST((moved.flags & (f::root | f::turn_left | f::forward)) == (f::root | f::turn_left));
    // It casts and strikes all the same; stunned besides, it does not turn any more.
    play.told.clear();
    play.cast(2, id::whistle);
    BOOST_TEST(world::is_casting(play.map(2), play.entity(2)));
    play.put(1, id::stun, 2);
    play.look(2, 2);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == 1.0F);
    play.take(id::stun, 2);
    play.look(2, 2);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == 2.0F);
    play.take(id::roots, 2);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 0U);
}

// The first that ends frees nobody; its client is ordered once.
BOOST_DATA_TEST_CASE(two_at_once, each_version, version)
{
    Held play{version};
    play.put(1, id::stun, 2);
    play.put(1, id::short_stun, 2); // half of 8 s
    BOOST_TEST((play.has(2, id::stun) && play.has(2, id::short_stun)));
    play.wait(4s);
    BOOST_TEST((play.has(2, id::stun) && !play.has(2, id::short_stun)));
    BOOST_TEST(play.flags(2) == unit::stunned);
    play.put(1, id::roots, 2);
    BOOST_TEST(play.roots() == 1U);
    play.take(id::stun, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.unroots() == 0U); // still rooted
    play.lay(id::silence, 2);
    play.lay(id::both, 2);
    BOOST_TEST(play.flags(2) == (unit::silenced | unit::pacified));
    play.take(id::both, 2);
    BOOST_TEST(play.flags(2) == unit::silenced);
    play.take(id::silence, 2);
    BOOST_TEST(play.flags(2) == 0U);
    play.take(id::roots, 2);
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.unroots() == 1U);
}

BOOST_DATA_TEST_CASE(what_it_casts_is_stopped, each_version, version)
{
    Held play{version};
    auto const casts = [&] { return world::is_casting(play.map(2), play.entity(2)); };
    // A silence: what it is for alone.
    play.cast(2, id::whistle);
    BOOST_TEST_REQUIRE(casts());
    play.put(1, id::silence, 2);
    BOOST_TEST(casts());
    BOOST_TEST(play.flags(2) == unit::silenced);
    play.cancel(2, Opcode::CMSG_CANCEL_CHANNELLING, 0);
    world::stop_casting(play.map(2), play.entity(2), spells::CastResult::interrupted);
    play.take(id::silence, 2);
    for (auto const& [cast, control] : {std::pair{id::prayer, id::silence}, std::pair{id::prayer, id::both}, std::pair{id::whistle, id::stun}, std::pair{id::prayer, id::stun}})
    {
        play.told.clear();
        play.cast(2, cast);
        BOOST_TEST_REQUIRE(casts());
        play.told.clear();
        play.lay(control, 2);
        BOOST_TEST(!casts());
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
        // Before all the rest.
        BOOST_TEST(play.names(2).starts_with("SMSG_SPELL_FAILURE"), play.names(2));
        play.told.clear();
        play.cast(2, cast);
        BOOST_TEST(!casts());
        // Its mechanic, when it has one, is the reason that is told.
        BOOST_TEST(play.refused(2) == play.number(control == id::both ? spells::CastResult::silenced : spells::CastResult::prevented_by_mechanic));
        play.take(control, 2);
        BOOST_TEST(play.flags(2) == 0U);
    }
    // A channel, and the aura it held.
    play.cast(2, id::litany);
    BOOST_TEST_REQUIRE((casts() && play.has(2, id::litany)));
    play.lay(id::silence, 2);
    BOOST_TEST((!casts() && !play.has(2, id::litany) && play.has(2, id::silence)));
    BOOST_TEST(play.flags(2) == unit::silenced);
}

// Who loses its duel while it casts: it begs, and that stuns it. Its bar stopped a second too late on its client, that was told besides that the blow put it back.
BOOST_DATA_TEST_CASE(who_begs_casts_no_more, each_version, version)
{
    for (auto const cast : {id::prayer, id::whistle, id::litany})
    {
        Held play{version};
        play.cast(2, cast);
        play.wait(500ms);
        BOOST_TEST_REQUIRE(world::is_casting(play.map(2), play.entity(2)));
        play.told.clear();
        auto const blow = world::strike(play.map(2), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 100'000}});
        BOOST_TEST_REQUIRE(blow.lost_the_duel);
        // At once, not at the next turn.
        BOOST_TEST(!world::is_casting(play.map(2), play.entity(2)));
        BOOST_TEST(play.has(2, id::begs));
        BOOST_TEST(play.channel(2) == 0U);
        play.wait(12s); // longer than any of them
        for (Guid const one : {2, 3})
        {
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_DELAYED).empty());
            auto const names = play.names(one);
            auto const begs = names.find("SMSG_SPELL_GO");
            BOOST_TEST_REQUIRE(begs != std::string::npos, names);
            if (cast == id::litany)
            {
                BOOST_TEST(play.heard(one, Opcode::MSG_CHANNEL_UPDATE).size() == (one == 3 && version == Expansion::classic ? 0U : 1U));
                BOOST_TEST(!play.has(2, id::litany));
                continue;
            }
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_FAILED_OTHER).size() == 1U); // nothing fails a second time when it would have ended
            BOOST_TEST(names.find("SMSG_SPELL_FAILURE") < begs, names);
        }
        // The one of its beg: nothing else went.
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U);
    }
}

// The end of a duel for who lost it, to the last packet, in the order of the official servers; but for 1.12.1, whose client would have it kneel late, or twice:
// the gesture before the aura, and its own root behind its fields.
BOOST_DATA_TEST_CASE(who_loses_a_duel_kneels, each_version, version)
{
    Held play{version};
    auto const told_to = [&](Guid who) { // its fields too, once however many packets they take
        std::string out;
        for (auto const& one : play.told)
            if (one.session == 100 + who && one.opcode != Opcode::SMSG_TIME_SYNC_REQ && one.opcode != Opcode::SMSG_POWER_UPDATE)
                if (auto const name = one.opcode == Opcode::SMSG_UPDATE_OBJECT ? "fields" : client::to_string(one.opcode).substr(5); !out.ends_with(name))
                    out += (out.empty() ? "" : " ") + std::string{name};
        return out;
    };
    play.turn();
    play.told.clear();
    auto const blow = world::strike(play.map(2), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 100'000}});
    BOOST_TEST_REQUIRE(blow.lost_the_duel);
    play.turn();
    std::string const aura = version == Expansion::classic ? "UPDATE_AURA_DURATION SPELL_START CAST_RESULT"
                             : version == Expansion::tbc   ? "UPDATE_AURA_DURATION SET_EXTRA_AURA_INFO SPELL_START"
                                                           : "AURA_UPDATE SPELL_START";
    std::string const end = " SPELL_GO SPELLNONMELEEDAMAGELOG GAMEOBJECT_DESPAWN_ANIM DUEL_WINNER DESTROY_OBJECT fields";
    if (version == Expansion::classic)
        BOOST_TEST(told_to(2) == "DUEL_COMPLETE CANCEL_COMBAT ATTACKSTOP EMOTE " + aura + end + " FORCE_MOVE_ROOT");
    else
        BOOST_TEST(told_to(2) == "DUEL_COMPLETE CANCEL_COMBAT ATTACKSTOP FORCE_MOVE_ROOT " + aura + end);
    BOOST_TEST(told_to(3) == (version == Expansion::classic ? "ATTACKSTOP EMOTE SPELL_START" : version == Expansion::tbc ? "ATTACKSTOP SPELL_START" : "ATTACKSTOP AURA_UPDATE SPELL_START") + end);
    if (version == Expansion::classic)
    {
        auto const played = client::read_emote_played(play.heard(3, Opcode::SMSG_EMOTE).at(0)).value();
        BOOST_TEST((played.emote == 20U && played.unit == 2U));
    }
    BOOST_TEST(play.flags(2) == unit::stunned);
    play.obey(true);
    BOOST_TEST(told_to(3).ends_with("fields " + std::string{client::to_string(Opcode::MSG_MOVE_ROOT).substr(5)}), told_to(3));
}

BOOST_DATA_TEST_CASE(it_strikes_no_more, each_version, version)
{
    Held play{version};
    play.say(2, Opcode::CMSG_ATTACKSWING, client::write_attack_swing(1));
    auto const strikes = [&](std::chrono::milliseconds time) {
        play.told.clear();
        play.wait(time);
        return play.heard(3, Opcode::SMSG_ATTACKERSTATEUPDATE).size();
    };
    BOOST_TEST(strikes(4s) >= 1U);
    for (auto const control : {id::stun, id::pacifies, id::both})
    {
        play.lay(control, 2);
        BOOST_TEST(strikes(8s) == 0U, control);
        BOOST_TEST(world::is_attacking(play.map(2), play.entity(2)));
        play.take(control, 2);
        BOOST_TEST(strikes(4s) >= 1U, control);
    }
    for (auto const control : {id::roots, id::silence})
    {
        play.lay(control, 2);
        BOOST_TEST(strikes(4s) >= 1U, control);
        play.take(control, 2);
    }
}

BOOST_DATA_TEST_CASE(disarmed, each_version, version)
{
    Held play{version};
    auto& m = play.map(2);
    auto const who = play.entity(2);
    auto const before = *world::stats_of(m, who);
    auto const strength = play.field(2, Field::UNIT_FIELD_STAT0);
    BOOST_TEST_REQUIRE(before.attacks[stats::attack::main_hand].time_ms == 3500U);
    BOOST_TEST(before.parry.value > 0.0F);
    BOOST_TEST(int{world::disarmed_hands(m, who)} == 0);
    play.cast(2, id::parade);
    BOOST_TEST(play.refused(2) == -1);
    play.put(1, id::disarms, 2);
    play.cast(2, id::parade);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::equipped_item_class));
    BOOST_TEST(play.flags(2) == unit::disarmed);
    bool const wotlk = version == Expansion::wotlk;
    BOOST_TEST(int{world::disarmed_hands(m, who)} == (wotlk ? 5 : 1));
    auto const armed = world::armed(m, who);
    BOOST_TEST(!armed.hands[stats::attack::main_hand].held);
    BOOST_TEST(armed.hands[stats::attack::main_hand].written_ms == 2000U);
    BOOST_TEST(armed.hands[stats::attack::ranged].held == !wotlk);
    BOOST_TEST(armed.shield);
    auto const& now = *world::stats_of(m, who);
    BOOST_TEST(now.attacks[stats::attack::main_hand].time_ms == 2000U);
    BOOST_TEST(now.attacks[stats::attack::main_hand].max + 400 < before.attacks[stats::attack::main_hand].max);
    BOOST_TEST(now.parry.value == 0.0F);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == strength - 7); // what it knows of swords
    play.take(id::disarms, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST((*world::stats_of(m, who) == before));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == strength);
    BOOST_TEST(world::armed(m, who).hands[stats::attack::main_hand].held);
    if (!wotlk)
        return;
    play.lay(id::takes_shield, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_FLAGS_2) == 0x880U); // its power comes back, besides
    BOOST_TEST(!world::armed(m, who).shield);
    BOOST_TEST(world::armed(m, who).hands[stats::attack::main_hand].held);
}

// At level 60 half of them bear 1300.
BOOST_DATA_TEST_CASE(damage_breaks_the_roots, each_version, version)
{
    Held play{version};
    play.dice(2, {0.5F});
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1300U);
    play.burn(700);
    play.burn(500, id::renew, world::Hit::Kind::tick);
    play.burn(0, id::fireball, world::Hit::Kind::magic, 5000); // a shield took it
    BOOST_TEST(play.has(2, id::roots));
    BOOST_TEST(play.bears(id::roots) == 100U);
    play.told.clear();
    play.burn(100);
    BOOST_TEST(!play.has(2, id::roots));
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLBREAKLOG).empty()); // the official servers never named them there
    // From half to half as much again. Put again, it is whole.
    play.dice(2, {0, 0.999F});
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 650U);
    play.burn(600);
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1949U);
    // Not by a stun, nor by a silence, that listen to nothing.
    play.take(id::roots, 2);
    play.lay(id::stun, 2);
    BOOST_TEST(play.bears(id::stun) == 0U);
    play.burn(20'000);
    BOOST_TEST(play.has(2, id::stun));
    play.take(id::stun, 2);
    // The rule: at the first blow.
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::combat_break_damage, 0));
    play.world->set_rules(other);
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1U);
    BOOST_TEST(play.burn(1).landed);
    BOOST_TEST(!play.has(2, id::roots));
    // Without chance, whatever the dice say.
    other = {};
    BOOST_TEST(other.set(rules::Rule::combat_break_spread, 0));
    play.world->set_rules(other);
    play.dice(2, {0.999F});
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1300U);
}

// What comes with them does not break them.
BOOST_DATA_TEST_CASE(its_own_blow_is_not_counted, each_version, version)
{
    Held play{version};
    play.dice(2, {});
    play.put(1, id::slow_roots, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) < 90'000U);
    BOOST_TEST_REQUIRE(play.has(2, id::slow_roots));
    BOOST_TEST(play.bears(id::slow_roots) == 1949U);
    play.burn(1500, id::slow_roots, world::Hit::Kind::tick);
    BOOST_TEST(play.bears(id::slow_roots) == 1949U);
}

// Whoever changes its mind about leaving is still held by the rest, and the reverse.
BOOST_DATA_TEST_CASE(with_a_logout, each_version, version)
{
    Held play{version};
    // 3 fights nobody: it may leave.
    play.world->set_account(3, {.account = 43, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    auto const told = [&](Opcode opcode) { return play.heard(3, opcode).size(); };
    play.lay(id::stun, 3);
    play.say(3, Opcode::CMSG_LOGOUT_REQUEST);
    play.say(3, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_TEST(told(Opcode::SMSG_LOGOUT_CANCEL_ACK) == 1U);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_ROOT) == 1U);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 0U);
    BOOST_TEST(play.flags(3) == unit::stunned);
    play.say(3, Opcode::CMSG_LOGOUT_REQUEST);
    play.take(id::stun, 3);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 0U);
    BOOST_TEST(play.flags(3) == unit::stunned);
    play.say(3, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 1U);
    BOOST_TEST(play.flags(3) == 0U);
}

BOOST_DATA_TEST_CASE(to_die_stunned, each_version, version)
{
    Held play{version};
    play.lay(id::stun, 2);
    play.type(1, ".die Playerc");
    play.turn();
    BOOST_TEST(!play.has(2, id::stun));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.unroots() == 0U);
    BOOST_TEST(play.flags(2) == unit::stunned); // it cannot act
    play.type(1, ".revive Playerc");
    play.turn();
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.flags(2) == 0U);
}

// Its client forgot that it was rooted: it is told again where it comes.
BOOST_DATA_TEST_CASE(it_goes_with_it, each_version, version)
{
    Held play{version};
    play.lay(id::stun, 2);
    play.told.clear();
    play.type(2, ".go 0 0 50 1");
    play.turn();
    BOOST_TEST(play.unroots() == 0U);
    play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST_REQUIRE(play.has(2, id::stun));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.flags(2) == unit::stunned);
    play.take(id::stun, 2);
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.flags(2) == 0U);
    // Out of the game, and in again.
    play.lay(id::roots, 2);
    auto who = play.state(2);
    play.world->remove(2);
    play.told.clear();
    play.enter(std::move(who));
    play.turn();
    BOOST_TEST_REQUIRE(play.has(2, id::roots));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.bears(id::roots) != 0U);
}

BOOST_DATA_TEST_CASE(less_and_less, each_version, version)
{
    Held play{version};
    auto const lasts = [&] {
        auto const& all = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
        auto const at = std::ranges::find(all, id::short_stun, &world::Aura::spell);
        return at == all.end() ? 0ms : *at->lasts;
    };
    for (auto const time : {8000ms, 4000ms, 2000ms})
    {
        play.put(1, id::short_stun, 2);
        BOOST_TEST((lasts() == time));
        play.wait(time);
        BOOST_TEST(play.flags(2) == 0U);
    }
    play.told.clear();
    play.put(1, id::short_stun, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 0U);
    auto const go = client::read_spell_go(play.heard(3, Opcode::SMSG_SPELL_GO).back()).value();
    BOOST_TEST_REQUIRE(go.misses.size() == 1U);
    BOOST_TEST((go.misses[0].why == client::Miss::immune));
}

// One that falls obeys when it lands. One that stands and says nothing is held all the same.
BOOST_DATA_TEST_CASE(in_the_air, each_version, version)
{
    Held play{version};
    play.look(2, 1, home_x + 3, f::falling, Opcode::MSG_MOVE_JUMP);
    play.lay(id::stun, 2);
    play.wait(7s);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_ROOT).empty());
    play.look(2, 1, home_x + 5, 0, Opcode::MSG_MOVE_FALL_LAND);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 5);
    play.wait(3100ms);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_ROOT).size() == 1U);
    play.look(2, 1, home_x + 9);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 5);
}

// The clients' own spells, when CM_REAL_CLIENT_DATA says where they are.
BOOST_DATA_TEST_CASE(those_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    Play play{version};
    play.shared_tables = tables;
    play.open();
    play.enter(1, warrior, {}, 60);
    play.say(1, Opcode::CMSG_COMPLETE_CINEMATIC); // that roots it too
    play.turn();
    struct Line
    {
        std::uint32_t spell = 0;
        std::uint32_t flags = 0;
        bool rooted = false;
        bool breaks = false; // by a total of damage
        bool frozen = false;
    };
    for (auto const& one : {
             Line{853, unit::stunned, true},              // Hammer of Justice
             Line{408, unit::stunned, true},              // Kidney Shot
             Line{1833, unit::stunned, true},             // Cheap Shot
             Line{1776, unit::stunned, true},             // Gouge: its flag ends it, at the first blow
             Line{339, 0, true, true},                    // Entangling Roots
             Line{122, 0, true, true, true},              // Frost Nova
             Line{15487, unit::silenced},                 // Silence
             Line{676, unit::disarmed},                   // Disarm
             Line{1022, unit::pacified},                  // Blessing of Protection
             Line{19306, 0, true},                        // Counterattack
         })
    {
        auto const& m = play.map(1);
        auto const who = play.entity(1);
        auto const* const spell = world::spell_of(m, one.spell);
        BOOST_TEST_REQUIRE(spell != nullptr, one.spell);
        play.told.clear();
        world::put_by_itself(play.map(1), who, one.spell);
        world::settle(play.map(1), who);
        BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & unit::all) == one.flags, spell->name);
        BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_ROOT).size() == (one.rooted ? 1U : 0U), spell->name);
        BOOST_TEST((world::damage_it_bears(play.map(1), who, *spell) != 0) == one.breaks, spell->name);
        BOOST_TEST(((play.field(1, Field::UNIT_FIELD_AURASTATE) & 8U) != 0) == one.frozen, spell->name);
        world::remove_auras_of(play.map(1), who, one.spell);
        world::settle(play.map(1), who);
        BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & unit::all) == 0U, spell->name);
        BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == (one.rooted ? 1U : 0U), spell->name);
    }
}

BOOST_AUTO_TEST_SUITE_END()
