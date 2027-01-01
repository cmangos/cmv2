// SPDX-License-Identifier: MIT
// The characteristics of a player in a world: what its level, its spells, its outfit make of it; its health and its powers, that come back.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Vitals.h"
#include "map/world/Fighting.h"
#include "map/world/Runes.h"
#include "map/world/StatFields.h"

#include <cm/paths/Paths.h>

#include <bit>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <utility>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint8_t rogue = 4;

} // namespace

BOOST_AUTO_TEST_SUITE(vitals)

BOOST_DATA_TEST_CASE(what_a_new_human_warrior_is, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {}, 1);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) == 60U); // as on the official servers
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 60U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == 23U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT2) == 22U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXPOWER2) == 1000U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXPOWER1) == 0U);
}

BOOST_DATA_TEST_CASE(another_level, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, priest, {id::lesser_heal}, 1);
    who.rows.character_skill = {{.skill_id = 56, .skill_value = 5, .skill_max = 5}, {.skill_id = 95, .skill_value = 3, .skill_max = 5},
        {.skill_id = 186, .skill_value = 70, .skill_max = 75}};
    play.enter(who);
    auto const health = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    auto const mana = play.field(1, Field::UNIT_FIELD_MAXPOWER1);
    play.told.clear();
    play.type(1, ".level 10");
    auto const now = play.state(1);
    BOOST_TEST(now.progress.level == 10);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_LEVEL) == 10U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) > health);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == play.field(1, Field::UNIT_FIELD_MAXHEALTH));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == play.field(1, Field::UNIT_FIELD_MAXPOWER1));
    BOOST_TEST(play.field(1, Field::PLAYER_NEXT_LEVEL_XP) == 7600U);
    // And when it comes back, too.
    Play later{version};
    later.enter(now);
    BOOST_TEST(later.field(1, Field::PLAYER_NEXT_LEVEL_XP) == 7600U);
    BOOST_TEST(now.rows.character_skill[0].skill_value == 50);
    BOOST_TEST(now.rows.character_skill[1].skill_value == 3);
    BOOST_TEST(now.rows.character_skill[1].skill_max == 50);
    BOOST_TEST(now.rows.character_skill[2].skill_max == 75); // a profession
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 1) == 0x00320032U);
    auto const won = play.heard(1, Opcode::SMSG_LEVELUP_INFO);
    BOOST_TEST_REQUIRE(won.size() == 1U);
    BOOST_TEST(int{won[0].at(0)} == 10);
    BOOST_TEST((won[0].at(4) | won[0].at(5) << 8) == static_cast<int>(play.field(1, Field::UNIT_FIELD_MAXHEALTH) - health));
    BOOST_TEST((won[0].at(8) | won[0].at(9) << 8) == static_cast<int>(play.field(1, Field::UNIT_FIELD_MAXPOWER1) - mana));
    BOOST_TEST(play.changed == std::vector<Guid>{1}, boost::test_tools::per_element()); // its friends hear of it
    // Down again: nothing is won.
    play.type(1, ".level 1");
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) == health);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LEVELUP_INFO).size() == 1U);
    for (auto const* const bad : {".level", ".level 0", ".level 81", ".level x", ".level 5 5"})
    {
        play.type(1, bad);
        BOOST_TEST(play.lines(1).back().starts_with(".level a number from 1 to "));
    }
}

