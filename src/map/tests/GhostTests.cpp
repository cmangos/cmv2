// SPDX-License-Identifier: MIT
// To be a ghost: its corpse, whom it sees, how it lives again by it; and anything, in any order.
#include "DeathPlay.h"

#include <map>
#include <random>
#include <set>

#include <tuple>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

BOOST_AUTO_TEST_SUITE(ghosts)

BOOST_DATA_TEST_CASE(it_is_released, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {}, 30, home_x + 5);
    play.enter(3, priest, {}, 30, yard_x + 5);
    play.type(1, ".die");
    play.turn();
    play.told.clear();
    play.release(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.x(1) == yard_x);
    BOOST_TEST(play.health(1) == 1U);
    BOOST_TEST((play.field(1, Field::PLAYER_FLAGS) & 0x10U) != 0U);
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_1) >> (version == Expansion::classic ? 24U : 16U)) == 1U);
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & 0x40000U) == 0U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_PRE_RESURRECT).size() == (version == Expansion::wotlk ? 1U : 0U));
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_RUN_SPEED_CHANGE).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_MOVE_WATER_WALK).size() == 1U);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::ghost));
    // The living see its corpse where it was, and no ghost.
    BOOST_TEST(play.sights(2) == (Texts{"+corpse 501"}), one_after_the_other); // that fades: below
    BOOST_TEST(play.sights(3) == Texts{}, one_after_the_other);
    // It sees its corpse only when it is near.
    BOOST_TEST(play.sights(1) == (Texts{"-2"}), one_after_the_other);
    // Where is it? Told to a ghost alone.
    play.say(1, Opcode::MSG_CORPSE_QUERY);
    play.say(2, Opcode::MSG_CORPSE_QUERY);
    BOOST_TEST(client::read_corpse_place(play.heard(1, Opcode::MSG_CORPSE_QUERY).at(0)).value().value().x == home_x);
    BOOST_TEST(!client::read_corpse_place(play.heard(2, Opcode::MSG_CORPSE_QUERY).at(0)).value());
    // Asked again, as its client does at each arrival: nothing.
    play.told.clear();
    play.release(1);
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK).empty());
    BOOST_TEST(play.x(1) == yard_x);
    // Nothing comes back to a ghost, and nobody can heal it.
    play.wait(5s);
    BOOST_TEST(play.health(1) == 1U);
    BOOST_TEST(world::give_health(play.map(1), play.entity(1), 50) == 0);
    BOOST_TEST((play.world->afar(1)->stats.status & link::msg::member_status::ghost) != 0);
    BOOST_TEST((play.world->afar(1)->stats.status & link::msg::member_status::dead) == 0);
}

BOOST_DATA_TEST_CASE(what_its_corpse_looks_like, each_version, version)
{
    Deaths play{version};
    auto who = Play::character(1, priest, {}, 30);
    who.identity.race = 3;
    who.identity.gender = 1;
    who.identity.appearance = {.skin = 4, .face = 5, .hair_style = 6, .hair_colour = 7, .facial_hair = 8};
    who.rows.character_outfit.push_back({.equip_slot = 4, .display_id = 0x1234, .inventory_type = 5, .enchant_visual = 0});
    play.enter(who);
    play.world->set_guild(1, 77, 2);
    play.enter(2, priest, {}, 30, home_x + 5);
    play.type(1, ".die");
    play.turn();
    play.told.clear();
    play.release(1);
    std::optional<client::CreatedObject> corpse;
    for (auto const& update : play.heard(2, Opcode::SMSG_UPDATE_OBJECT))
        if (auto const blocks = client::read_update_blocks(update))
            for (auto const& one : blocks->created)
                if (one.guid == Deaths::body(501))
                    corpse = one;
    BOOST_TEST_REQUIRE(corpse.has_value());
    BOOST_TEST(corpse->type_id == 7);
    BOOST_TEST(corpse->movement.x == home_x);
    BOOST_TEST(corpse->movement.z == home_z);
    auto const value = [&](Field field, std::size_t offset = 0) {
        auto const at = client::slot(field)->position + offset;
        return at < corpse->values.size() ? corpse->values[at] : 0U;
    };
    BOOST_TEST(value(Field::OBJECT_FIELD_TYPE) == 0x81U);
    BOOST_TEST(value(Field::OBJECT_FIELD_GUID) == 501U);
    BOOST_TEST(value(Field::OBJECT_FIELD_GUID, 1) == 0xF1000000U);
    BOOST_TEST(value(Field::CORPSE_FIELD_OWNER) == 1U);
    BOOST_TEST(value(Field::CORPSE_FIELD_DISPLAY_ID) == play.field(1, Field::UNIT_FIELD_NATIVEDISPLAYID));
    BOOST_TEST(value(Field::CORPSE_FIELD_ITEM, 4) == 0x05001234U);
    BOOST_TEST(value(Field::CORPSE_FIELD_BYTES_1) == 0x04010300U);
    BOOST_TEST(value(Field::CORPSE_FIELD_BYTES_2) == 0x08070605U);
    BOOST_TEST(value(Field::CORPSE_FIELD_GUILD) == 77U);
    BOOST_TEST(value(Field::CORPSE_FIELD_FLAGS) == 0U);
}

