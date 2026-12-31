// SPDX-License-Identifier: MIT
// A duel: asked for, accepted, counted, left, given up, called off.
#include "game/client/packets/Duels.h"
#include "game/client/packets/Objects.h"
#include "map/tests/DuelPlay.h"
#include "map/world/Duels.h"
#include "map/world/Objects.h"
#include "map/world/Sight.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

BOOST_AUTO_TEST_SUITE(duels)

BOOST_DATA_TEST_CASE(it_is_asked_for_with_a_flag_between_them, each_version, version)
{
    Two play{version};
    play.ask();
    auto const flag = play.flag();
    BOOST_TEST(flag >> 24U == 0xF110ULL << 24U | 21680U);
    BOOST_TEST(play.flag(2) == flag);
    for (Guid const one : {1, 2})
    {
        auto const asked = play.heard(one, Opcode::SMSG_DUEL_REQUESTED);
        BOOST_TEST_REQUIRE(asked.size() == 1U);
        BOOST_TEST((asked[0] == client::write_duel_requested(flag, 1)));
    }
    BOOST_TEST(play.heard(3, Opcode::SMSG_DUEL_REQUESTED).empty());
    // All three see it, half way, of the faction of who asked and a level above.
    for (Guid const one : {1, 2, 3})
        BOOST_TEST(world::contains(play.map(one).registry().get<world::Sight>(play.entity(one)).seen, flag));
    auto const& m = play.map(1);
    auto const object = m.find(flag);
    BOOST_TEST(m.place(object).x == home_x + 5);
    BOOST_TEST(m.get(object, Field::GAMEOBJECT_LEVEL) == play.field(1, Field::UNIT_FIELD_LEVEL) + 1);
    BOOST_TEST(m.get(object, Field::GAMEOBJECT_FACTION) == play.field(1, Field::UNIT_FIELD_FACTIONTEMPLATE));
    BOOST_TEST(!play.fighting());
    // Its name, asked by its client; that of another is not known.
    play.say(2, Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = 21680, .guid = flag}));
    play.say(2, Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = 5, .guid = 6}));
    auto const answers = play.heard(2, Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE);
    BOOST_TEST_REQUIRE(answers.size() == 2U);
    BOOST_TEST(client::read_object_query_response(answers[0]).value().name == "Duel Flag");
    BOOST_TEST(!client::read_object_query_response(answers[1]).value().known);
}

BOOST_DATA_TEST_CASE(three_seconds_then_they_fight, each_version, version)
{
    Two play{version};
    play.ask();
    play.answer(1, Opcode::CMSG_DUEL_ACCEPTED, play.flag()); // its client says so by itself
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_COUNTDOWN).empty());
    play.answer(2, Opcode::CMSG_DUEL_ACCEPTED, 77); // another's
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_COUNTDOWN).empty());
    play.answer(2, Opcode::CMSG_DUEL_ACCEPTED, play.flag());
    play.answer(2, Opcode::CMSG_DUEL_ACCEPTED, play.flag()); // once
    for (Guid const one : {1, 2})
    {
        auto const count = play.heard(one, Opcode::SMSG_DUEL_COUNTDOWN);
        BOOST_TEST_REQUIRE(count.size() == 1U);
        BOOST_TEST((count[0] == client::write_duel_countdown(3000)));
    }
    play.wait(2800ms);
    BOOST_TEST(!play.fighting());
    BOOST_TEST(play.field(1, Field::PLAYER_DUEL_TEAM) == 0U);
    play.wait(400ms);
    BOOST_TEST(play.fighting());
    BOOST_TEST(play.field(1, Field::PLAYER_DUEL_TEAM) == 1U);
    BOOST_TEST(play.field(2, Field::PLAYER_DUEL_TEAM) == 2U);
    BOOST_TEST(!world::are_fighting(play.map(3), play.entity(3), play.entity(1)));
    play.wait(70s); // nobody waits for an answer any more
    BOOST_TEST(play.fighting());
}

