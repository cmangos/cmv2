// SPDX-License-Identifier: MIT
// How a character begins with each faction, and the titles.
#include "gamedata/Factions.h"
#include "gamedata/Named.h"
#include "gamedata/Titles.h"

#include "DataFixture.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using cm::link::Expansion;

namespace
{

Faction beginning(std::uint32_t id, std::int32_t index, std::array<std::uint32_t, 4> races, std::array<std::uint32_t, 4> classes, std::array<std::int32_t, 4> bases,
    std::array<std::uint32_t, 4> flags)
{
    return {.id = id, .index = index, .races = races, .classes = classes, .bases = bases, .flags = flags, .name = "A Faction"};
}

} // namespace

BOOST_AUTO_TEST_SUITE(factions)

BOOST_AUTO_TEST_CASE(it_begins_by_its_race_and_its_class)
{
    // As Stormwind is: the humans, the others of their side, those across.
    auto const city = beginning(72, 19, {1100, 690, 1, 0}, {}, {3100, -42000, 4000, 0}, {0x111, 6, 17, 0});
    BOOST_TEST(city.start(1, 1).base == 4000);
    BOOST_TEST(city.start(3, 1).base == 3100);
    BOOST_TEST(city.start(3, 1).flags == 0x11); // a byte, for the client
    BOOST_TEST(city.start(2, 1).base == -42000);
    BOOST_TEST(city.start(2, 1).flags == 0x06);
    BOOST_TEST(city.start(9, 1).base == 0); // of nobody's
    BOOST_TEST(city.start(9, 1).flags == 0);
    BOOST_TEST(city.start(0, 0).base == 0);
    BOOST_TEST(city.start(255, 255).base == 0);
    // The Cenarion Circle's: every class, but the druids of two races.
    auto const circle = beginning(609, 36, {1791, 40, 0, 0}, {511, 1024, 0, 0}, {0, 2000, 0, 0}, {});
    BOOST_TEST(circle.start(4, 11).base == 2000);
    BOOST_TEST(circle.start(4, 5).base == 0);
    // By the class alone.
    auto const knights = beginning(1098, 91, {}, {32, 1503, 0, 0}, {3200, 0, 0, 0}, {16, 16, 0, 0});
    BOOST_TEST(knights.start(1, 6).base == 3200);
    BOOST_TEST(knights.start(1, 1).base == 0);
    BOOST_TEST(knights.start(1, 1).flags == 16);
    // For no race and no class: nobody's, though it has a flag.
    BOOST_TEST(beginning(980, 43, {}, {}, {5, 0, 0, 0}, {8, 0, 0, 0}).start(1, 1).flags == 0);
    BOOST_TEST(beginning(980, 43, {}, {}, {5, 0, 0, 0}, {8, 0, 0, 0}).start(1, 1).base == 0);
    // Two suit: the last.
    BOOST_TEST(beginning(1, 1, {1, 1, 0, 0}, {}, {10, 20, 0, 0}, {}).start(1, 1).base == 20);
}

BOOST_AUTO_TEST_CASE(they_are_read_and_what_does_not_fit_is_none)
{
    Data const data;
    for (auto const version : versions)
    {
        data.add("dbc_faction", version,
            {{{"ID", 72}, {"ReputationIndex", 19}, {"ReputationRaceMask_0", 1100}, {"ReputationRaceMask_2", 1}, {"ReputationBase_0", 3100}, {"ReputationBase_2", 4000}, {"ReputationFlags_2", 17}},
                {{"ID", 1}, {"ReputationIndex", -1}}, {{"ID", 2}, {"ReputationIndex", 63}}, {{"ID", 3}, {"ReputationIndex", 64}}, {{"ID", 4}, {"ReputationIndex", 128}},
                {{"ID", 73}, {"ReputationIndex", 19}}});
        data.add("dbc_faction", version, {{{"ID", 72}, {"Name_lang", std::string{"Stormwind"}}}}, "enUS");
        auto client = ClientData::open(data.root(), version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const all = Factions::read(*client);
        BOOST_TEST_REQUIRE(all.has_value(), (all ? "" : all.error()));
        bool const longer = version != Expansion::classic;
        BOOST_TEST(all->most() == (longer ? 128U : 64U));
        BOOST_TEST_REQUIRE(all->find(72) != nullptr);
        BOOST_TEST(all->at(19) == all->find(72));
        BOOST_TEST(all->find(72)->start(1, 1).base == 4000);
        BOOST_TEST(all->find(73) == nullptr); // its place is taken
        BOOST_TEST(all->find(1) == nullptr);
        BOOST_TEST(all->find(5) == nullptr);
        BOOST_TEST(all->at(63) == all->find(2));
        BOOST_TEST((all->at(64) != nullptr) == longer);
        BOOST_TEST((all->find(3) != nullptr) == longer);
        BOOST_TEST(all->find(4) == nullptr);
        BOOST_TEST(all->at(128) == nullptr);
        BOOST_TEST(all->at(0xFFFFFFFF) == nullptr);
        BOOST_TEST(all->named("STORM").size() == 1U);
        BOOST_TEST(all->named("").empty());
    }
    BOOST_TEST(Factions{}.empty());
    BOOST_TEST(Factions{}.at(0) == nullptr);
}

BOOST_AUTO_TEST_CASE(a_name_whole_goes_before_a_part_of_one)
{
    Table<Title> const titles{{{.id = 1, .bit = 1, .name = "Knight %s"}, {.id = 2, .bit = 2, .name = "Knight-Captain %s"}, {.id = 3, .bit = 3, .name = "%s the Explorer"}}};
    BOOST_TEST(named(titles, "knight").size() == 2U);
    BOOST_TEST(named(titles, "knight %S").size() == 1U);
    BOOST_TEST(named(titles, "explorer").front()->id == 3U);
    BOOST_TEST(named(titles, "duke").empty());
}

// Of the real clients: CM_REAL_CLIENT_DATA, as in RealDataTests.cpp.
BOOST_AUTO_TEST_CASE(those_of_the_game)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
        return;
    struct Known
    {
        Expansion version;
        std::size_t factions;
        std::size_t titles;
    };
    for (auto const& known : {Known{Expansion::classic, 54, 0}, Known{Expansion::tbc, 75, 40}, Known{Expansion::wotlk, 105, 142}})
    {
        auto client = ClientData::open(cm::paths::from_utf8(where), known.version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const all = Factions::read(*client).value();
        std::size_t count = 0;
        for (std::uint32_t i = 0; i < all.most(); ++i)
            count += all.at(i) != nullptr ? 1U : 0U;
        BOOST_TEST(count == known.factions);
        BOOST_TEST(all.find(72)->start(1, 1).base == 4000);
        BOOST_TEST(all.find(72)->start(2, 1).base == -42000);
        BOOST_TEST(all.find(576)->start(1, 1).base == -3500); // Timbermaw Hold
        BOOST_TEST(client->read<Title>().value().size() == known.titles);
    }
}

BOOST_AUTO_TEST_SUITE_END()