// A level takes 400, then 900, then 1400.
BOOST_DATA_TEST_CASE(what_it_earns_makes_its_level, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {}, 1);
    auto const xp = [&] { return play.field(1, Field::PLAYER_XP); };
    auto const level = [&] { return play.field(1, Field::UNIT_FIELD_LEVEL); };
    play.type(1, ".addxp 399");
    BOOST_TEST((level() == 1U && xp() == 399U));
    BOOST_TEST(play.lines(1).back() == "399 of experience: 399 x 1.");
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_LOG_XPGAIN).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOG_XPGAIN)[0] == client::write_experience_gain({.victim = 0, .total = 399, .by_a_kill = true, .without_rest = 399}), boost::test_tools::per_element());
    play.told.clear();
    play.type(1, ".addxp 2 quest");
    BOOST_TEST((level() == 2U && xp() == 1U));
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOG_XPGAIN).at(0) == client::write_experience_gain({.victim = 0, .total = 2, .by_a_kill = false}), boost::test_tools::per_element());
    // Told what it earned, then its level.
    auto const place = [&](Opcode what) { return std::ranges::find(play.told, what, &Told::opcode) - play.told.begin(); };
    BOOST_TEST(place(Opcode::SMSG_LOG_XPGAIN) < place(Opcode::SMSG_LEVELUP_INFO));
    play.told.clear();
    play.type(1, ".addxp 2300 explore"); // 899, 1400: two levels at once, and one is left
    BOOST_TEST((level() == 4U && xp() == 1U));
    BOOST_TEST(play.heard(1, Opcode::SMSG_LEVELUP_INFO).size() == 1U);
    BOOST_TEST((play.state(1).progress.level == 4 && play.state(1).progress.xp == 1));
    // The dead earn nothing.
    play.type(1, ".die");
    play.type(1, ".addxp 5");
    BOOST_TEST(xp() == 1U);
    play.type(1, ".revive");
    // The last level: nothing more.
    play.type(1, std::format(".level {}", gamedata::last_level(version) - 1));
    play.type(1, ".addxp 4000000000");
    BOOST_TEST((level() == gamedata::last_level(version) && xp() == 0U));
    play.told.clear();
    play.type(1, ".addxp 5");
    BOOST_TEST(xp() == 0U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOG_XPGAIN).empty());
    for (auto const* const bad : {".addxp", ".addxp 0", ".addxp x", ".addxp 5 gift", ".addxp 5 quest now"})
    {
        play.type(1, bad);
        BOOST_TEST(play.lines(1).back().starts_with(".addxp a number"));
    }
}

BOOST_DATA_TEST_CASE(the_rates_of_a_server, each_version, version)
{
    using enum rules::Rule;
    Play play{version};
    play.enter(1, warrior, {}, 30);
    rules::Rules other;
    BOOST_TEST((other.set(xp_rate, 1.5) && other.set(xp_rate_kill, 2) && other.set(xp_rate_quest, 0.25) && other.set(xp_rate_explore, 0)));
    play.world->set_rules(other);
    auto const earns = [&](std::string const& line) {
        auto const before = play.field(1, Field::PLAYER_XP);
        play.type(1, line);
        return play.field(1, Field::PLAYER_XP) - before;
    };
    BOOST_TEST(earns(".addxp 100 kill") == 300U);
    BOOST_TEST(earns(".addxp 100 quest") == 38U); // 37.5
    BOOST_TEST(earns(".addxp 100 explore") == 0U);
    play.world->set_rules({});
    BOOST_TEST(earns(".addxp 100 explore") == 100U);
}

BOOST_DATA_TEST_CASE(what_acts_on_it_counts_and_the_way_does_not, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::fortitude, id::great_strength}, 30);
    auto const stamina = play.field(1, Field::UNIT_FIELD_STAT2);
    auto const health = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    for (int i = 0; i < 50; ++i)
    {
        play.cast(1, id::fortitude, 1);
        BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT2) == stamina + 3);
        play.wait(1500ms);
        play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::fortitude);
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, play.field(1, Field::UNIT_FIELD_MAXPOWER1), {});
    }
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT2) == stamina);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) == health);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == health); // no more than it may have
    play.type(1, ".unlearn 20262");
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT2) < stamina);
}

BOOST_DATA_TEST_CASE(what_grows_with_the_level_and_what_raises_a_skill, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {id::grows, id::skilled}, 10);
    who.rows.character_skill = {{.skill_id = 162, .skill_value = 50, .skill_max = 50}, {.skill_id = 95, .skill_value = 50, .skill_max = 50}};
    play.enter(who);
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 5) == 0x00050000U); // a lasting one, on the second
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 2) == 0U);
    auto const agility = play.field(1, Field::UNIT_FIELD_STAT1);
    play.type(1, ".unlearn 60011");
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT1) == agility - 20);
    play.type(1, ".learn 60011");
    play.type(1, ".level 20");
    auto const at_20 = play.field(1, Field::UNIT_FIELD_STAT1);
    play.type(1, ".unlearn 60011");
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT1) == at_20 - 40);
    play.type(1, ".unlearn 60012");
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 5) == 0U);
}