BOOST_AUTO_TEST_CASE(a_corpse_waits_for_its_number)
{
    Deaths play{Expansion::tbc, Play::With::everything, false};
    play.enter(1, priest, {}, 30);
    BOOST_TEST(play.world->corpse_numbers_left() == 0U);
    play.die_and_release(1);
    BOOST_TEST((play.life(1) == Life::dead));
    play.wait(3s);
    BOOST_TEST((play.life(1) == Life::dead));
    play.world->give_corpse_numbers(7, 8);
    BOOST_TEST(play.world->corpse_numbers_left() == 2U);
    play.wait(2s);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.state(1).rows.character_corpse.value().corpse_id == 7);
    BOOST_TEST(play.world->corpse_numbers_left() == 1U);
}

BOOST_DATA_TEST_CASE(it_takes_its_corpse_back, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {}, 30, home_x + 5);
    play.reclaim(1); // it lives: nothing
    play.type(1, ".die");
    play.turn();
    play.reclaim(1); // dead, no ghost yet: nothing
    BOOST_TEST((play.life(1) == Life::dead));
    play.release(1);
    play.wait(1100ms); // who saw it die does no more
    play.reclaim(1, Deaths::body(501));
    BOOST_TEST((play.life(1) == Life::ghost)); // too far
    play.go(1, home_x + 41);
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    play.type(1, std::format(".go {} {} {}", home_x + 39, home_y, home_z));
    play.reclaim(1); // its client is not there yet
    BOOST_TEST((play.life(1) == Life::ghost));
    play.land(1);
    play.turn();
    play.told.clear();
    play.reclaim(1); // it may not see it: no name
    play.turn();
    BOOST_TEST((play.life(1) == Life::alive));
    BOOST_TEST(play.x(1) == home_x + 39);
    BOOST_TEST(play.health(1) == play.field(1, Field::UNIT_FIELD_MAXHEALTH) / 2);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == play.field(1, Field::UNIT_FIELD_MAXPOWER1) / 2);
    BOOST_TEST((play.field(1, Field::PLAYER_FLAGS) & 0x10U) == 0U);
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_1) >> 16U) == 0U);
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::ghost));
    BOOST_TEST(play.heard(1, Opcode::SMSG_MOVE_LAND_WALK).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_RUN_SPEED_CHANGE).size() == 1U);
    if (version != Expansion::classic)
        BOOST_TEST(play.heard(1, Opcode::SMSG_DEATH_RELEASE_LOC).at(0) == client::write_release_place({}), one_after_the_other);
    BOOST_TEST(play.sights(2) == Texts{"+1"}, one_after_the_other);
    BOOST_TEST(!play.state(1).rows.character_corpse);
    // Its bones stay for an hour.
    BOOST_TEST(value_of(play.update_with(2, Deaths::body(501), Field::CORPSE_FIELD_FLAGS).value(), Field::CORPSE_FIELD_FLAGS) == 1U);
    play.now += 59min;
    play.turn();
    BOOST_TEST((play.map(1).find(Deaths::body(501)) != entt::null));
    play.told.clear();
    play.now += 2min;
    play.turn();
    BOOST_TEST(play.sights(2) == Texts{"xcorpse 501"}, one_after_the_other);
}

