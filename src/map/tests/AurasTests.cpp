// SPDX-License-Identifier: MIT
// What stays on someone: how each version is told of it, how long it lasts, what takes whose place, what ends it, what is kept.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Auras.h"
#include "game/client/packets/Movement.h"
#include "game/client/packets/Speeds.h"
#include "map/world/Moves.h"
#include "map/world/AuraRules.h"
#include "map/world/Speeds.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
namespace gen = link::msg::gen;

namespace cm::map::test
{

// Two priests, 1 and 3, and a warrior, 2, beside them.
struct Three : Play
{
    explicit Three(Expansion given) : Play(given)
    {
        std::vector<std::uint32_t> const known{
            id::fortitude, id::fortitude_2, id::prayer_of_fortitude, id::renew, id::sprint, id::curse, id::stacking, id::drink, id::hides};
        enter(1, priest, known, 60);
        enter(3, priest, known, 60, home_x - 2);
        enter(2, warrior, {id::battle_stance, id::defensive_stance, id::in_battle}, 60, home_x + 5);
        turn(2);
        told.clear();
    }
    std::vector<std::uint32_t> on(Guid guid) // what was cast on it, by spell
    {
        std::vector<std::uint32_t> out;
        for (auto const& aura : map(guid).registry().get<world::Auras>(entity(guid)).all)
            if (aura.origin == world::Aura::Origin::cast)
                out.push_back(aura.spell);
        return out;
    }
    void put(Guid by, std::uint32_t what, Guid whom)
    {
        cast(by, what, whom);
        wait(1500ms);
    }
};
using Ids = std::vector<std::uint32_t>;

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(auras)

BOOST_DATA_TEST_CASE(a_blessing_on_another_in_each_versions_own_way, each_version, version)
{
    Three play{version};
    auto const health = play.field(2, Field::UNIT_FIELD_MAXHEALTH);
    play.cast(1, id::fortitude, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_MAXHEALTH) == health); // on another, at the next turn
    play.turn();
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_MAXHEALTH) == health + 30); // three of stamina
    if (version == Expansion::wotlk)
    {
        // Slot 1 (0 is the stance), the effect 1, helpful and to be taken off, level 60, no stack, its caster, 30 minutes.
        Bytes const body{1, 2, 1, 0xDB, 4, 0, 0, 0x31, 60, 0, 1, 1, 0x40, 0x77, 0x1B, 0, 0x40, 0x77, 0x1B, 0};
        for (Guid const guid : {1U, 2U, 3U})
            BOOST_TEST((play.heard(guid, Opcode::SMSG_AURA_UPDATE) == std::vector<Bytes>{body}));
        return;
    }
    BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURA, 1) == id::fortitude);
    BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURAFLAGS, 0) == (version == Expansion::classic ? 0x99U : 0x1119U));
    BOOST_TEST((play.word(2, Field::UNIT_FIELD_AURALEVELS, 0) >> 8U & 0xFFU) == 60U);
    BOOST_TEST((play.heard(2, Opcode::SMSG_UPDATE_AURA_DURATION) == std::vector<Bytes>{{1, 0x40, 0x77, 0x1B, 0}}));
    BOOST_TEST(play.heard(1, Opcode::SMSG_UPDATE_AURA_DURATION).empty());
    // 2.4.3's caster is told how long its own last, on anyone.
    BOOST_TEST(play.heard(1, Opcode::SMSG_SET_EXTRA_AURA_INFO).size() == (version == Expansion::tbc ? 1U : 0U));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SET_EXTRA_AURA_INFO).empty());
}