// A new level raises how high its skills may be, not what they are worth.
BOOST_DATA_TEST_CASE(all_its_skills_at_their_highest, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {}, 10);
    who.rows.character_skill = {{.skill_id = 162, .skill_value = 1, .skill_max = 300}, {.skill_id = 95, .skill_value = 1, .skill_max = 300}, {.skill_id = 186, .skill_value = 40, .skill_max = 75}};
    play.enter(who);
    BOOST_TEST(world::stats_of(play.map(1), play.entity(1))->defense == 1);
    play.type(1, ".maxskill");
    BOOST_TEST(play.lines(1).back() == "Raised as high as they may be: 3 of your skills.");
    for (auto const& row : play.state(1).rows.character_skill)
        BOOST_TEST(row.skill_value == row.skill_max);
    BOOST_TEST(play.state(1).rows.character_skill.size() == 3U); // it learns none
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 1) == 0x012C012CU);
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 7) == 0x004B004BU);
    BOOST_TEST(world::stats_of(play.map(1), play.entity(1))->defense == 300); // it counts at once
    play.type(1, ".maxskill");
    BOOST_TEST(play.lines(1).back() == "Your skills are as high as they may be.");
    play.type(1, ".maxskill 5");
    BOOST_TEST(play.lines(1).back() == ".maxskill: all your skills, as high as they may be");
}

// Not everybody's health in the same turn.
BOOST_AUTO_TEST_CASE(what_comes_back_is_spread_over_the_turns)
{
    Play play{Expansion::classic};
    for (Guid guid = 1; guid <= 40; ++guid)
    {
        play.enter(guid, warrior, {}, 30, home_x + 2000 * static_cast<float>(guid % 4));
        play.map(guid).set(play.entity(guid), Field::UNIT_FIELD_HEALTH, 10, {});
    }
    std::size_t most = 0;
    std::vector<bool> healed(41);
    for (int i = 0; i < 45; ++i)
    {
        play.turn();
        std::size_t now = 0;
        for (Guid guid = 1; guid <= 40; ++guid)
            if (!healed.at(guid) && play.field(guid, Field::UNIT_FIELD_HEALTH) > 10)
            {
                healed.at(guid) = true;
                ++now;
            }
        most = std::max(most, now);
    }
    BOOST_TEST(std::ranges::count(healed, true) == 40);
    BOOST_TEST(most <= 4U);
}

// What the subject of its items will call.
BOOST_DATA_TEST_CASE(what_it_wears, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {id::with_a_sword}, 10);
    auto const strength = play.field(1, Field::UNIT_FIELD_STAT0);
    auto const armour = play.field(1, Field::UNIT_FIELD_RESISTANCES);
    cm::stats::Item sword;
    sword.item_class = 2;
    sword.item_subclass = 7;
    sword.delay_ms = 1800;
    sword.damages[0] = {.min = 5, .max = 9, .school = 0};
    sword.spells[0] = id::great_strength;
    cm::stats::Item shirt;
    shirt.item_class = 4;
    shirt.item_subclass = 1;
    shirt.armor = 40;
    shirt.bonuses[0] = {.type = 4, .amount = 5};
    std::array const items{cm::stats::WornItem{.slot = 4, .item = &shirt}, cm::stats::WornItem{.slot = 15, .item = &sword}};
    world::recompute(play.map(1), play.entity(1), {.items = items});
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + 5 + 7); // the shirt's, and the passive that asks for a sword
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_RESISTANCES) == armour + 40);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == 1800U);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::great_strength));
    // Said again, nothing changes: the spell it gives is the same one.
    auto const last = play.map(1).registry().get<world::Auras>(play.entity(1)).last_id;
    world::recompute(play.map(1), play.entity(1), {.items = items});
    BOOST_TEST(play.map(1).registry().get<world::Auras>(play.entity(1)).last_id == last);
    // It goes with it from map to map.
    play.type(1, ".go 1 2 3 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    world::refresh_stats(play.map(1), play.entity(1));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + 12);
    // Neither is kept as an aura cast on it.
    BOOST_TEST(play.state(1).rows.character_aura.empty());
    world::recompute(play.map(1), play.entity(1), {});
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength);
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::great_strength));
}

// The store makes a character with one point of health: it begins with all of it.
BOOST_DATA_TEST_CASE(a_new_one_is_in_good_health, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {}, 1);
    who.progress.health = 1;
    play.enter(who);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == play.field(1, Field::UNIT_FIELD_MAXHEALTH));
    who.progress.played_total = 60; // it was hurt
    play.enter(who);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 1U);
}

BOOST_DATA_TEST_CASE(it_comes_back_as_it_left, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {}, 30);
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 200, {});
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 150, {});
    auto kept = play.state(1);
    BOOST_TEST(kept.progress.health == 200);
    BOOST_TEST(kept.rows.character_sheet->mana.value() == 150);
    BOOST_TEST(!kept.rows.character_sheet->rage.has_value());
    play.enter(kept);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 200U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == 150U);
    kept.progress.health = 9'000'000'000;
    kept.rows.character_sheet->mana = 2'000'000'000;
    play.enter(kept);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == play.field(1, Field::UNIT_FIELD_MAXHEALTH));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == play.field(1, Field::UNIT_FIELD_MAXPOWER1));
}

