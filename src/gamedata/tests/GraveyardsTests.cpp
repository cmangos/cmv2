// SPDX-License-Identifier: MIT
#include "DataFixture.h"

#include "gamedata/Graveyards.h"

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using cm::link::Faction;

namespace
{

Graveyards three()
{
    return Graveyards{{{.id = 1, .map = 0, .x = 0, .y = 0, .z = 0}, {.id = 2, .map = 0, .x = 100, .y = 0, .z = 0}, {.id = 3, .map = 0, .x = 1000, .y = 0, .z = 0},
        {.id = 9, .map = 1, .x = 5, .y = 0, .z = 0}}};
}
std::uint32_t nearest(Graveyards const& all, std::uint32_t zone, float x, Faction side = Faction::alliance, std::uint32_t map = 0)
{
    auto const* const found = all.nearest(map, zone, x, 0, 0, side);
    return found == nullptr ? 0 : found->id;
}

} // namespace

BOOST_AUTO_TEST_SUITE(graveyards)

BOOST_AUTO_TEST_CASE(the_nearest_of_its_map)
{
    auto const all = three();
    BOOST_TEST(nearest(all, 12, 20) == 1U);
    BOOST_TEST(nearest(all, 12, 80) == 2U);
    BOOST_TEST(nearest(all, 12, 5000) == 3U);
    BOOST_TEST(nearest(all, 12, 80, Faction::horde, 1) == 9U);
    BOOST_TEST(nearest(all, 12, 80, Faction::horde, 530) == 0U);
    BOOST_TEST(nearest(Graveyards{}, 12, 80) == 0U);
    BOOST_TEST(!all.knows_whom_they_serve());
}

BOOST_AUTO_TEST_CASE(those_that_serve_its_zone_and_its_side)
{
    auto all = three();
    auto const text = "# whom they serve\n"
                      "tbc,wotlk 12 3 alliance  # far, but its own\n"
                      "* 12 2 horde\n"
                      "\n"
                      "* 40 9 both\n"
                      "* 40 777 both # the client has no such one\n";
    BOOST_TEST_REQUIRE(all.serve(text, Expansion::tbc).has_value());
    BOOST_TEST(all.knows_whom_they_serve());
    BOOST_TEST(nearest(all, 12, 20) == 3U);
    BOOST_TEST(nearest(all, 12, 20, Faction::horde) == 2U);
    BOOST_TEST(nearest(all, 40, 20) == 1U); // the one that serves this zone is on another map
    BOOST_TEST(nearest(all, 13, 20) == 1U); // nothing is said of this one
    auto of_classic = three();
    BOOST_TEST_REQUIRE(of_classic.serve(text, Expansion::classic).has_value());
    BOOST_TEST(nearest(of_classic, 12, 20) == 1U); // of the horde alone in this game: any will do
}

BOOST_AUTO_TEST_CASE(a_line_that_says_nothing)
{
    for (auto const* const line : {"tbc 12 3", "tbc 12 3 neutral", "2.4.3 12 3 both", "tbc twelve 3 both", "tbc 12 3 both more"})
    {
        auto all = three();
        BOOST_TEST_REQUIRE(all.serve("* 12 3 both", Expansion::tbc).has_value());
        auto const done = all.serve(std::string{"* 12 1 both\n"} + line, Expansion::tbc);
        BOOST_TEST_REQUIRE(!done.has_value(), line);
        BOOST_TEST(done.error().starts_with("line 2: "));
        BOOST_TEST(nearest(all, 12, 0) == 3U); // as before
    }
}

BOOST_AUTO_TEST_CASE(from_the_client)
{
    Data const data;
    for (auto const version : versions)
    {
        data.add("dbc_world_safe_locs", version, {{{"ID", 4}, {"Continent", 0}, {"Loc_0", -10500.0}, {"Loc_1", 1100.0}, {"Loc_2", 30.5}}, {{"ID", 5}, {"Continent", 36}}});
        auto client = ClientData::open(data.root(), version);
        BOOST_TEST_REQUIRE(client.has_value());
        auto const all = Graveyards::read(*client);
        BOOST_TEST_REQUIRE(all.has_value());
        auto const* const found = all->nearest(0, 40, 0, 0, 0, Faction::horde);
        BOOST_TEST_REQUIRE(found != nullptr);
        BOOST_TEST((*found == Graveyard{.id = 4, .map = 0, .x = -10500, .y = 1100, .z = 30.5F}));
    }
}

BOOST_AUTO_TEST_SUITE_END()
