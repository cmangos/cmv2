// SPDX-License-Identifier: MIT
#include "DataFixture.h"

#include "gamedata/Places.h"

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using MapKind = Places::Kind;

namespace
{

std::vector<std::string> found(Places const& places, std::string_view text)
{
    std::vector<std::string> out;
    for (auto const* const one : places.find(text))
        out.push_back(one->name + (one->flight_master ? "" : " (graveyard)"));
    return out;
}
using Names = std::vector<std::string>;

} // namespace

BOOST_AUTO_TEST_SUITE(places)

BOOST_AUTO_TEST_CASE(the_maps_and_the_names_of_the_client)
{
    Data const data;
    auto const version = Expansion::tbc;
    data.add("dbc_map", version, {{{"ID", 0}, {"Directory", "Azeroth"}, {"AreaTableID", 0}}, {{"ID", 369}, {"Directory", "DeeprunTram"}, {"AreaTableID", 2257}},
                                      {{"ID", 36}, {"Directory", "DeadminesInstance"}, {"InstanceType", 1}, {"AreaTableID", 1581}},
                                      {{"ID", 25}, {"Directory", "ScottTest"}}, {{"ID", 582}, {"Directory", "Transport176244"}}});
    data.add("dbc_area_table", version, {{{"ID", 1519}, {"ContinentID", 0}}, {{"ID", 2257}, {"ContinentID", 369}}, {{"ID", 1581}, {"ContinentID", 36}},
                                            {{"ID", 9000}, {"ContinentID", 582}}});
    data.add("dbc_taxi_nodes", version, {{{"ID", 2}, {"ContinentID", 0}, {"Pos_0", -8840.56}, {"Pos_1", 489.7}, {"Pos_2", 109.61}, {"MountCreatureID_1", 541}},
                                            {{"ID", 24}, {"ContinentID", 0}}, // nobody flies from there
                                            {{"ID", 25}, {"ContinentID", 25}, {"MountCreatureID_1", 541}}});
    data.add("dbc_taxi_nodes", version, {{{"ID", 2}, {"Name_lang", "Stormwind, Elwynn"}}, {{"ID", 24}, {"Name_lang", "Generic"}}, {{"ID", 25}, {"Name_lang", "Test"}}}, "enUS");
    data.add("dbc_taxi_nodes", version, {{{"ID", 2}, {"Name_lang", "Hurlevent, Elwynn"}}, {{"ID", 24}, {"Name_lang", "Generic"}}, {{"ID", 25}, {"Name_lang", "Test"}}}, "frFR");
    data.add("dbc_world_safe_locs", version, {{{"ID", 4}, {"Continent", 0}, {"Loc_0", -10500.0}}, {{"ID", 5}, {"Continent", 36}}});
    data.add("dbc_world_safe_locs", version, {{{"ID", 4}, {"AreaName_lang", " Westfall, Sentinel Hill "}}, {{"ID", 5}, {"AreaName_lang", "Inside"}}}, "enUS");
    auto const read = Places::read(data.root(), version);
    BOOST_REQUIRE_MESSAGE(read, (read ? "" : read.error()));
    BOOST_TEST((read->map(0).kind == MapKind::world));
    BOOST_TEST(read->map(0).zone == 0U);
    BOOST_TEST((read->map(369).kind == MapKind::world));
    BOOST_TEST(read->map(369).zone == 2257U);
    BOOST_TEST((read->map(36).kind == MapKind::instance));
    BOOST_TEST((read->map(25).kind == MapKind::none));  // an old test, without an area
    BOOST_TEST((read->map(582).kind == MapKind::none)); // the inside of a ship
    BOOST_TEST((read->map(1).kind == MapKind::none));   // not in these data
    Names names;
    for (auto const& one : read->named())
        names.push_back(one.name);
    BOOST_TEST(names == (Names{"Stormwind, Elwynn", "Westfall, Sentinel Hill", "Hurlevent, Elwynn"}), boost::test_tools::per_element());
    auto const& stormwind = read->named()[0];
    BOOST_TEST(stormwind.x == -8840.56F);
    BOOST_TEST(stormwind.y == 489.7F);
    BOOST_TEST(stormwind.z == 109.61F);
    BOOST_TEST(found(*read, "hurlevent") == Names{"Hurlevent, Elwynn"}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(without_the_client_the_continents)
{
    auto const known = [](Expansion version, std::uint32_t map) { return Places{version}.map(map).kind == MapKind::world; };
    for (auto const version : versions)
    {
        BOOST_TEST((known(version, 0) && known(version, 1)));
        BOOST_TEST(known(version, 530) == (version != Expansion::classic));
        BOOST_TEST(known(version, 571) == (version == Expansion::wotlk));
        BOOST_TEST(!known(version, 36));
        BOOST_TEST(Places{version}.find("stormwind").empty());
    }
}

BOOST_AUTO_TEST_CASE(what_a_text_stands_for)
{
    auto const one = [](std::string name, bool flight_master, std::uint32_t map = 0) {
        return Places::Named{.name = std::move(name), .map = map, .x = 0, .y = 0, .z = 0, .flight_master = flight_master};
    };
    Places const places{{}, {one("Stormwind, Elwynn", true), one("Booty Bay, Stranglethorn", true), one("Grom'gol, Stranglethorn", true),
                                one("Area 52, Netherstorm", true, 530), one("The Stormspire, Netherstorm", true, 530), one("Elwynn Forest, Stormwind", false), one("Stormwind", false),
                                one("Elwynn Forest, Goldshire", false), one("Durotar, Razor Hill", false), one("Razor Hill", false)}};
    auto const is = [&](std::string_view text, Names const& wanted) { BOOST_TEST(found(places, text) == wanted, boost::test_tools::per_element()); };
    is("stormwind", {"Stormwind, Elwynn"});      // the city, not the graveyard named so
    is(" STORMWIND ", {"Stormwind, Elwynn"});
    is("elwynn forest, stormwind", {"Elwynn Forest, Stormwind (graveyard)"});
    is("elwynn", {"Stormwind, Elwynn"});         // the part, before those that only begin so
    is("goldshire", {"Elwynn Forest, Goldshire (graveyard)"});
    is("razor hill", {"Razor Hill (graveyard)"}); // in full, before a part
    is("booty", {"Booty Bay, Stranglethorn"});
    is("strang", {"Booty Bay, Stranglethorn", "Grom'gol, Stranglethorn"});
    is("stranglethorn", {"Booty Bay, Stranglethorn", "Grom'gol, Stranglethorn"});
    is("spire", {"The Stormspire, Netherstorm"});
    is("booty bay, st", {"Booty Bay, Stranglethorn"});
    is("nowhere", {});
    is("  ", {});
    is(",", {"Stormwind, Elwynn", "Booty Bay, Stranglethorn", "Grom'gol, Stranglethorn", "Area 52, Netherstorm", "The Stormspire, Netherstorm"});
}

BOOST_AUTO_TEST_SUITE_END()
