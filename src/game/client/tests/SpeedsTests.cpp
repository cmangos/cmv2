// SPDX-License-Identifier: MIT
// How fast a player goes, what it gains, what it has left: the bytes of each version.
#include "game/client/packets/Speeds.h"
#include "game/client/packets/Vitals.h"

#include <boost/test/unit_test.hpp>

using namespace cm::client;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(speeds)

BOOST_AUTO_TEST_CASE(an_order_and_its_answer)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        PaceOrder const order{{.guid = 0x0105, .counter = 3}, 9.8F};
        auto const run = write_pace_order(Pace::run, order);
        Bytes const speed{0xCD, 0xCC, 0x1C, 0x41};
        Bytes const plain{0x03, 0x05, 0x01, 3, 0, 0, 0, 0xCD, 0xCC, 0x1C, 0x41};
        Bytes const with_a_byte{0x03, 0x05, 0x01, 3, 0, 0, 0, 1, 0xCD, 0xCC, 0x1C, 0x41};
        BOOST_TEST((run == (version == Expansion::classic ? plain : with_a_byte)));
        BOOST_TEST((write_pace_order(Pace::swim, order) == plain));
        BOOST_TEST(read_pace_order(Pace::run, run).value().speed == 9.8F);

        PaceAck ack{.order = order.order, .movement = {}, .speed = 9.8F};
        ack.movement.x = 5;
        ack.movement.time = 77;
        auto const said = write_pace_ack(ack);
        auto const read = read_pace_ack(said);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->order.guid == 0x0105U);
        BOOST_TEST(read->order.counter == 3U);
        BOOST_TEST(read->movement.x == 5);
        BOOST_TEST(read->speed == 9.8F);
        for (std::size_t cut = 0; cut < said.size(); ++cut)
            BOOST_TEST(!read_pace_ack(std::span{said}.first(cut)).has_value());
        auto more = said;
        more.push_back(0);
        BOOST_TEST(!read_pace_ack(more).has_value());

        // Told to the others: a movement, then the speed.
        auto const told = write_pace_told(0x0105, ack.movement, 9.8F);
        BOOST_TEST((Bytes{told.begin(), told.begin() + 3} == Bytes{0x03, 0x05, 0x01}));
        BOOST_TEST((Bytes{told.end() - 4, told.end()} == speed));
        for (auto const& one : pace_opcodes)
            BOOST_TEST(present(one.order) == (version != Expansion::classic || one.pace < Pace::flight));
    }
}

BOOST_AUTO_TEST_CASE(a_level_won)
{
    LevelUp const won{.level = 2, .health = 20, .powers = {15, 0, 0, 0, 0, 0, 0}, .attributes = {1, 0, 2, 0, 0}};
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        auto const body = write_level_up(won);
        std::size_t const powers = version == Expansion::wotlk ? 7 : 5;
        BOOST_TEST_REQUIRE(body.size() == 4 * (2 + powers + 5));
        BOOST_TEST(body[0] == 2);
        BOOST_TEST(body[4] == 20);
        BOOST_TEST(body[8] == 15);
        BOOST_TEST(body[8 + 4 * powers] == 1);
        BOOST_TEST(body[16 + 4 * powers] == 2);
    }
    BOOST_TEST((write_power_update(0x0105, 1, 300) == Bytes{0x03, 0x05, 0x01, 1, 0x2C, 0x01, 0, 0}));
}

BOOST_AUTO_TEST_CASE(experience_earned)
{
    ExperienceGain const kill{.victim = 0xF130000000000005, .total = 300, .by_a_kill = true, .without_rest = 150, .group = 1.5F};
    ExperienceGain const quest{.victim = 0, .total = 1000, .by_a_kill = false};
    Bytes const of_a_kill{5, 0, 0, 0, 0, 0, 0x30, 0xF1, 0x2C, 1, 0, 0, 0, 150, 0, 0, 0, 0, 0, 0xC0, 0x3F};
    Bytes const of_a_quest{0, 0, 0, 0, 0, 0, 0, 0, 0xE8, 3, 0, 0, 1};
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        for (auto const& [gain, bytes] : {std::pair{kill, of_a_kill}, {quest, of_a_quest}})
        {
            auto expected = bytes;
            if (version != Expansion::classic)
                expected.push_back(0);
            BOOST_TEST((write_experience_gain(gain) == expected));
        }
    }
}

BOOST_AUTO_TEST_CASE(what_a_spell_gives)
{
    Gain const gain{.target = 5, .caster = 6, .spell = 139, .amount = 50, .too_much = 8};
    Bytes const v{1, 5, 1, 6, 139, 0, 0, 0, 50, 0, 0, 0, 1};
    Bytes const t{1, 5, 1, 6, 139, 0, 0, 0, 50, 0, 0, 0, 1, 0};
    Bytes const w{1, 5, 1, 6, 139, 0, 0, 0, 50, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    Bytes const before_w{1, 5, 1, 6, 139, 0, 0, 0, 1, 0, 0, 0, 8, 0, 0, 0, 50, 0, 0, 0};
    Bytes const in_w{1, 5, 1, 6, 139, 0, 0, 0, 1, 0, 0, 0, 8, 0, 0, 0, 50, 0, 0, 0, 8, 0, 0, 0, 0, 0, 0, 0, 0};
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        BOOST_TEST((write_heal_log(gain, true) == (version == Expansion::classic ? v : version == Expansion::tbc ? t : w)));
        BOOST_TEST((write_periodic_heal_log(gain, 8) == (version == Expansion::wotlk ? in_w : before_w)));
        BOOST_TEST((write_energize_log(gain, 1) == Bytes{1, 5, 1, 6, 139, 0, 0, 0, 1, 0, 0, 0, 50, 0, 0, 0}));
        BOOST_TEST((write_periodic_energize_log(gain, 24, 0) == Bytes{1, 5, 1, 6, 139, 0, 0, 0, 1, 0, 0, 0, 24, 0, 0, 0, 0, 0, 0, 0, 50, 0, 0, 0}));
    }
}

BOOST_AUTO_TEST_SUITE_END()
