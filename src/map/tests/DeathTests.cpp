// SPDX-License-Identifier: MIT
// To die, and to live again by another's spell or by a word.
#include "DeathPlay.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

BOOST_AUTO_TEST_SUITE(death)

BOOST_DATA_TEST_CASE(it_dies, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {id::lesser_heal, id::fortitude}, 30);
    play.enter(2, warrior, {id::battle_stance}, 30, home_x + 5);
    play.cast(1, id::fortitude);
    play.turn(20);
    play.cast(1, id::lesser_heal, 1);
    play.turn();
    BOOST_TEST(world::is_casting(play.map(1), play.entity(1)));
    play.told.clear();
    play.changed.clear();
    play.type(1, ".die");
    BOOST_TEST((play.life(1) == Life::dead));
    BOOST_TEST(!world::is_casting(play.map(1), play.entity(1)));
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::fortitude));
    // What the official servers tell, in their order; the delay is for one that died just before.
    Texts order;
    for (auto const& one : play.told)
        if (one.session == 101 && (one.opcode == Opcode::SMSG_FORCE_MOVE_ROOT || one.opcode == Opcode::SMSG_STANDSTATE_UPDATE || one.opcode == Opcode::SMSG_STOP_MIRROR_TIMER ||
                                      one.opcode == Opcode::SMSG_CORPSE_RECLAIM_DELAY || one.opcode == Opcode::SMSG_DEATH_RELEASE_LOC))
            order.emplace_back(client::to_string(one.opcode));
    Texts wanted{"SMSG_FORCE_MOVE_ROOT", "SMSG_STANDSTATE_UPDATE", "SMSG_STOP_MIRROR_TIMER", "SMSG_STOP_MIRROR_TIMER", "SMSG_STOP_MIRROR_TIMER", "SMSG_DEATH_RELEASE_LOC"};
    if (version == Expansion::classic)
        wanted = {"SMSG_FORCE_MOVE_ROOT", "SMSG_STOP_MIRROR_TIMER", "SMSG_STOP_MIRROR_TIMER", "SMSG_STOP_MIRROR_TIMER"};
    BOOST_TEST(order == wanted, one_after_the_other);
    if (version != Expansion::classic)
        BOOST_TEST(play.heard(1, Opcode::SMSG_DEATH_RELEASE_LOC).at(0) == client::write_release_place(client::WorldPlace{.map = 0, .x = yard_x, .y = home_y, .z = home_z}),
            one_after_the_other);
    BOOST_TEST(!play.update_with(1, 1, Field::UNIT_FIELD_HEALTH)); // after all that
    play.turn();
    // Its client begins the count of six minutes when its health falls, if it was told so by then.
    auto const update = play.update_with(1, 1, Field::UNIT_FIELD_HEALTH);
    BOOST_TEST_REQUIRE(update.has_value());
    BOOST_TEST(value_of(*update, Field::UNIT_FIELD_HEALTH) == 0U);
    BOOST_TEST((value_of(*update, Field::PLAYER_FIELD_BYTES) & 0x08U) != 0U);
    BOOST_TEST((value_of(*update, Field::UNIT_FIELD_FLAGS) & 0x40000U) != 0U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == 0U);
    BOOST_TEST(value_of(play.update_with(2, 1, Field::UNIT_FIELD_HEALTH).value(), Field::UNIT_FIELD_HEALTH) == 0U);
    // It lies there: nothing comes back, nothing heals it, it casts nothing, it dies no more.
    play.wait(5s);
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::caster_dead));
    play.type(1, ".level 40");
    play.type(1, ".die");
    play.turn();
    BOOST_TEST(play.health(1) == 0U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == 0U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_ROOT).size() == 1U);
    // Those of its group know.
    BOOST_TEST((play.world->afar(1)->stats.status & link::msg::member_status::dead) != 0);
}

BOOST_DATA_TEST_CASE(a_stance_lasts_in_death, each_version, version)
{
    Deaths play{version};
    play.enter(1, warrior, {id::battle_stance, id::defensive_stance}, 30);
    play.cast(1, id::defensive_stance);
    play.die_and_release(1);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::defensive_stance));
}

// The clients count six minutes, and do nothing at the end.
BOOST_DATA_TEST_CASE(it_is_released_after_six_minutes, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.type(1, ".die");
    play.wait(359s);
    BOOST_TEST((play.life(1) == Life::dead));
    play.wait(2s);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.x(1) == yard_x);
    // Another death, soon released by itself: the first count is over, and says nothing of this one.
    play.type(1, ".revive");
    play.type(1, ".die");
    play.wait(100s);
    BOOST_TEST((play.life(1) == Life::dead));
}