// Whoever has no aura is told so: 3.3.5a's client keeps what was in its memory until then, and may take the clothes off all it sees. Its own
// list first, then those of who was there already, whose creation came with its own.
BOOST_AUTO_TEST_CASE(who_has_none_is_told_so_before_those_of_the_others)
{
    Three play{Expansion::wotlk};
    play.turn();
    play.told.clear();
    play.enter(4, priest, {}, 60, home_x);
    auto const updates = play.heard(4, Opcode::SMSG_UPDATE_OBJECT);
    BOOST_TEST_REQUIRE(updates.size() == 1U);
    auto const made = client::read_create_objects(updates[0]);
    BOOST_TEST_REQUIRE(made.has_value());
    BOOST_TEST(std::ranges::count(*made, 4, &client::CreatedObject::type_id) == 4);
    auto const all = play.heard(4, Opcode::SMSG_AURA_UPDATE_ALL);
    BOOST_TEST_REQUIRE(all.size() == 4U);
    BOOST_TEST((all[0] == Bytes{1, 4}));
    play.told.clear();
    play.turn();
    BOOST_TEST(play.heard(4, Opcode::SMSG_AURA_UPDATE_ALL).empty()); // once
    BOOST_TEST(play.heard(1, Opcode::SMSG_AURA_UPDATE_ALL).size() == 1U);
}

BOOST_DATA_TEST_CASE(who_comes_to_see_it_learns_of_them, each_version, version)
{
    Three play{version};
    play.put(1, id::fortitude, 2);
    play.enter(4, priest, {}, 60, home_x + 300);
    play.turn();
    play.move(4, home_x + 20);
    play.turn(2);
    auto const all = play.heard(4, Opcode::SMSG_AURA_UPDATE_ALL);
    if (version == Expansion::wotlk)
    {
        // Its own, none; then those of the three others, the warrior's among them, after their creation.
        BOOST_TEST_REQUIRE(all.size() == 4U);
        BOOST_TEST((all[0] == Bytes{1, 4}));
        BOOST_TEST(std::ranges::count_if(all, [](Bytes const& one) { return one.at(1) == 2 && one.size() > 2; }) == 1);
        auto const its = std::ranges::find_if(play.told, [](Told const& one) { return one.session == 104 && one.opcode == Opcode::SMSG_AURA_UPDATE_ALL && one.body.at(1) == 2; });
        auto const last_update = std::ranges::find_last_if(play.told, [](Told const& one) { return one.session == 104 && one.opcode == Opcode::SMSG_UPDATE_OBJECT; }).begin();
        BOOST_TEST((last_update < its));
        return;
    }
    BOOST_TEST(all.empty()); // in its fields
    // 2.4.3: the caster that comes back is told of its own.
    play.told.clear();
    play.move(1, home_x + 300);
    play.turn(2);
    play.move(1, home_x + 1);
    play.turn(2);
    BOOST_TEST(play.heard(1, Opcode::SMSG_INIT_EXTRA_AURA_INFO).size() == (version == Expansion::tbc ? 1U : 0U));
}

BOOST_DATA_TEST_CASE(it_ends_at_its_time, each_version, version)
{
    Three play{version};
    play.map(2).set(play.entity(2), Field::UNIT_FIELD_HEALTH, 100, {});
    play.cast(1, id::renew, 2);
    play.turn(); // it is there
    play.turn(29);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).empty());
    play.wait(12'000ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 4U);
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::renew}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 5U); // the last tick falls on its end
    BOOST_TEST(play.on(2) == Ids{id::battle_stance}, boost::test_tools::per_element());
    if (version == Expansion::wotlk)
        BOOST_TEST((play.heard(3, Opcode::SMSG_AURA_UPDATE).back() == Bytes{1, 2, 1, 0, 0, 0, 0}));
    else
        BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURA, 1) == 0U);
}

BOOST_DATA_TEST_CASE(what_takes_whose_place, each_version, version)
{
    Three play{version};
    // Again: the same, its time begins again.
    play.put(1, id::fortitude, 2);
    play.told.clear();
    play.put(1, id::fortitude, 2);
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::fortitude}), boost::test_tools::per_element());
    if (version == Expansion::tbc) // its client would show the old time else
        BOOST_TEST(play.heard(1, Opcode::SMSG_SET_EXTRA_AURA_INFO_NEED_UPDATE).size() == 1U);
    // A better rank, of another; the prayer, that is the same for many. The worse one is refused then.
    play.put(3, id::fortitude_2, 2);
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::fortitude_2}), boost::test_tools::per_element());
    play.put(3, id::prayer_of_fortitude, 2);
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::prayer_of_fortitude}), boost::test_tools::per_element());
    play.put(1, id::fortitude, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::aura_bounced));
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::prayer_of_fortitude}), boost::test_tools::per_element());
    // Both priests heal.
    play.put(1, id::renew, 2);
    play.put(3, id::renew, 2);
    play.put(3, id::renew, 2);
    BOOST_TEST(play.on(2) == (Ids{id::battle_stance, id::prayer_of_fortitude, id::renew, id::renew}), boost::test_tools::per_element());
    // One more each time, and no more than three.
    auto const strength = play.field(1, Field::UNIT_FIELD_STAT0);
    for (auto const more : {2U, 4U, 6U, 6U})
    {
        play.cast(1, id::stacking);
        BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + more);
    }
    if (version != Expansion::wotlk)
        BOOST_TEST((play.word(1, Field::UNIT_FIELD_AURAAPPLICATIONS, 0) & 0xFFU) == 2U);
}

