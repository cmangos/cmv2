// SPDX-License-Identifier: MIT
// The characteristics of a player in a world: what its level, its spells, its outfit make of it; its health and its powers, that come back.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Vitals.h"

#include <cm/paths/Paths.h>

#include <chrono>
#include <cstdlib>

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