BOOST_DATA_TEST_CASE(it_is_refused_or_never_answered, each_version, version)
{
    for (auto const how : {0, 1, 2})
    {
        Two play{version};
        play.ask();
        auto const flag = play.flag();
        if (how == 0)
            play.answer(2, Opcode::CMSG_DUEL_CANCELLED, flag);
        else if (how == 1)
            play.answer(1, Opcode::CMSG_DUEL_CANCELLED, flag);
        else
            play.wait(66s);
        play.turn();
        BOOST_TEST(play.is_over());
        BOOST_TEST(play.complete(1) == 0);
        BOOST_TEST(play.complete(2) == 0);
        BOOST_TEST(play.heard(3, Opcode::SMSG_DUEL_WINNER).empty());
        BOOST_TEST(play.heard(3, Opcode::SMSG_GAMEOBJECT_DESPAWN_ANIM).size() == 1U);
        BOOST_TEST((play.map(1).find(flag) == entt::null));
        play.ask(2, 3); // another may begin
        BOOST_TEST(play.flag(3) != 0U);
    }
}

BOOST_DATA_TEST_CASE(who_gives_up_has_lost, each_version, version)
{
    Two play{version};
    play.fight();
    auto const flag = play.flag();
    play.told.clear();
    play.answer(1, Opcode::CMSG_DUEL_CANCELLED, flag);
    play.turn();
    BOOST_TEST(play.is_over());
    BOOST_TEST(play.complete(1) == 1);
    BOOST_TEST(play.complete(2) == 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_CANCEL_COMBAT).size() == 1U);
    std::string const winner = play.state(2).identity.name;
    std::string const loser = play.state(1).identity.name;
    for (Guid const one : {1, 2, 3})
    {
        auto const told = play.heard(one, Opcode::SMSG_DUEL_WINNER);
        BOOST_TEST_REQUIRE(told.size() == 1U);
        BOOST_TEST((told[0] == client::write_duel_winner(false, winner, loser)));
    }
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U); // it begs
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::begs));
}

BOOST_DATA_TEST_CASE(who_goes_too_far_flees, each_version, version)
{
    Two play{version};
    play.fight();
    play.told.clear();
    play.move(1, home_x + 5 + 54);
    play.wait(1100ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_OUTOFBOUNDS).size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_OUTOFBOUNDS).empty());
    play.move(1, home_x + 5 + 45); // not near enough
    play.wait(2s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_INBOUNDS).empty());
    play.move(1, home_x + 5 + 38);
    play.wait(1100ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_INBOUNDS).size() == 1U);
    play.wait(12s);
    BOOST_TEST(play.fighting());
    play.move(1, home_x + 5 + 54);
    play.wait(9s);
    BOOST_TEST(play.fighting());
    play.wait(3s);
    BOOST_TEST(play.is_over());
    auto const told = play.heard(2, Opcode::SMSG_DUEL_WINNER);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    BOOST_TEST(told[0].at(0) == 1); // it fled
}

// Too far to be seen: the winner is told all the same.
BOOST_DATA_TEST_CASE(who_flees_out_of_sight, each_version, version)
{
    Two play{version};
    play.fight();
    play.told.clear();
    play.move(1, home_x + 5 + 400);
    play.wait(12s);
    BOOST_TEST(play.is_over());
    for (Guid const one : {1, 2})
        BOOST_TEST(play.heard(one, Opcode::SMSG_DUEL_WINNER).size() == 1U, "player " << one);
}

BOOST_DATA_TEST_CASE(who_goes_out_of_the_world_flees, each_version, version)
{
    for (bool const begun : {false, true})
    {
        Two play{version};
        if (begun)
            play.fight();
        else
            play.ask();
        auto const flag = play.flag();
        play.told.clear();
        play.world->remove(1);
        play.turn();
        BOOST_TEST(play.complete(2) == (begun ? 1 : 0));
        BOOST_TEST(play.heard(3, Opcode::SMSG_DUEL_WINNER).size() == (begun ? 1U : 0U));
        BOOST_TEST(play.flag(2) == 0U);
        BOOST_TEST((play.map(2).find(flag) == entt::null));
        play.wait(70s);
    }
}