BOOST_DATA_TEST_CASE(a_rank_too_high_for_who_is_young, each_version, version)
{
    Three play{version};
    play.enter(5, warrior, {}, 5, home_x + 1);
    play.turn();
    play.put(1, id::prayer_of_fortitude, 5);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::lowlevel));
    play.put(1, id::fortitude_2, 5);
    BOOST_TEST(play.on(5) == Ids{id::fortitude_2}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(one_that_harms_has_a_slot_apart, each_version, version)
{
    Three play{version};
    play.cast(1, id::curse, 2);
    play.turn();
    if (version == Expansion::wotlk)
    {
        auto const body = play.heard(2, Opcode::SMSG_AURA_UPDATE).at(0);
        BOOST_TEST(int{body.at(2)} == 1);
        BOOST_TEST((body.at(7) & 0x80) == 0x80);
    }
    else
        BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURA, client::buff_slots()) == id::curse);
    // Its player does not take it off.
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::curse);
    BOOST_TEST(play.on(2).size() == 2U);
}

BOOST_DATA_TEST_CASE(faster_and_slower, each_version, version)
{
    Three play{version};
    play.cast(1, id::sprint);
    auto const order = client::read_pace_order(client::Pace::run, play.heard(1, Opcode::SMSG_FORCE_RUN_SPEED_CHANGE).at(0)).value();
    BOOST_TEST(order.speed == 10.5F);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED).empty()); // not before its client goes at it
    client::MovementInfo here;
    here.x = home_x + 3; // it went on meanwhile
    here.y = home_y;
    here.z = home_z;
    here.flags = client::move_flag::forward;
    here.time = 9000;
    play.say(1, Opcode::CMSG_FORCE_RUN_SPEED_CHANGE_ACK, client::write_pace_ack({.order = order.order, .movement = here, .speed = 10.5F}));
    auto const told = play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    here.time = world::motion_now(play.map(1), play.entity(1)).time;
    BOOST_TEST((told[0] == client::write_pace_told(1, here, 10.5F))); // the place its client says with it
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_HEARTBEAT).empty());
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_SET_RUN_SPEED).empty());
    // Said again, it is no news.
    play.say(1, Opcode::CMSG_FORCE_RUN_SPEED_CHANGE_ACK, client::write_pace_ack({.order = order.order, .movement = here, .speed = 10.5F}));
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED).size() == 1U);
    play.cast(3, id::curse, 1);
    BOOST_TEST(play.refused(3) == -1);
    play.turn();
    BOOST_TEST(world::speeds_of(play.map(1), play.entity(1)).at(1) == 10.5F * 0.6F);
    // Who comes then is told so with its creation, and so is itself on another map.
    play.type(1, ".go 1 2 3 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(world::speeds_of(play.map(1), play.entity(1)).at(1) == 10.5F * 0.6F);
    play.wait(16s);
    BOOST_TEST(world::speeds_of(play.map(1), play.entity(1)).at(1) == 7);
}

BOOST_DATA_TEST_CASE(a_client_that_does_not_obey_a_speed, each_version, version)
{
    Three play{version};
    play.cast(1, id::sprint);
    play.wait(2s);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED).empty());
    play.wait(1500ms);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED).size() == 1U); // the others go by the server's all the same
    play.wait(5s);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_SET_RUN_SPEED).size() == 1U);
}