// Any server may count otherwise.
BOOST_DATA_TEST_CASE(it_is_released_sooner, each_version, version)
{
    Deaths play{version};
    rules::Rules quick;
    BOOST_TEST(quick.set(rules::Rule::death_release_time, 5));
    play.world->set_rules(quick);
    play.enter(1, priest, {}, 30);
    play.type(1, ".die");
    play.wait(4s);
    BOOST_TEST((play.life(1) == Life::dead));
    play.wait(2s);
    BOOST_TEST((play.life(1) == Life::ghost));
}

BOOST_DATA_TEST_CASE(another_raises_it, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {id::resurrection, id::jumper_cables, id::lesser_heal}, 30, home_x + 10);
    play.turn();
    play.raise(2, 1); // it lives
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::target_not_dead));
    play.type(1, ".die");
    play.turn();
    play.raise(2, 1); // its body, not released
    play.wait(9s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).empty());
    play.wait(2s);
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).at(0) == client::write_resurrect_request({.from = 2, .name = {}}), one_after_the_other);
    play.answer(1, 3, true); // of nobody
    BOOST_TEST((play.life(1) == Life::dead));
    play.told.clear();
    play.answer(1, 2, true);
    play.land(1);
    play.turn();
    BOOST_TEST((play.life(1) == Life::alive));
    BOOST_TEST(play.health(1) == 70U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == 135U);
    BOOST_TEST(play.x(1) == home_x + 10); // where the other stood
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PRE_RESURRECT).size() == (version == Expansion::wotlk ? 1U : 0U));

    // Its corpse, once released; the ghost is asked where it is.
    play.now += 1h;
    play.die_and_release(1);
    play.told.clear();
    play.raise(2, Deaths::body(501), id::jumper_cables);
    play.wait(11s);
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).size() == 1U);
    play.raise(2, Deaths::body(501)); // it thinks about it: not asked twice
    play.wait(11s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).size() == 1U);
    play.answer(1, 2, false);
    BOOST_TEST((play.life(1) == Life::ghost));
    play.answer(1, 2, true); // too late
    BOOST_TEST((play.life(1) == Life::ghost));
    play.raise(2, Deaths::body(501), id::jumper_cables);
    play.wait(11s);
    play.answer(1, 2, true);
    BOOST_TEST((play.life(1) == Life::alive));
    BOOST_TEST(play.health(1) == play.field(1, Field::UNIT_FIELD_MAXHEALTH) / 5);
    play.turn();
    // Of its bones nothing is made; and a corpse is no target for anything else.
    play.raise(2, Deaths::body(501));
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_targets));
    play.raise(2, Deaths::body(501), id::lesser_heal);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_implicit_targets));
    play.cast(2, id::lesser_heal, 1, 1, Deaths::body(501));
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_targets));
    play.cast(2, id::resurrection);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_targets));
}

BOOST_DATA_TEST_CASE(whom_one_does_not_raise, each_version, version)
{
    Deaths play{version};
    play.enter(Deaths::of_side(1, 2)); // an orc
    play.enter(2, priest, {id::resurrection}, 30, home_x + 10);
    play.enter(3, priest, {}, 30, home_x + 45);
    for (Guid const guid : {1U, 3U})
        play.type(guid, ".die");
    play.turn();
    play.raise(2, 1);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_targets));
    play.raise(2, 3); // 35 yards
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::out_of_range));
    play.release(1);
    play.raise(2, Deaths::body(501));
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::bad_targets));
    BOOST_TEST(play.heard(1, Opcode::SMSG_RESURRECT_REQUEST).empty());
    // Its delay counts for this too: its client's button waits for it.
    play.type(3, ".revive");
    play.type(3, ".die");
    play.go(2, home_x + 40);
    play.raise(2, 3);
    play.wait(11s);
    play.answer(3, 2, true);
    BOOST_TEST((play.life(3) == Life::dead));
}

// The corpse is on one map, its ghost on another.
BOOST_DATA_TEST_CASE(it_is_raised_from_another_map, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {id::resurrection}, 30, home_x + 10);
    play.die_and_release(1);
    play.type(1, ".go 100 200 30 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(play.map(1).key().map == kalimdor);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.heard(1, Opcode::SMSG_MOVE_WATER_WALK).size() == 2U); // its client forgot it
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    play.say(1, Opcode::MSG_CORPSE_QUERY);
    BOOST_TEST(client::read_corpse_place(play.heard(1, Opcode::MSG_CORPSE_QUERY).back()).value().value().map == 0U);
    play.raise(2, Deaths::body(501));
    play.wait(11s);
    play.answer(1, 2, true);
    play.turn();
    BOOST_TEST((play.life(1) == Life::alive));
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(play.map(1).key().map == 0U);
    BOOST_TEST(play.x(1) == home_x + 10);
    BOOST_TEST((play.life(1) == Life::alive));
}