// None the first time; more each time that follows soon; forgotten with time.
BOOST_DATA_TEST_CASE(the_delay_of_its_corpse, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    for (int i = 0; i < 7; ++i)
    {
        play.type(1, ".die");
        play.type(1, ".revive");
    }
    BOOST_TEST(play.delays(1) == (std::vector<std::uint32_t>{30'000, 60'000, 90'000, 120'000, 120'000, 120'000}), one_after_the_other);
    play.told.clear();
    play.now += 400s; // two are forgotten, and nearly a third
    play.die_and_release(1);
    BOOST_TEST(play.delays(1) == std::vector<std::uint32_t>{90'000}, one_after_the_other);
    play.go(1, home_x + 1);
    play.now += 85s;
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    play.now += 5s;
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::alive));
    play.told.clear();
    play.now += 1h;
    play.type(1, ".die");
    BOOST_TEST(play.delays(1).empty());
}

BOOST_DATA_TEST_CASE(the_delays_of_another_server, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    auto const die_so_often = [&play](int times) {
        play.told.clear();
        for (int i = 0; i < times; ++i)
        {
            play.type(1, ".die");
            play.type(1, ".revive");
        }
        return play.delays(1);
    };
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::death_delay_step, 2.5));
    BOOST_TEST(other.set(rules::Rule::death_delay_count, 2));
    BOOST_TEST(other.set(rules::Rule::death_delay_forget, 10));
    play.world->set_rules(other);
    BOOST_TEST(die_so_often(4) == (std::vector<std::uint32_t>{2'500, 5'000, 5'000}), one_after_the_other);
    play.now += 15s; // one is forgotten
    BOOST_TEST(die_so_often(1) == std::vector<std::uint32_t>{5'000}, one_after_the_other);
    play.now += 25s; // two
    BOOST_TEST(die_so_often(1) == std::vector<std::uint32_t>{2'500}, one_after_the_other);
    // Who comes back as a ghost waits the longest of this server.
    play.die_and_release(1);
    auto const kept = play.state(1);
    play.again();
    play.world->set_rules(other);
    play.told.clear();
    play.enter(kept);
    play.turn();
    BOOST_TEST_REQUIRE(!play.delays(1).empty());
    BOOST_TEST(play.delays(1).back() <= 5'000U);
    play.type(1, ".revive");
    // Nobody ever waits.
    BOOST_TEST(other.set(rules::Rule::death_delay_count, 0));
    play.world->set_rules(other);
    BOOST_TEST(die_so_often(3).empty());
}

// The bones of a server that keeps them a minute; and a ghost that sees the living from farther, at once, without a step.
BOOST_DATA_TEST_CASE(what_it_has_with_its_corpse_on_another_server, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    auto const health = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    auto const mana = play.field(1, Field::UNIT_FIELD_MAXPOWER1);
    for (auto const& [part, its_health, its_mana] : {std::tuple{1.0, health, mana}, std::tuple{0.0, 1U, 0U}, std::tuple{0.5, health / 2, mana / 2}})
    {
        play.die_and_release(1);
        rules::Rules other; // while it is a ghost
        BOOST_TEST((other.set(rules::Rule::death_corpse_part, part) && other.set(rules::Rule::death_delay_count, 0)));
        play.world->set_rules(other);
        play.go(1, home_x + 10);
        play.reclaim(1);
        BOOST_TEST_REQUIRE((play.life(1) == Life::alive));
        BOOST_TEST(play.health(1) == its_health);
        BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == its_mana);
        play.go(1, home_x);
    }
    // A rogue, its energy.
    play.enter(2, 4, {}, 30);
    play.die_and_release(2);
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::death_corpse_part, 0.75));
    play.world->set_rules(other);
    play.go(2, home_x + 10);
    play.reclaim(2);
    BOOST_TEST_REQUIRE((play.life(2) == Life::alive));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER4) == 75U);
}

BOOST_DATA_TEST_CASE(the_ghosts_of_another_server, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {}, 30, home_x + 70);
    play.die_and_release(1);
    play.go(1, home_x + 60);
    BOOST_TEST(!play.sees(1, 2));
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::death_living_distance, 80));
    BOOST_TEST(other.set(rules::Rule::death_bones_time, 60));
    play.world->set_rules(other);
    play.turn();
    BOOST_TEST((play.sees(1, 2) && !play.sees(2, 1)));
    play.go(1, home_x + 10);
    play.reclaim(1);
    BOOST_TEST_REQUIRE((play.life(1) == Life::alive));
    play.now += 59s;
    play.turn();
    BOOST_TEST((play.map(1).find(Deaths::body(501)) != entt::null));
    play.now += 2s;
    play.turn();
    BOOST_TEST((play.map(1).find(Deaths::body(501)) == entt::null));
}