BOOST_DATA_TEST_CASE(a_stance, each_version, version)
{
    Three play{version};
    auto const form = [&] {
        return version == Expansion::classic ? play.field(2, Field::UNIT_FIELD_BYTES_1) >> 16U & 0xFFU : play.field(2, Field::UNIT_FIELD_BYTES_2) >> 24U;
    };
    // A warrior is never without one; what its stance gives comes with it, and is not shown.
    BOOST_TEST(form() == 17U);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::of_battle_stance));
    if (version != Expansion::wotlk)
    {
        BOOST_TEST(play.field(2, Field::UNIT_FIELD_AURA) == id::battle_stance);
        BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURA, 1) == 0U);
        BOOST_TEST(play.field(2, Field::UNIT_FIELD_AURAFLAGS) == (version == Expansion::classic ? 0x9U : 0x19U)); // as official
    }
    auto const strength = play.field(2, Field::UNIT_FIELD_STAT0);
    play.cast(2, id::defensive_stance);
    BOOST_TEST(form() == 18U);
    BOOST_TEST(play.on(2) == Ids{id::defensive_stance}, boost::test_tools::per_element());
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::of_battle_stance));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == strength - 20); // a passive of the other stance
    play.cast(2, id::battle_stance);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::not_ready)); // the stances wait together
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::defensive_stance);
    BOOST_TEST(form() == 18U);

    auto const kept = play.state(2);
    BOOST_TEST_REQUIRE(kept.rows.character_aura.size() == 1U);
    BOOST_TEST(kept.rows.character_aura[0].spell_id == static_cast<std::int32_t>(id::defensive_stance));
    BOOST_TEST(kept.rows.character_aura[0].remaining_ms == -1);
    play.enter(kept);
    BOOST_TEST(form() == 18U);
}

BOOST_DATA_TEST_CASE(its_player_takes_it_off, each_version, version)
{
    Three play{version};
    play.put(1, id::fortitude, 2);
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::renew); // it has it not
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::fortitude);
    BOOST_TEST(play.on(2) == Ids{id::battle_stance}, boost::test_tools::per_element());
    // A passive is not to be taken off.
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::in_battle);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::in_battle));
}

BOOST_DATA_TEST_CASE(a_drink_ends_with_the_seat, each_version, version)
{
    Three play{version};
    play.cast(1, id::drink);
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_1) & 0xFFU) == 1U); // it sat down
    play.turn(3);
    BOOST_TEST(play.on(1) == Ids{id::drink}, boost::test_tools::per_element());
    play.say(1, Opcode::CMSG_STANDSTATECHANGE, {0, 0, 0, 0});
    play.turn();
    BOOST_TEST(play.on(1).empty());
}