// Dead, not released: its client asks for it as soon as it is back.
BOOST_DATA_TEST_CASE(it_comes_back_dead, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.wait(5s);
    play.type(1, ".die");
    play.turn();
    auto const kept = play.state(1);
    BOOST_TEST(kept.progress.health == 0);
    BOOST_TEST(!kept.rows.character_corpse);
    play.again();
    play.enter(2, priest, {}, 30, home_x + 5);
    play.told.clear();
    play.enter(kept);
    BOOST_TEST((play.life(1) == Life::dead));
    BOOST_TEST(play.health(1) == 0U);
    play.turn();
    // The others' clients would release themselves if it was not rooted.
    for (auto const& update : play.heard(2, Opcode::SMSG_UPDATE_OBJECT))
        if (auto const blocks = client::read_update_blocks(update))
            for (auto const& one : blocks->created)
                if (one.guid == 1)
                    BOOST_TEST(one.motion.flags == f::root);
    play.release(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.x(1) == yard_x);
    BOOST_TEST((play.map(1).find(Deaths::body(601)) != entt::null));
    // One that never played has no health written, and lives.
    auto fresh = Play::character(3, priest);
    play.enter(fresh);
    BOOST_TEST((play.life(3) == Life::alive));
    BOOST_TEST(play.health(3) > 0U);
}

BOOST_DATA_TEST_CASE(it_falls, each_version, version)
{
    Deaths play{version};
    play.enter(1, warrior, {id::battle_stance}, 30);
    play.enter(2, warrior, {id::battle_stance}, 30, home_x + 5);
    play.turn();
    auto const most = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    play.told.clear();
    play.fall(1, 13);
    BOOST_TEST(play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).empty());
    play.fall(1, 30);
    auto const damage = static_cast<std::uint32_t>((0.018F * 30 - 0.2426F) * static_cast<float>(most));
    BOOST_TEST(play.health(1) <= most - damage + 2); // something may have come back
    BOOST_TEST(play.health(1) + 2 >= most - damage);
    for (Guid const guid : {1U, 2U})
        BOOST_TEST_REQUIRE(play.heard(guid, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).size() == 1U);
    // Its log first, then its health.
    std::size_t log = 0;
    std::size_t health = 0;
    for (std::size_t i = 0; i < play.told.size(); ++i)
    {
        auto const& one = play.told[i];
        if (one.session == 101 && one.opcode == Opcode::SMSG_ENVIRONMENTALDAMAGELOG)
            log = i;
        if (auto const read = one.session == 101 && one.opcode == Opcode::SMSG_UPDATE_OBJECT ? client::read_values_update(one.body) : cm::unexpected(std::string{});
            read && health == 0 && read->set.size() > client::slot(Field::UNIT_FIELD_HEALTH)->position && read->set[client::slot(Field::UNIT_FIELD_HEALTH)->position])
            health = i;
    }
    BOOST_TEST(log < health);
    // Down a stair step by step, or sent lower: no fall.
    play.type(1, std::format(".go {} {} {}", home_x, home_y, home_z + 500));
    play.land(1);
    client::MovementInfo above;
    above.x = home_x;
    above.y = home_y;
    above.z = home_z + 500;
    above.flags = f::falling;
    above.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(play.now.time_since_epoch()).count());
    play.say(1, Opcode::MSG_MOVE_JUMP, client::write_movement(above, 1));
    play.type(1, std::format(".go {} {} {}", home_x, home_y, home_z));
    play.land(1);
    play.move(1, home_x, 0, Opcode::MSG_MOVE_FALL_LAND);
    BOOST_TEST(play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).size() == 1U);
    play.fall(1, 300);
    BOOST_TEST((play.life(1) == Life::dead));
    BOOST_TEST(client::write_fall_damage(1, most) == play.heard(2, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).at(1), one_after_the_other); // all it may have, no more
    play.release(1);
    play.fall(1, 300); // a ghost
    BOOST_TEST(play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).size() == 2U);
}