// 1.12.1's rates need no file of the client; the two others' do.
BOOST_AUTO_TEST_CASE(what_comes_back)
{
    Play play{Expansion::classic};
    play.enter(1, priest, {id::fortitude}, 30);
    play.enter(2, rogue, {}, 30);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER4) == 0U); // it begins without
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 200, {});
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 100, {});
    play.turn(25);
    auto const mana = play.field(1, Field::UNIT_FIELD_POWER1);
    BOOST_TEST(mana > 200U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) > 100U);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER4) >= 20U);
    // Nothing for five seconds after a spell.
    play.cast(1, id::fortitude, 1);
    auto const paid = play.field(1, Field::UNIT_FIELD_POWER1);
    play.turn(45);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == paid);
    play.turn(30);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) > paid);
    // The dead get nothing back.
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 0, {});
    play.turn(50);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 0U);
    // A rogue's hundred, and no more.
    play.turn(200);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER4) == 100U);
}

BOOST_DATA_TEST_CASE(rage_goes_away, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {}, 30);
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER2, 200, {});
    BOOST_TEST(play.state(1).rows.character_sheet->rage.value() == 200);
    play.turn(40);
    auto const left = play.field(1, Field::UNIT_FIELD_POWER2);
    BOOST_TEST((left > 0U && left < 200U));
    play.turn(400);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER2) == 0U);
}

// What is there of so many points, some time later. No value: the rules of the original game.
namespace
{
std::uint32_t after(Play& play, Guid who, Field field, std::uint32_t from, std::chrono::milliseconds time, std::optional<double> value = {}, rules::Rule rule = {})
{
    rules::Rules other;
    if (value)
        BOOST_TEST(other.set(rule, *value));
    play.world->set_rules(other);
    play.map(who).set(play.entity(who), field, from, {});
    play.wait(time);
    return play.field(who, field);
}
// But for the part of a turn that each time takes longer than two seconds.
bool about(std::uint32_t one, std::uint32_t other)
{
    return one * 20 <= other * 21 + 40 && other * 20 <= one * 21 + 40;
}
} // namespace

BOOST_AUTO_TEST_CASE(what_comes_back_on_another_server)
{
    using enum rules::Rule;
    Play play{Expansion::classic};
    play.enter(1, priest, {}, 30);
    play.enter(2, rogue, {}, 30);
    struct Way
    {
        Guid who;
        Field field;
        rules::Rule rule;
    };
    for (auto const& way : {Way{1, Field::UNIT_FIELD_HEALTH, regen_health}, Way{1, Field::UNIT_FIELD_POWER1, regen_mana}, Way{2, Field::UNIT_FIELD_POWER4, regen_energy}})
    {
        after(play, way.who, way.field, 10, 100ms);
        auto const once = after(play, way.who, way.field, 10, 8s) - 10;
        BOOST_TEST(once >= 20U);
        auto const half = after(play, way.who, way.field, 10, 8s, 0.5, way.rule) - 10;
        BOOST_TEST_CONTEXT("once " << once << ", half " << half)
            BOOST_TEST(about(2 * half, once));
        BOOST_TEST(after(play, way.who, way.field, 10, 8s, 0, way.rule) == 10U);
        auto const again = after(play, way.who, way.field, 10, 8s) - 10; // the original again
        BOOST_TEST(about(again, once));
    }
}

BOOST_DATA_TEST_CASE(rage_that_stays, each_version, version)
{
    using enum rules::Rule;
    Play play{version};
    play.enter(1, warrior, {}, 30);
    after(play, 1, Field::UNIT_FIELD_POWER2, 500, 100ms);
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER2, 500, 8s), 100U)); // 2.5 points each two seconds, in tenths
    BOOST_TEST(after(play, 1, Field::UNIT_FIELD_POWER2, 500, 8s, 0, power_rage_loss) == 500U);
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER2, 500, 8s, 3, power_rage_loss), 300U));
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER2, 500, 8s, 0, power_runic_loss), 100U)); // another one's
}

BOOST_AUTO_TEST_CASE(runic_power_that_stays)
{
    using enum rules::Rule;
    Play play{Expansion::wotlk};
    play.enter(1, 6, {}, 60);
    BOOST_TEST_REQUIRE(int{world::power_kind(play.map(1), play.entity(1))} == 6);
    after(play, 1, Field::UNIT_FIELD_POWER7, 500, 100ms);
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER7, 500, 8s), 100U));
    BOOST_TEST(after(play, 1, Field::UNIT_FIELD_POWER7, 500, 8s, 0, power_runic_loss) == 500U);
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER7, 500, 8s, 3, power_runic_loss), 300U));
    BOOST_TEST(about(500 - after(play, 1, Field::UNIT_FIELD_POWER7, 500, 8s, 0, power_rage_loss), 100U));
}