BOOST_DATA_TEST_CASE(a_server_may_have_other_rules, each_version, version)
{
    Two play{version};
    rules::Rules longer;
    BOOST_TEST(longer.set(rules::Rule::duel_countdown, 6));
    BOOST_TEST(longer.set(rules::Rule::duel_leave_distance, 100));
    play.world->set_rules(longer);
    play.ask();
    play.answer(2, Opcode::CMSG_DUEL_ACCEPTED, play.flag());
    BOOST_TEST((play.heard(1, Opcode::SMSG_DUEL_COUNTDOWN).at(0) == client::write_duel_countdown(6000)));
    play.wait(5500ms);
    BOOST_TEST(!play.fighting());
    play.wait(700ms);
    BOOST_TEST(play.fighting());
    play.move(1, home_x + 5 + 90);
    play.wait(12s);
    BOOST_TEST(play.fighting());
    play.world->set_rules({}); // the original again, in the middle of it
    play.wait(12s);
    BOOST_TEST(play.is_over());
}

BOOST_DATA_TEST_CASE(the_flag_of_another_server, each_version, version)
{
    Two play{version};
    auto const display = [&] { return play.map(1).get(play.map(1).find(play.flag()), Field::GAMEOBJECT_DISPLAYID); };
    auto const named = [&](std::uint32_t entry) {
        play.told.clear();
        play.say(2, Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = entry, .guid = play.flag()}));
        return client::read_object_query_response(play.heard(2, Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE).at(0)).value();
    };
    play.ask();
    BOOST_TEST(display() == 787U);
    BOOST_TEST(named(21680).display == 787U);
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::duel_flag_display, 1287));
    play.world->set_rules(other);
    BOOST_TEST(display() == 787U); // the one that stands there does not change
    play.answer(2, Opcode::CMSG_DUEL_CANCELLED, play.flag());
    play.ask();
    BOOST_TEST(display() == 1287U);
    BOOST_TEST(named(21680).display == 1287U);
    play.answer(2, Opcode::CMSG_DUEL_CANCELLED, play.flag());
    // Its kind is what the spell says.
    auto data = small_magic(version).spells;
    auto rows = std::vector<gamedata::Spell>{data.client.rows().begin(), data.client.rows().end()};
    std::ranges::find(rows, id::duel, &gamedata::Spell::id)->effect_misc_value[0] = 4321;
    data.client = gamedata::Table<gamedata::Spell>{std::move(rows)};
    data.index();
    play.shared_tables->set_magic(version, {small_magic(version).skills, std::move(data)});
    play.world->set_rules({});
    play.ask();
    BOOST_TEST((play.flag() >> 24U & 0xFFFFFFU) == 4321U);
    BOOST_TEST(display() == 787U);
    BOOST_TEST(named(4321).name == "Duel Flag");
    BOOST_TEST(!named(21680).known);
}

// Nothing says which spell: the flag is the one that is known.
BOOST_DATA_TEST_CASE(a_flag_without_the_data_of_the_client, each_version, version)
{
    Play play{version, Play::With::no_client_data};
    play.enter(1, warrior);
    BOOST_TEST(world::duel_flag(play.map(1)).entry == 21680U);
    BOOST_TEST(world::duel_flag(play.map(1)).display == 787U);
}

BOOST_DATA_TEST_CASE(whom_one_may_not_ask, each_version, version)
{
    Two play{version};
    play.cast(1, id::duel);
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_REQUESTED).empty());
    play.cast(1, id::duel, 1);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::bad_targets));
    play.ask();
    play.told.clear();
    play.cast(3, id::duel, 1);
    BOOST_TEST(play.refused(3) == play.number(spells::CastResult::target_dueling));
    play.told.clear();
    play.cast(1, id::duel, 3);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::target_dueling));
    BOOST_TEST(play.flag(3) == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