BOOST_DATA_TEST_CASE(who_sees_a_ghost, each_version, version)
{
    constexpr std::uint8_t human = 1;
    constexpr std::uint8_t orc = 2;
    Deaths play{version};
    play.enter(Deaths::of_side(1, human));
    play.enter(Deaths::of_side(2, human));
    play.enter(Deaths::of_side(3, orc));
    play.enter(Deaths::of_side(4, human, {}, yard_x + 60));
    play.enter(Deaths::of_side(5, human, {}, home_x + 48));
    for (Guid const guid : {1U, 2U, 3U})
        play.die_and_release(guid);
    play.turn();
    auto const sees = [&play](Guid who, std::uint64_t what) { return play.sees(who, what); };
    BOOST_TEST((sees(1, 2) && sees(2, 1)));
    BOOST_TEST((sees(1, 3) && sees(3, 1))); // of the other side too
    BOOST_TEST((!sees(4, 1) && !sees(4, 3))); // it lives
    BOOST_TEST(!sees(1, 4));                  // near it, but far from its corpse
    // By its corpse it sees the living, and all the corpses.
    play.go(1, home_x + 60);
    BOOST_TEST(!sees(1, 5));
    BOOST_TEST(sees(1, Deaths::body(501)));
    play.go(1, home_x + 39);
    BOOST_TEST((sees(1, 5) && !sees(5, 1)));
    play.go(5, home_x + 90); // not near the corpse itself
    BOOST_TEST((sees(1, 5) && !sees(5, 1)));
    play.go(5, home_x + 48);
    for (std::uint32_t const number : {501U, 502U, 503U})
        BOOST_TEST((sees(1, Deaths::body(number)) && sees(5, Deaths::body(number))));
    BOOST_TEST(play.map(1).registry().get<world::Seen>(play.map(1).find(Deaths::body(501))).by.size() == 2U);
    // It lives again: as before.
    play.type(1, ".revive");
    play.turn();
    BOOST_TEST((sees(1, 5) && sees(5, 1) && !sees(1, 2) && !sees(1, 3)));
}

// Alive again it walks on water no more: its client falls, from no height, and says it. As a heartbeat, the clients of the others would
// play that fall with the speed of its last jump: it hops.
BOOST_DATA_TEST_CASE(it_does_not_hop_when_it_lives_again, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {}, 30, home_x + 5);
    play.type(1, ".die");
    play.turn();
    play.type(1, ".revive");
    play.turn();
    play.told.clear();
    client::MoveOrderAck said{.guid = 1, .counter = 9, .movement = client::MovementInfo{}};
    auto& at = *said.movement;
    at.flags = f::falling;
    at.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(play.now.time_since_epoch()).count());
    at.x = home_x;
    at.y = home_y;
    at.z = home_z;
    auto body = client::write_move_order_ack(said);
    body.insert(body.end(), 4, std::uint8_t{0}); // no more
    play.say(1, Opcode::CMSG_MOVE_WATER_WALK_ACK, body);
    play.wait(200ms);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_WATER_WALK).size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_HEARTBEAT).empty());
}