// The client of 3.3.5a counts by itself: 10 of energy a second, 12.5 tenths of rage or of runic power lost, and what these fields add to it.
BOOST_AUTO_TEST_CASE(its_client_is_told_how_fast)
{
    using enum rules::Rule;
    Play play{Expansion::wotlk};
    play.enter(1, warrior, {}, 30);
    auto const real = [&](Field field, std::uint16_t power) { return std::bit_cast<float>(play.word(1, field, power)); };
    auto const calm = [&](std::uint16_t power) { return real(Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, power); };
    auto const fighting = [&](std::uint16_t power) { return real(Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER, power); };
    auto const nothing_more = [&] {
        for (std::uint16_t power = 1; power < 7; ++power)
            BOOST_TEST((calm(power) == 0 && fighting(power) == 0));
    };
    nothing_more();
    rules::Rules other;
    BOOST_TEST((other.set(regen_energy, 1.5) && other.set(power_rage_loss, 0) && other.set(power_runic_loss, 3)));
    play.world->set_rules(other);
    BOOST_TEST((calm(3) == 5 && fighting(3) == 5));
    BOOST_TEST((calm(1) == 12.5F && fighting(1) == 0)); // none goes away in combat
    BOOST_TEST((calm(6) == -25 && fighting(6) == 0));
    play.enter(2, warrior, {}, 30, home_x + 5); // who comes after, too
    BOOST_TEST(std::bit_cast<float>(play.word(2, Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, 3)) == 5);
    play.world->set_rules({});
    nothing_more();
}

BOOST_AUTO_TEST_CASE(its_client_is_told_how_fast_its_mana_is)
{
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        Play play{version};
        play.enter(1, priest, {}, 30);
        auto stats = *world::stats_of(play.map(1), play.entity(1));
        stats.mana_regen = 6; // its rates are in the client's data
        stats.mana_regen_casting = 2;
        auto const now = [&](double rate) {
            rules::Rules other;
            BOOST_TEST(other.set(rules::Rule::regen_mana, rate));
            play.world->set_rules(other);
            world::show_regeneration(play.map(1), play.entity(1), stats);
            bool const last = version == Expansion::wotlk;
            return std::pair{std::bit_cast<float>(play.field(1, last ? Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER : Field::PLAYER_FIELD_MOD_MANA_REGEN)),
                std::bit_cast<float>(play.field(1, last ? Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER : Field::PLAYER_FIELD_MOD_MANA_REGEN_INTERRUPT))};
        };
        BOOST_TEST((now(1) == std::pair{6.F, 2.F}));
        BOOST_TEST((now(2.5) == std::pair{15.F, 5.F}));
        BOOST_TEST((now(0) == std::pair{0.F, 0.F}));
    }
}

// As the official servers told it: 2.5 for a quarter more of energy, 4 for 2 points of runic power in five seconds, of combat or not.
BOOST_AUTO_TEST_CASE(what_acts_on_its_powers)
{
    Play play{Expansion::wotlk};
    play.enter(1, rogue, {id::vitality}, 60);
    play.enter(2, warrior, {id::anger}, 60);
    play.enter(3, 6, {id::butchery}, 60);
    auto const told = [&](Guid who, std::uint16_t power) {
        return std::pair{std::bit_cast<float>(play.word(who, Field::UNIT_FIELD_POWER_REGEN_FLAT_MODIFIER, power)),
            std::bit_cast<float>(play.word(who, Field::UNIT_FIELD_POWER_REGEN_INTERRUPTED_FLAT_MODIFIER, power))};
    };
    BOOST_TEST((told(1, 3) == std::pair{2.5F, 2.5F}));
    BOOST_TEST((told(2, 1) == std::pair{3.4F, 3.4F}));
    BOOST_TEST((told(3, 6) == std::pair{4.F, 4.F}));
    BOOST_TEST((told(1, 1) == std::pair{0.F, 0.F}));
    BOOST_TEST((told(2, 3) == std::pair{0.F, 0.F}));
    rules::Rules other;
    BOOST_TEST((other.set(rules::Rule::regen_energy, 2) && other.set(rules::Rule::power_runic_loss, 0)));
    play.world->set_rules(other);
    BOOST_TEST((told(1, 3) == std::pair{15.F, 15.F})); // 25 in all
    BOOST_TEST((told(3, 6) == std::pair{16.5F, 4.F}));
    play.world->set_rules({});
    // And so it is given. 8.5 lost each second, as seen: 17 each time.
    after(play, 3, Field::UNIT_FIELD_POWER7, 500, 100ms);
    BOOST_TEST(about(500 - after(play, 3, Field::UNIT_FIELD_POWER7, 500, 40s), 340U));
    BOOST_TEST(about(500 - after(play, 2, Field::UNIT_FIELD_POWER2, 500, 40s), 364U));
    BOOST_TEST(about(after(play, 1, Field::UNIT_FIELD_POWER4, 0, 4s), 50U));
    for (Guid const who : {2, 3})
        play.map(who).set(play.entity(who), Field::UNIT_FIELD_FLAGS, play.field(who, Field::UNIT_FIELD_FLAGS) | world::in_combat_flag, {});
    BOOST_TEST(about(after(play, 3, Field::UNIT_FIELD_POWER7, 500, 40s) - 500, 160U));
    BOOST_TEST(about(after(play, 2, Field::UNIT_FIELD_POWER2, 500, 40s) - 500, 136U));
}