BOOST_AUTO_TEST_CASE(it_falls_softly)
{
    Deaths play{Expansion::wotlk};
    play.enter(1, priest, {id::slow_fall}, 30);
    play.enter(2, priest, {id::safe_fall}, 30);
    play.turn();
    play.fall(1, 300);
    BOOST_TEST((play.life(1) == Life::alive));
    BOOST_TEST(play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).empty());
    auto const most = play.field(2, Field::UNIT_FIELD_MAXHEALTH);
    play.fall(2, 30); // as from 13
    BOOST_TEST(play.health(2) == most);
    play.fall(2, 40); // as from 23
    BOOST_TEST(play.health(2) < most);
}

BOOST_DATA_TEST_CASE(the_falls_of_another_server, each_version, version)
{
    using enum rules::Rule;
    Deaths play{version};
    play.enter(1, warrior, {id::battle_stance}, 30);
    play.turn();
    auto const most = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    // What its client is told it lost.
    auto const costs = [&](float height, std::initializer_list<std::pair<rules::Rule, double>> changed) {
        rules::Rules other;
        for (auto const& [rule, value] : changed)
            BOOST_TEST(other.set(rule, value));
        play.world->set_rules(other);
        play.type(1, ".revive");
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, most, {});
        play.told.clear();
        play.fall(1, height);
        auto const told = play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG);
        if (told.empty())
            return 0U;
        for (std::uint32_t damage = 1; damage <= most; ++damage)
            if (told.at(0) == client::write_fall_damage(1, damage))
                return damage;
        return ~0U;
    };
    auto const part = [&](float of) { return static_cast<std::uint32_t>(of * static_cast<float>(most)); };
    auto const near = [](std::uint32_t one, std::uint32_t other) { return one <= other + 1 && other <= one + 1; };
    BOOST_TEST(near(costs(30, {}), part(0.2974F)));
    BOOST_TEST(near(costs(30, {{fall_damage, 2}}), part(0.5948F)));
    BOOST_TEST(costs(300, {{fall_damage, 0}}) == 0U);
    BOOST_TEST(costs(40, {{fall_damage, 100}}) == most); // never more
    // Twenty yards farther, nothing is lost under it, and little just above.
    BOOST_TEST(costs(34, {{fall_safe_height, 34.57}}) == 0U);
    BOOST_TEST(near(costs(50, {{fall_safe_height, 34.57}}), costs(30, {})));
    // Ten less: 13 yards cost what 23 do.
    BOOST_TEST(costs(13, {}) == 0U);
    BOOST_TEST(near(costs(13, {{fall_safe_height, 4.57}}), part(0.1714F)));
    BOOST_TEST(costs(4, {{fall_safe_height, 4.57}}) == 0U);
    BOOST_TEST(near(costs(30, {}), part(0.2974F))); // the original again
}

BOOST_DATA_TEST_CASE(it_leaves_the_game_dead, each_version, version)
{
    Deaths play{version};
    auto who = Play::character(1, priest, {}, 30);
    play.enter(who);
    auto& account = play.map(1).registry().get<world::Client>(play.entity(1)).account;
    play.type(1, ".die");
    play.turn();
    account.security = 0;
    play.told.clear();
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_ROOT).empty());
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_1) & 0xFFU) == 0U); // it does not sit
    play.say(1, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_UNROOT).empty()); // still dead
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & 0x40000U) != 0U);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.wait(21s);
    BOOST_TEST(play.world->size() == 0U);
}

BOOST_DATA_TEST_CASE(without_the_data_of_the_client, each_version, version)
{
    Deaths play{version, Play::With::no_client_data};
    play.shared_tables->set_graveyards(version, {});
    play.enter(1, priest, {}, 30);
    play.type(1, ".die");
    BOOST_TEST(play.heard(1, Opcode::SMSG_DEATH_RELEASE_LOC).empty());
    play.release(1);
    BOOST_TEST((play.life(1) == Life::ghost));
    BOOST_TEST(play.x(1) == home_x); // it stays there
    play.reclaim(1);
    BOOST_TEST((play.life(1) == Life::alive));
}

BOOST_DATA_TEST_CASE(another_is_named, each_version, version)
{
    Deaths play{version};
    play.enter(1, priest, {}, 30);
    play.enter(2, priest, {}, 30);
    play.type(1, ".die playerc");
    BOOST_TEST((play.life(2) == Life::dead));
    BOOST_TEST((play.life(1) == Life::alive));
    play.type(1, ".revive PlayerC");
    BOOST_TEST((play.life(2) == Life::alive));
    BOOST_TEST(play.health(2) == play.field(2, Field::UNIT_FIELD_MAXHEALTH));
    play.type(1, ".die nobody");
    BOOST_TEST(play.lines(1).back() == "Nobody of this name is in the world.");
}

BOOST_AUTO_TEST_SUITE_END()