// Who saw it die is told that it is a ghost, that stands, before it loses it: else its client would show it getting up when it comes back.
BOOST_DATA_TEST_CASE(a_ghost_fades_for_who_saw_it_die, each_version * boost::unit_test::data::make({60.0F, 400.0F}), version, distance)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30, yard_x + distance);
    play.enter(2, priest, {}, 30, yard_x + distance + 10); // it does not see the graveyard, the second time
    play.type(1, ".die");
    play.turn();
    BOOST_TEST(value_of(*play.update_with(2, 1, Field::UNIT_FIELD_HEALTH), Field::UNIT_FIELD_HEALTH) == 0U);
    play.told.clear();
    play.release(1);
    play.enter(3, priest, {}, 30, yard_x + distance + 20);
    play.turn();
    BOOST_TEST(play.sights(2) == (Texts{"+3", "+corpse 501"}), one_after_the_other);
    auto const told = play.update_with(2, 1, Field::UNIT_FIELD_HEALTH);
    BOOST_TEST_REQUIRE(told.has_value());
    BOOST_TEST(value_of(*told, Field::UNIT_FIELD_HEALTH) == 1U);
    BOOST_TEST((value_of(*told, Field::PLAYER_FLAGS) & 0x10U) != 0U);
    BOOST_TEST(!play.sees(3, 1)); // it did not see it die
    play.told.clear();
    play.wait(1200ms);
    BOOST_TEST(play.sights(2) == (Texts{"-1"}), one_after_the_other);
    play.told.clear();
    play.go(1, yard_x + distance);
    play.type(1, ".revive");
    play.turn();
    BOOST_TEST(std::ranges::contains(play.sights(2), "+1"));
}

// Those of its group see it, wherever it is, and it sees them; it lives again before their eyes.
BOOST_DATA_TEST_CASE(those_of_a_group_see_its_ghosts, each_version, version)
{
    Deaths play{version};
    for (Guid const guid : {1U, 2U, 3U})
        play.enter(guid, priest, {}, 30, yard_x + 50 + static_cast<float>(guid) * 10);
    play.turn();
    play.world->set_group(1, 9, 0, true);
    play.world->set_group(2, 9, 1, false); // of another party of the raid
    play.world->set_group(3, 8, 0, false); // of another
    play.die_and_release(1);
    play.go(1, yard_x + 10); // far from its corpse
    play.wait(3s);
    BOOST_TEST((play.sees(2, 1) && play.sees(1, 2)));
    BOOST_TEST((!play.sees(3, 1) && !play.sees(1, 3)));
    play.told.clear();
    play.type(1, ".revive");
    play.turn();
    BOOST_TEST(!std::ranges::contains(play.sights(2), "+1")); // changed, not made again
    BOOST_TEST(value_of(*play.update_with(2, 1, Field::UNIT_FIELD_HEALTH), Field::UNIT_FIELD_HEALTH) > 1U);
    BOOST_TEST(std::ranges::contains(play.sights(3), "+1"));
    // It leaves the group while it is a ghost, and comes into the other.
    play.die_and_release(1);
    play.wait(3s);
    BOOST_TEST(play.sees(2, 1));
    play.world->set_group(1, 0, 0, false);
    play.turn();
    BOOST_TEST((!play.sees(2, 1) && !play.sees(3, 1)));
    play.world->set_group(1, 8, 0, false);
    play.turn();
    BOOST_TEST((!play.sees(2, 1) && play.sees(3, 1) && play.sees(1, 3)));
}

BOOST_DATA_TEST_CASE(a_night_elf_is_a_wisp, each_version, version)
{
    Deaths play{version};
    play.enter(Deaths::of_side(1, 4));
    auto const before = play.field(1, Field::UNIT_FIELD_DISPLAYID);
    play.die_and_release(1);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_DISPLAYID) == 10045U);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::wisp));
    play.type(1, ".revive");
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_DISPLAYID) == before);
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::wisp));
}