BOOST_DATA_TEST_CASE(the_powers_of_a_druid, each_version, version)
{
    constexpr std::uint8_t druid = 11;
    bool const last = version == Expansion::wotlk;
    Play play{version};
    play.enter(1, druid, {id::cat, id::bear, id::fortitude}, 30);
    auto& m = play.map(1);
    auto const who = play.entity(1);
    auto const has = [&](std::uint8_t power) { return world::power_now(m, who, power); };
    bool const comes_back = world::stats_of(m, who)->mana_regen > 0; // in 1.12.1; the rates of the two others are in the client's data
    BOOST_TEST(comes_back == (version == Expansion::classic));
    auto const shown = [&] { return int{world::power_kind(m, who)}; };
    // Its energy, that nobody sees yet: since 3.x.
    m.set(who, Field::UNIT_FIELD_POWER4, 0, {});
    play.wait(4100ms);
    BOOST_TEST((has(3) >= 40U) == last);
    BOOST_TEST((has(3) == 0U) == !last);
    m.set(who, Field::UNIT_FIELD_POWER4, 90, {});
    play.cast(1, id::cat, 1);
    BOOST_TEST(shown() == 3);
    BOOST_TEST(has(3) == 0U); // and a cat begins without
    m.set(who, Field::UNIT_FIELD_POWER1, 20, {});
    play.wait(4100ms);
    BOOST_TEST(about(has(3), 40));
    BOOST_TEST((has(0) > 20U) == comes_back);
    // A bear.
    m.set(who, Field::UNIT_FIELD_POWER2, 300, {});
    play.cast(1, id::bear, 1);
    BOOST_TEST(shown() == 1);
    BOOST_TEST(has(1) == 0U);
    m.set(who, Field::UNIT_FIELD_POWER1, 20, {});
    m.set(who, Field::UNIT_FIELD_POWER2, 300, {});
    m.set(who, Field::UNIT_FIELD_POWER4, 10, {});
    play.wait(4100ms);
    auto const left = has(1);
    BOOST_TEST(about(left, 250));
    BOOST_TEST((has(0) > 20U) == comes_back);
    BOOST_TEST(about(has(3), last ? 50 : 10));
    // Its rage stays as it is when it is no bear.
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::bear);
    BOOST_TEST(shown() == 0);
    play.wait(4100ms);
    BOOST_TEST(has(1) == left);
    // Slower after a spell, as a cat too.
    if (!comes_back)
        return;
    m.set(who, Field::UNIT_FIELD_POWER1, 300, {});
    play.cast(1, id::fortitude, 1);
    play.cast(1, id::cat, 1);
    BOOST_TEST(shown() == 3);
    auto const paid = has(0);
    play.wait(4500ms);
    BOOST_TEST(has(0) == paid);
    play.wait(3s);
    BOOST_TEST(has(0) > paid);
}

BOOST_DATA_TEST_CASE(a_cat_keeps_its_energy_by_a_talent, each_version, version)
{
    Play play{version};
    play.enter(1, 11, {id::cat, id::furor}, 60);
    auto const begins_with = [&](std::uint32_t energy) {
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER4, energy, {});
        play.cast(1, id::cat, 1);
        BOOST_TEST(int{world::power_kind(play.map(1), play.entity(1))} == 3);
        auto const out = play.field(1, Field::UNIT_FIELD_POWER4);
        play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::cat);
        return out;
    };
    bool const last = version == Expansion::wotlk;
    BOOST_TEST(begins_with(100) == (last ? 80U : 0U));
    BOOST_TEST(begins_with(30) == (last ? 30U : 0U));
}