BOOST_DATA_TEST_CASE(a_recovery_that_begins_at_its_end, each_version, version)
{
    Three play{version};
    play.cast(1, id::hides);
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).empty());
    play.wait(5000ms);
    play.cast(1, id::hides);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::not_ready));
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::hides);
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).size() == 1U);
    play.wait(9500ms); // half a second less: that is too early (the rule cast.early)
    play.told.clear();
    play.cast(1, id::hides);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
    play.turn();
    play.cast(1, id::hides);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(kept_when_it_leaves_with_what_is_left, each_version, version)
{
    Three play{version};
    play.cast(1, id::renew, 1);
    play.wait(4000ms);
    auto const kept = play.state(1);
    BOOST_TEST_REQUIRE(kept.rows.character_aura.size() == 1U);
    BOOST_TEST(kept.rows.character_aura[0].max_duration_ms == 15'000);
    BOOST_TEST(kept.rows.character_aura[0].remaining_ms == 11'000);
    BOOST_TEST_REQUIRE(kept.rows.character_aura_effect.size() == 1U);
    BOOST_TEST(kept.rows.character_aura_effect[0].base_points == 9);
    BOOST_TEST(kept.rows.character_aura_effect[0].periodic_time_ms == 3000);
    play.world->remove(1);
    play.wait(60s); // away
    play.told.clear();
    play.enter(kept);
    if (version != Expansion::wotlk)
        BOOST_TEST((play.heard(1, Opcode::SMSG_UPDATE_AURA_DURATION) == std::vector<Bytes>{{0, 0xF8, 0x2A, 0, 0}}));
    play.wait(11'000ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_PERIODICAURALOG).size() == 4U); // those that were left of five
    BOOST_TEST(play.on(1).empty());
}

BOOST_DATA_TEST_CASE(no_time_goes_by_on_the_road, each_version, version)
{
    Three play{version};
    play.cast(1, id::renew, 1);
    play.wait(4000ms);
    play.type(1, ".go 1 2 3 1");
    play.turn();
    play.wait(20s); // the loading screen
    BOOST_TEST(play.state(1).rows.character_aura.at(0).remaining_ms == 10'900);
    play.told.clear();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.on(1) == Ids{id::renew}, boost::test_tools::per_element());
    if (version == Expansion::wotlk)
        BOOST_TEST(play.heard(1, Opcode::SMSG_AURA_UPDATE_ALL).size() == 1U);
    play.wait(10'800ms);
    BOOST_TEST(play.on(1).size() == 1U);
    play.turn();
    BOOST_TEST(play.on(1).empty());
    BOOST_TEST(play.heard(1, Opcode::SMSG_PERIODICAURALOG).size() == 4U);
}

// What the store gives is not trusted.
BOOST_DATA_TEST_CASE(rows_that_make_no_sense, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {id::battle_stance});
    auto const row = [&](std::int16_t index, std::int32_t spell, std::int64_t most, std::int64_t left) {
        who.rows.character_aura.push_back({.aura_index = index, .spell_id = spell, .caster_guid = 9, .item_id = {}, .stack_count = -7, .max_duration_ms = most, .remaining_ms = left});
        who.rows.character_aura_effect.push_back({.aura_index = index, .effect_index = 0, .base_points = 4, .periodic_time_ms = -5});
        who.rows.character_aura_effect.push_back({.aura_index = index, .effect_index = 7, .base_points = 4});
    };
    row(0, 987'654, 5000, 5000);                                       // not in the client's data: kept as it is
    row(1, static_cast<std::int32_t>(id::in_battle), -1, -1);          // a passive
    row(2, static_cast<std::int32_t>(id::defensive_stance), -1, -1);   // a form it does not know
    row(3, static_cast<std::int32_t>(id::renew), 15'000, 0);           // over
    row(4, static_cast<std::int32_t>(id::renew), 15'000, 99'999'999);  // more than all of it
    row(5, static_cast<std::int32_t>(id::fireball), 15'000, 5000);     // no aura at all
    row(-6, -9, 15'000, 5000);
    play.enter(who);
    play.turn(5);
    auto const kept = play.state(1).rows;
    std::vector<std::int32_t> spells;
    for (auto const& one : kept.character_aura)
        spells.push_back(one.spell_id);
    BOOST_TEST(spells == (std::vector<std::int32_t>{987'654, -9, static_cast<std::int32_t>(id::renew), static_cast<std::int32_t>(id::battle_stance)}),
        boost::test_tools::per_element());
    BOOST_TEST(kept.character_aura[2].remaining_ms == 14'500);
    BOOST_TEST(kept.character_aura[2].stack_count == 1);
    BOOST_TEST(kept.character_aura_effect.size() == 6U);
    // Each has a number of its own.
    std::vector<std::int16_t> numbers;
    for (auto const& one : kept.character_aura)
        numbers.push_back(one.aura_index);
    std::ranges::sort(numbers);
    BOOST_TEST((std::ranges::adjacent_find(numbers) == numbers.end()));
    play.wait(20s);
}

BOOST_DATA_TEST_CASE(a_passive_for_its_group_is_shown_by_some_versions, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {id::presence, id::of_its_pet});
    auto const& all = play.map(1).registry().get<world::Auras>(play.entity(1)).all;
    BOOST_TEST_REQUIRE(all.size() == 1U); // nothing of its pet's
    BOOST_TEST((all[0].slot != world::Aura::no_slot) == (version != Expansion::tbc));
    BOOST_TEST(play.heard(1, Opcode::SMSG_AURA_UPDATE_ALL).size() == (version == Expansion::wotlk ? 1U : 0U));
    BOOST_TEST(play.state(1).rows.character_aura.empty()); // its spell gives it again
}

BOOST_DATA_TEST_CASE(more_of_them_than_there_are_slots, each_version, version)
{
    Play play{version};
    std::vector<std::uint32_t> known;
    for (std::uint32_t number = 61'000; number < 61'050; ++number)
        known.push_back(number);
    play.enter(1, warrior, known);
    auto const strength = play.field(1, Field::UNIT_FIELD_STAT0);
    for (auto const one : known)
        play.cast(1, one);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + 50); // all act, shown or not
    auto const& all = play.map(1).registry().get<world::Auras>(play.entity(1)).all;
    auto const shown = std::ranges::count_if(all, [](world::Aura const& one) { return one.slot != world::Aura::no_slot; });
    BOOST_TEST(shown == std::min<std::ptrdiff_t>(client::buff_slots(), 50));
    play.turn();
    play.enter(play.state(1));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + 50);
}

BOOST_DATA_TEST_CASE(any_row_breaks_no_entry, each_version, version)
{
    Play play{version};
    std::mt19937 dice{30122026};
    constexpr std::array<std::int64_t, 8> values{0, -1, 1, 3000, 15'000, 1'800'000, INT64_MAX, INT64_MIN};
    constexpr std::array spells{id::renew, id::battle_stance, id::defensive_stance, id::fortitude, id::curse, id::drink, id::of_battle_stance, id::fireball, 0U, 4'000'000U};
    for (int i = 0; i < 400; ++i)
    {
        auto who = Play::character(1, dice() % 2 == 0 ? warrior : priest, {id::battle_stance, id::renew}, static_cast<std::uint8_t>(dice() % 90));
        for (auto count = dice() % 9; count > 0; --count)
        {
            gen::CharacterAuraRow row;
            row.aura_index = static_cast<std::int16_t>(dice() % 5 - 1);
            row.spell_id = static_cast<std::int32_t>(spells.at(dice() % spells.size()));
            row.caster_guid = dice() % 3;
            row.stack_count = static_cast<std::int16_t>(dice());
            row.max_duration_ms = values.at(dice() % values.size());
            row.remaining_ms = values.at(dice() % values.size());
            who.rows.character_aura.push_back(row);
            who.rows.character_aura_effect.push_back({.aura_index = row.aura_index, .effect_index = static_cast<std::int16_t>(dice() % 5 - 1),
                .base_points = static_cast<std::int32_t>(values.at(dice() % values.size())), .periodic_time_ms = static_cast<std::int32_t>(values.at(dice() % 5))});
            who.rows.character_spell_cooldown.push_back({.spell_id = row.spell_id, .remaining_ms = values.at(dice() % values.size()),
                .category_remaining_ms = values.at(dice() % values.size()), .saved_at = values.at(dice() % values.size())});
        }
        play.enter(who);
        play.turn(40);
        play.enter(play.state(1));
        play.turn(2);
        play.told.clear();
    }
    BOOST_TEST(play.state(1).rows.character_sheet.has_value());
}

BOOST_AUTO_TEST_CASE(the_families_of_which_one_at_a_time)
{
    auto const make = [](std::uint32_t number, std::uint8_t family, std::uint32_t mask, std::uint16_t aura, std::int32_t misc) {
        auto out = spell(number, number == 1 ? "one" : "another");
        add(out, {.effect = 6, .target = 21, .amount = 5, .aura = aura, .misc = misc});
        out.spell_class_set = family;
        out.spell_class_mask = {mask, 0, 0};
        return out;
    };
    auto const might = make(19740, 10, 0x10000002, 99, 0);
    auto const kings = make(20217, 10, 0x11000000, 137, -1);
    BOOST_TEST(world::takes_the_place(kings, might, true));
    BOOST_TEST(!world::takes_the_place(kings, might, false)); // two paladins
    auto const ice = make(7302, 3, 0x02080000, 22, 1);
    auto const mage = make(6117, 3, 0x10000000, 22, 126);
    BOOST_TEST(world::takes_the_place(mage, ice, true));
    auto const intellect = make(1459, 3, 0x400, 29, 3);
    BOOST_TEST(!world::takes_the_place(mage, intellect, true));
    // The bit that too many of a family share is no line.
    BOOST_TEST(!world::same_line(make(1, 5, 0x80000000, 22, 1), make(2, 5, 0x80000000, 22, 1)));
}

BOOST_AUTO_TEST_SUITE_END()
