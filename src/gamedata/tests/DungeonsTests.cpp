// SPDX-License-Identifier: MIT
#include "DataFixture.h"

#include "gamedata/Dungeons.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <tuple>

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using Lock = Dungeons::Lock;
using Type = Dungeons::Type;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::gamedata::Dungeons::Lock)

namespace
{

Values dungeon(std::int64_t id, std::int64_t min, std::int64_t max, std::int64_t type, std::int64_t group, std::int64_t flags = 3, std::int64_t map = 600)
{
    return {{"ID", id}, {"MinLevel", min}, {"MaxLevel", max}, {"TypeID", type}, {"Group_ID", group}, {"Flags", flags}, {"MapID", map},
        {"Difficulty", std::int64_t{type == 5 ? 1 : 0}}};
}

std::vector<std::uint32_t> ids(Dungeons const& dungeons, DungeonSet const& set)
{
    std::vector<std::uint32_t> out;
    for (std::size_t i = 0; i < dungeons.all().size(); ++i)
        if (set.test(i))
            out.push_back(dungeons.all()[i].id);
    return out;
}
using Ids = std::vector<std::uint32_t>;

} // namespace

BOOST_AUTO_TEST_SUITE(dungeons)

BOOST_AUTO_TEST_CASE(what_the_client_says_of_them)
{
    Data const data;
    data.add("dbc_lfg_dungeons", Expansion::wotlk,
        {dungeon(261, 69, 80, 6, 4), dungeon(202, 68, 80, 1, 4), dungeon(204, 70, 80, 1, 4), dungeon(242, 80, 83, 5, 5), dungeon(285, 78, 82, 1, 4, 15),
            dungeon(159, 80, 83, 2, 8), dungeon(58, 1, 14, 4, 0, 0, -1), dungeon(258, 15, 60, 6, 1), dungeon(4, 15, 21, 1, 1)});
    data.add("dbc_lfg_dungeon_expansion", Expansion::wotlk,
        {{{"ID", std::int64_t{1}}, {"Lfg_ID", std::int64_t{258}}, {"Expansion_level", std::int64_t{2}}, {"Hard_level_min", std::int64_t{15}}, {"Hard_level_max", std::int64_t{58}}},
            {{"ID", std::int64_t{2}}, {"Lfg_ID", std::int64_t{4}}, {"Expansion_level", std::int64_t{0}}, {"Hard_level_min", std::int64_t{1}}, {"Hard_level_max", std::int64_t{60}}}});
    auto const read = Dungeons::read(data.root());
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    auto const& all = *read;
    BOOST_TEST(ids(all, DungeonSet{}.set()) == (Ids{4, 159, 202, 204, 242, 258, 261, 285}), boost::test_tools::per_element()); // no zone

    BOOST_TEST_REQUIRE(all.place(261).has_value());
    auto const& random = all.all()[*all.place(261)];
    BOOST_TEST(random.slot() == 0x06000105U);
    BOOST_TEST((all.place_of_slot(0x06000105) == all.place(261)));
    BOOST_TEST(!all.place_of_slot(0x01000105).has_value()); // of another type
    BOOST_TEST(!all.place_of_slot(0x06000001).has_value());
    // A random one: those of its group, never one of a holiday. The others: themselves.
    BOOST_TEST(ids(all, all.stands_for(*all.place(261))) == (Ids{202, 204}), boost::test_tools::per_element());
    BOOST_TEST(ids(all, all.stands_for(*all.place(204))) == (Ids{204}), boost::test_tools::per_element());
    BOOST_TEST(all.all()[*all.place(242)].difficulty == 1U);

    // The levels of an account that has all of the game; of the others, not looked at.
    BOOST_TEST(all.all()[*all.place(258)].max_level == 58U);
    BOOST_TEST(all.all()[*all.place(4)].max_level == 21U);
    auto const why = [&](std::uint32_t id, std::uint8_t level) { return Dungeons::lock(all.all()[*all.place(id)], level); };
    BOOST_TEST(why(202, 67) == Lock::level_too_low);
    BOOST_TEST(why(202, 68) == Lock::none);
    BOOST_TEST(why(4, 21) == Lock::none);
    BOOST_TEST(why(4, 22) == Lock::level_too_high);
    BOOST_TEST(why(285, 77) == Lock::level_too_low); // its level first
    BOOST_TEST(why(285, 80) == Lock::out_of_season);
    BOOST_TEST(ids(all, all.open_to(70)) == (Ids{202, 204, 261}), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(none_is_an_error_said)
{
    BOOST_TEST(!Dungeons::read(Data{}.root()).has_value());
    BOOST_TEST(!Dungeons::read("nowhere").has_value());
}

BOOST_AUTO_TEST_CASE(more_than_there_is_room_for)
{
    std::vector<Dungeons::Dungeon> many(300);
    for (std::uint32_t i = 0; i < many.size(); ++i)
        many[i].id = 300 - i;
    Dungeons const all{std::move(many)};
    BOOST_TEST(all.all().size() == max_dungeons);
    BOOST_TEST(all.all().front().id == 1U);
}

// The real one.
BOOST_AUTO_TEST_CASE(of_the_real_client)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
        return;
    auto const read = Dungeons::read(cm::paths::from_utf8(where));
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    auto const& all = *read;
    auto const count = [&](std::uint32_t random) { return all.stands_for(*all.place(random)).count(); };
    BOOST_TEST(count(258) == 28U);
    BOOST_TEST(count(259) == 16U);
    BOOST_TEST(count(260) == 16U);
    BOOST_TEST(count(261) == 16U);
    BOOST_TEST(count(262) == 16U);
    auto const closed = [&](std::uint8_t level, Lock why) {
        return std::ranges::count_if(all.all(), [&](Dungeons::Dungeon const& one) { return Dungeons::lock(one, level) == why; });
    };
    // As the official servers said, but for two raids that came after.
    for (auto const& [level, low, high] : {std::tuple{71, 51, 34}, std::tuple{72, 50, 35}, std::tuple{73, 49, 36}})
    {
        BOOST_TEST(closed(static_cast<std::uint8_t>(level), Lock::level_too_low) == low + 2, level);
        BOOST_TEST(closed(static_cast<std::uint8_t>(level), Lock::level_too_high) == high, level);
    }
    BOOST_TEST(closed(80, Lock::out_of_season) == 4);
}

BOOST_AUTO_TEST_SUITE_END()