// 3.3.5a: as they are at any instant, and told every two seconds, or when they are spent or won. Not apart when they come or go by themselves.
BOOST_AUTO_TEST_CASE(its_powers_run_all_the_time)
{
    Play play{Expansion::wotlk};
    play.enter(1, rogue, {}, 60);
    play.enter(2, warrior, {}, 60);
    play.enter(3, 6, {}, 60);
    struct One
    {
        Guid who;
        std::uint8_t power;
        Field field;
        std::uint32_t from;
        double a_second;
    };
    for (auto const& one : {One{1, 3, Field::UNIT_FIELD_POWER4, 20, 10}, One{2, 1, Field::UNIT_FIELD_POWER2, 500, -12.5}, One{3, 6, Field::UNIT_FIELD_POWER7, 500, -12.5}})
        BOOST_TEST_CONTEXT("the power " << int{one.power})
        {
            auto& m = play.map(one.who);
            auto const who = play.entity(one.who);
            auto const now = [&] { return world::power_now(m, who, one.power); };
            auto const field = [&] { return play.field(one.who, one.field); };
            auto const set = [&](std::uint32_t value) { world::change_power(m, who, one.power, std::int64_t{value} - now()); };
            auto const near = [&](std::uint32_t value, double expected) { return std::abs(value - expected) <= 1.01; }; // a part of a point
            set(one.from);
            auto const before = field();
            for (int turns = 0; turns < 25 && field() == before; ++turns) // it is just told
                play.turn();
            BOOST_TEST_REQUIRE(field() != before);
            set(one.from);
            play.told.clear();
            play.wait(1500ms);
            BOOST_TEST(field() == one.from);
            BOOST_TEST(near(now(), one.from + 1.5 * one.a_second), now());
            play.wait(500ms);
            BOOST_TEST(near(field(), one.from + 2 * one.a_second), field());
            BOOST_TEST(play.heard(one.who, Opcode::SMSG_POWER_UPDATE).empty());
            // Spent in the middle: what is told is what is left then, and the next time, what came since.
            play.wait(1000ms);
            world::pay(m, who, one.power, 5);
            BOOST_TEST(near(field(), one.from + 3 * one.a_second - 5), field());
            play.wait(1000ms);
            BOOST_TEST(near(field(), one.from + 4 * one.a_second - 5), field());
            BOOST_TEST(play.heard(one.who, Opcode::SMSG_POWER_UPDATE).empty());
            world::change_power(m, who, one.power, 5);
            BOOST_TEST(play.heard(one.who, Opcode::SMSG_POWER_UPDATE).size() == 1U);
            if (one.a_second > 0)
                continue;
            // A fight holds it, from its first blow on: not since the last time it was told.
            set(one.from);
            play.wait(1000ms);
            world::fight(m, who, play.entity(1));
            play.wait(1000ms);
            BOOST_TEST(near(now(), one.from + one.a_second), now());
            world::stop_fighting(m, who);
        }
    // It never goes over the most, nor below nothing.
    auto& m = play.map(1);
    world::change_power(m, play.entity(1), 3, 100);
    play.wait(1500ms);
    BOOST_TEST(world::power_now(m, play.entity(1), 3) == 100U);
    world::pay(m, play.entity(1), 3, 40);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER4) == 60U); // what was over is not kept
    world::change_power(play.map(2), play.entity(2), 1, -1000);
    play.wait(1500ms);
    BOOST_TEST(world::power_now(play.map(2), play.entity(2), 1) == 0U);
    world::change_power(play.map(2), play.entity(2), 1, 100);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER2) == 100U);
}