// A map without anybody ends; the corpse is found there again.
BOOST_DATA_TEST_CASE(its_map_ends_and_comes_back, each_version, version)
{
    Deaths play{version};
    auto const& shared = world::shared_of(*play.world);
    play.enter(1, priest, {}, 30);
    play.die_and_release(1);
    play.type(1, ".go 100 200 30 1");
    play.turn();
    BOOST_TEST(shared.maps.empty()); // its corpse does not hold it
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(shared.maps.size() == 1U);
    play.enter(2, priest, {}, 30);
    play.turn();
    BOOST_TEST(play.sights(2) == Texts{"+corpse 501"}, one_after_the_other);
    // Its player goes out of the world, from where it is: nobody could bring it back.
    play.told.clear();
    auto const kept = play.state(1);
    play.world->remove(1);
    play.turn();
    BOOST_TEST(play.sights(2) == Texts{"xcorpse 501"}, one_after_the_other);
    BOOST_TEST(shared.bodies.lying.empty());
    // It comes back: its corpse too, and both are where they were.
    play.told.clear();
    play.enter(kept);
    play.turn();
    BOOST_TEST(play.sights(2) == Texts{"+corpse 501"}, one_after_the_other);
    BOOST_TEST((play.life(1) == Life::ghost));
}

BOOST_DATA_TEST_CASE(it_is_kept, each_version, version)
{
    Deaths play{version};
    play.enter(Deaths::of_side(1, 4)); // a night elf: two spells make its ghost
    play.die_and_release(1);
    play.turn(3);
    auto const kept = play.state(1);
    BOOST_TEST(kept.progress.health == 1);
    auto const& body = kept.rows.character_corpse.value();
    BOOST_TEST(body.corpse_id == 501);
    BOOST_TEST(body.map_id == 0);
    BOOST_TEST(static_cast<float>(body.pos_x) == home_x);
    BOOST_TEST(body.created_at > 1'700'000'000'000);
    play.told.clear();
    play.again();
    play.enter(kept);
    play.turn();
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.x(1) == yard_x);
    BOOST_TEST(play.health(1) == 1U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_DISPLAYID) == 10045U);
    auto const& auras = play.map(1).registry().get<world::Auras>(play.entity(1)).all;
    BOOST_TEST(std::ranges::count(auras, id::ghost, &world::Aura::spell) == 1);
    BOOST_TEST((play.map(1).find(Deaths::body(501)) != entt::null));
    // The longest wait: how often it died is not known.
    BOOST_TEST_REQUIRE(play.delays(1).size() == 1U);
    BOOST_TEST((play.delays(1).at(0) > 100'000U && play.delays(1).at(0) <= 120'000U));
    play.go(1, home_x);
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    play.wait(121s);
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::alive));
    auto const alive = play.state(1);
    BOOST_TEST(!alive.rows.character_corpse);
    play.again();
    play.enter(alive);
    BOOST_TEST((play.life(1) == Life::alive));
    // An older corpse can be taken back at once.
    auto old = kept;
    old.rows.character_corpse->created_at -= 3'600'000;
    play.again();
    play.told.clear();
    play.enter(old);
    BOOST_TEST(play.delays(1) == std::vector<std::uint32_t>{0}, one_after_the_other);
}