// Blood, unholy, frost; two of each.
BOOST_AUTO_TEST_CASE(runes_come_back)
{
    Play play{Expansion::wotlk};
    play.enter(1, warrior, {}, 60);
    play.enter(2, 6, {}, 60);
    auto const pace = [&](Guid who, std::uint16_t kind) { return std::bit_cast<float>(play.word(who, Field::PLAYER_RUNE_REGEN_1, kind)); };
    for (Guid const who : {1, 2})
        for (std::uint16_t kind = 0; kind < 4; ++kind)
            BOOST_TEST(pace(who, kind) == 0.1F);
    auto const spend = [&] {
        client::SpellGo go;
        world::take_runes(play.map(2), play.entity(2), {1, 1, 0}, go);
    };
    auto const ready = [&] {
        std::string out;
        auto const runes = world::runes_of(play.map(2), play.entity(2)).value();
        for (auto const& rune : runes)
            out += rune.ready ? '1' : '0';
        return out;
    };
    spend();
    BOOST_TEST(ready() == "010111");
    play.wait(9800ms);
    BOOST_TEST(ready() == "010111");
    play.wait(400ms);
    BOOST_TEST(ready() == "111111");
    // Half way, twice as fast for the one of blood: what it has is kept.
    spend();
    play.wait(5s);
    play.type(2, std::format(".learn {}", id::quick_runes));
    BOOST_TEST((pace(2, 0) == 0.2F && pace(2, 1) == 0.1F && pace(2, 3) == 0.1F));
    play.wait(2200ms);
    BOOST_TEST(ready() == "010111");
    play.wait(500ms);
    BOOST_TEST(ready() == "110111");
    play.wait(2100ms);
    BOOST_TEST(ready() == "110111");
    play.wait(500ms);
    BOOST_TEST(ready() == "111111");
    spend();
    play.wait(4800ms);
    BOOST_TEST(ready() == "010111");
    play.wait(400ms);
    BOOST_TEST(ready() == "110111");
    // Slower again, half way.
    play.wait(6s);
    spend();
    play.wait(2500ms);
    play.type(2, std::format(".unlearn {}", id::quick_runes));
    BOOST_TEST(pace(2, 0) == 0.1F);
    play.wait(4800ms);
    BOOST_TEST(ready() == "010111");
    play.wait(400ms);
    BOOST_TEST(ready() == "110111");
    // On another server, in five seconds.
    play.wait(10s);
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::power_rune_time, 5));
    play.world->set_rules(other);
    BOOST_TEST(pace(2, 0) == 0.2F);
    spend();
    play.wait(4800ms);
    BOOST_TEST(ready() == "010111");
    play.wait(400ms);
    BOOST_TEST(ready() == "111111");
}

// The client's own data: every race and class enters, knows its spells, and casts all that it can.
BOOST_AUTO_TEST_CASE(real_files_everyone_enters_and_casts)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = Tables::read(cm::paths::from_utf8(where));
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST_REQUIRE(tables->why_not(version) == "");
        Play play{version, Play::With::no_client_data};
        play.shared_tables = std::const_pointer_cast<Tables>(tables);
        play.open();
        auto const& magic = *tables->magic(version);
        std::size_t done = 0;
        std::size_t asked = 0;
        std::size_t learnt = 0;
        Guid guid = 0;
        for (std::uint8_t race = 1; race <= 11; ++race)
            for (std::uint8_t class_id = 1; class_id <= 11; ++class_id)
            {
                ++guid;
                auto who = Play::character(guid, class_id, {}, class_id == 6 ? 55 : 1, home_x + static_cast<float>(guid));
                who.identity.race = race;
                who.rows.character_sheet->spells_given = false;
                if (!tables->race(version, race) || !tables->growth(version)->base.of(race, class_id, static_cast<std::uint8_t>(who.progress.level)))
                    continue;
                play.enter(who);
                learnt += play.state(guid).rows.character_spell.size();
                play.type(guid, std::format(".level {}", gamedata::last_level(version)));
                // Every spell of its class, one after the other, on itself.
                for (auto const& row : magic.spells.abilities.rows())
                {
                    if (row.classes != 1U << (class_id - 1U) || spell_of(play.map(guid), row.spell) == nullptr)
                        continue;
                    world::learn(play.map(guid), play.entity(guid), row.spell);
                    if (spells::is_passive(*spell_of(play.map(guid), row.spell)))
                        continue;
                    ++asked;
                    play.told.clear();
                    play.cast(guid, row.spell, guid);
                    play.wait(3500ms);
                    if (play.world->state(guid, play.now) && !play.heard(guid, Opcode::SMSG_SPELL_GO).empty())
                        ++done;
                    play.map(guid).set(play.entity(guid), Field::UNIT_FIELD_POWER1, play.field(guid, Field::UNIT_FIELD_MAXPOWER1), {});
                    BOOST_REQUIRE(!play.told.empty());
                }
                play.enter(play.state(guid)); // and comes back with all that is on it
                play.world->remove(guid);
            }
        BOOST_TEST_MESSAGE(std::format("{}: {} spells given at first, {} asked, {} cast", link::to_string(version), learnt, asked, done));
        BOOST_TEST(done > 100U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