// Anything, in any order: nobody is told twice of the same, a ghost has one corpse on its map, and who lives has none.
BOOST_DATA_TEST_CASE(whatever_happens, each_version, version)
{
    std::mt19937 random{42};
    auto const up_to = [&](unsigned most) { return static_cast<unsigned>(random() % most); };
    Deaths play{version};
    play.world->give_corpse_numbers(1000, 100'000);
    std::map<Guid, std::set<std::uint64_t>> seen;
    constexpr Guid players = 5;
    for (Guid guid = 1; guid <= players; ++guid)
        play.enter(Deaths::of_side(guid, guid % 2 == 0 ? 2 : 1, {id::resurrection, id::fortitude}, home_x + static_cast<float>(guid) * 20));
    std::map<Guid, Character> away;
    std::set<Life> met;
    int bones = 0;
    for (int i = 0; i < 6000; ++i)
    {
        Guid const guid = 1 + up_to(players);
        if (auto const at = away.find(guid); at != away.end())
        {
            play.enter(at->second);
            away.erase(at);
            continue;
        }
        switch (up_to(12))
        {
        case 0:
        case 1: play.type(guid, ".die"); break;
        case 2: play.say(guid, Opcode::CMSG_REPOP_REQUEST); break;
        case 3: play.type(guid, std::format(".go {} {} {} {}", home_x + static_cast<float>(up_to(20) * 15), home_y, home_z, up_to(2))); break;
        case 4: play.type(guid, std::format(".go {} {} {}", home_x + static_cast<float>(up_to(20) * 15), home_y, home_z)); break;
        case 5: play.say(guid, Opcode::MSG_MOVE_WORLDPORT_ACK); break;
        case 6: play.land(guid); break;
        case 7: play.reclaim(guid); break;
        case 8: play.type(guid, ".revive"); break;
        case 9:
        {
            auto const other = 1 + up_to(players);
            auto const row = away.contains(other) ? std::nullopt : play.state(other).rows.character_corpse;
            play.raise(guid, row ? Deaths::body(static_cast<std::uint32_t>(row->corpse_id)) : other);
            play.answer(guid, 1 + up_to(players), true);
            break;
        }
        case 10: play.fall(guid, static_cast<float>(up_to(60))); break;
        default:
            if (up_to(3) == 0)
            {
                away.emplace(guid, play.state(guid));
                play.world->remove(guid);
                seen[guid].clear();
                std::erase_if(play.told, [&](auto const& one) { return one.session == guid + 100; }); // the others keep theirs
                play.turn();
            }
        }
        play.now += std::chrono::seconds{up_to(20)};
        play.turn();
        for (auto const& one : play.told)
        {
            auto const to = static_cast<Guid>(one.session - 100);
            if (one.opcode == Opcode::SMSG_NEW_WORLD)
                seen[to].clear();
            if (one.opcode == Opcode::SMSG_DESTROY_OBJECT)
                BOOST_REQUIRE_MESSAGE(seen[to].erase(destroyed(one.body)) == 1, "step " << i << ": " << to << " loses who it does not know");
            if (one.opcode != Opcode::SMSG_UPDATE_OBJECT || client::read_values_update(one.body))
                continue;
            auto const blocks = client::read_update_blocks(one.body);
            BOOST_REQUIRE_MESSAGE(blocks.has_value(), (blocks.has_value() ? std::string{} : blocks.error()));
            for (auto const gone : blocks->out_of_range)
                BOOST_REQUIRE_MESSAGE(seen[to].erase(gone) == 1, "step " << i << ": " << to << " loses " << gone);
            for (auto const& made : blocks->created)
                if (made.guid == to)
                    seen[to].clear();
                else
                    BOOST_REQUIRE_MESSAGE(seen[to].insert(made.guid).second, "step " << i << ": " << to << " is told twice of " << made.guid);
        }
        play.told.clear();
        for (Guid one = 1; one <= players; ++one)
        {
            if (away.contains(one))
                continue;
            auto const now = play.state(one);
            auto const life = play.life(one);
            met.insert(life);
            BOOST_REQUIRE(now.rows.character_corpse.has_value() == (life == Life::ghost));
            BOOST_REQUIRE((now.progress.health == 0) == (life == Life::dead));
            if (life != Life::ghost)
                continue;
            BOOST_REQUIRE(now.progress.health == 1);
            auto const& shared = world::shared_of(*play.world);
            auto const at = shared.maps.find({.map = static_cast<std::uint32_t>(now.rows.character_corpse->map_id), .copy = 0});
            if (at == shared.maps.end())
                continue;
            auto const body = at->second->find(Deaths::body(static_cast<std::uint32_t>(now.rows.character_corpse->corpse_id)));
            BOOST_REQUIRE(body != entt::null);
            BOOST_REQUIRE(at->second->registry().get<world::Corpse>(body).owner == one);
            for (auto&& [entity, corpse] : at->second->registry().view<world::Corpse>().each())
                bones += corpse.bones ? 1 : 0;
        }
    }
    BOOST_TEST(met.size() == 3U);
    BOOST_TEST(bones > 0);
}

BOOST_AUTO_TEST_SUITE_END()
