// SPDX-License-Identifier: MIT
// The ways of the ships and of the elevators, on rows invented here; and on the clients' data, where one has them (CM_REAL_CLIENT_DATA): against what the
// official servers said of their ships, and where the clients said that their passengers were.
#include "gamedata/Transports.h"
#include "gamedata/tests/DataFixture.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using cm::movement::LiftPath;
using cm::movement::Point;
using cm::movement::ShipNode;
using cm::movement::ShipPath;

BOOST_AUTO_TEST_SUITE(transports)

BOOST_AUTO_TEST_CASE(read_from_the_clients_data)
{
    Data const data;
    for (auto const version : versions)
    {
        data.add("dbc_taxi_path_node", version, {{{"ID", 1}, {"PathID", 241}, {"NodeIndex", 1}, {"ContinentID", 1}, {"Loc_0", 5.5}, {"Flags", 2}, {"Delay", 60}},
            {{"ID", 2}, {"PathID", 241}, {"NodeIndex", 0}, {"ContinentID", 1}, {"Loc_1", 2.5}, {"Flags", 1}}, {{"ID", 3}, {"PathID", 242}, {"Delay", std::int64_t{0xFFFFFFFF}}}});
        data.add("dbc_transport_animation", version, {{{"ID", 86}, {"TransportID", 2074}, {"TimeIndex", 1000}, {"Pos_2", 8.0}}, {{"ID", 87}, {"TransportID", 2074}},
            {{"ID", 88}, {"TransportID", 2075}, {"TimeIndex", 7}}});
        auto client = data.open(version);
        BOOST_TEST_REQUIRE(client.has_value());
        auto const all = Transports::read(*client);
        BOOST_TEST_REQUIRE(all.has_value(), (all ? "" : all.error()));
        auto const ship = all->ship(241);
        BOOST_TEST_REQUIRE(ship.size() == 2U);
        BOOST_TEST((ship[0] == ShipNode{.map = 1, .at = {0, 2.5F, 0}, .leaps = true, .stops = false, .wait_ms = 0}));
        BOOST_TEST((ship[1] == ShipNode{.map = 1, .at = {5.5F, 0, 0}, .leaps = false, .stops = true, .wait_ms = 60000}));
        BOOST_TEST(all->ship(242)[0].wait_ms == 86'400'000U); // a day at most
        BOOST_TEST(all->ship(243).empty());
        auto const lift = all->lift(2074);
        LiftPath const path{{lift.begin(), lift.end()}};
        BOOST_TEST((path.period_ms() == 1000U && path.offset_at(500) == Point{0, 0, 4}));
        BOOST_TEST(all->lift(1).empty());
    }
}

BOOST_AUTO_TEST_CASE(the_ships_of_the_official_servers)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const read = [&](Expansion version) {
        auto client = ClientData::open(cm::paths::from_utf8(where), version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto all = Transports::read(*client);
        BOOST_TEST_REQUIRE(all.has_value(), (all ? "" : all.error()));
        return std::move(*all);
    };
    struct Ship
    {
        std::uint32_t path;
        float speed;
        float acceleration;
        std::uint32_t period_ms;
    };
    auto const periods = [&](Transports const& all, std::vector<Ship> const& ships) {
        for (auto const& one : ships)
            BOOST_TEST(ShipPath(all.ship(one.path), one.speed, one.acceleration).period_ms() == one.period_ms, one.path);
    };
    auto const classic = read(Expansion::classic);
    auto const tbc = read(Expansion::tbc);
    auto const wotlk = read(Expansion::wotlk);
    // 3.3.5a: as the servers said it, in the ship itself (GAMEOBJECT_LEVEL).
    periods(wotlk, {
        {241, 30, 1, 231236}, {302, 30, 1, 239253}, {285, 30, 1, 248990}, {292, 30, 1, 230162}, {293, 30, 1, 312317}, {967, 30, 1, 234510},
        {301, 30, 1, 315026}, {777, 30, 1, 259747}, {503, 30, 1, 238707}, {964, 15, 1, 445534}, {737, 30, 1, 214579}, {712, 30, 1, 302705},
        {727, 10, 1, 484212}, {778, 20, 1, 307953}, {799, 30, 1, 445220}, {1079, 30, 1, 502354}, {965, 21, 1, 271979}, {1221, 30, 1, 566762},
        {1095, 2, 1, 1431158}, {1094, 2, 1, 1051388}, {1248, 20, 10, 118797}, {1252, 20, 10, 115661}, {1814, 20, 10, 77527}, {1816, 20, 10, 51584},
        {1815, 20, 10, 23970}, {1817, 20, 10, 21134}, {1818, 20, 10, 82702}, {1834, 40, 5, 154573}});
    // The others, of which none said it: counted apart, by a program that finds those of 3.3.5a.
    periods(tbc, {
        {241, 30, 1, 231236}, {302, 30, 1, 239334}, {285, 30, 1, 248990}, {292, 30, 1, 230162}, {293, 30, 1, 312317}, {295, 30, 1, 241778},
        {301, 30, 1, 315026}, {777, 30, 1, 259747}, {436, 1, 1, 1208014}, {503, 30, 1, 238707}});
    periods(classic, {
        {241, 30, 1, 350818}, {302, 30, 1, 356284}, {285, 30, 1, 303463}, {292, 30, 1, 329313}, {293, 30, 1, 316251}, {295, 30, 1, 295579},
        {301, 30, 1, 333044}, {303, 30, 1, 317040}, {436, 1, 1, 1208014}});

    // A passenger: the time of its ship, where it is aboard, where it is in the world.
    struct Aboard
    {
        Expansion version;
        std::uint32_t path;
        std::uint32_t clock_ms;
        std::uint32_t map;
        Point aboard;
        Point in_world;
    };
    for (auto const& one : {
             Aboard{Expansion::tbc, 292, 745289624, 0, {-2.866992F, 8.57699203F, 6.09785128F}, {-3909.86865F, -597.856018F, 6.0978508F}},
             Aboard{Expansion::tbc, 292, 745174975, 1, {-5.6020093F, -7.96465158F, 6.09893465F}, {-4012.2002F, -4733.72021F, 6.09893465F}},
             Aboard{Expansion::tbc, 292, 745290190, 0, {-3.00213718F, 12.530324F, 7.24826574F}, {-3905.56641F, -600.15332F, 7.24826574F}},
             Aboard{Expansion::tbc, 292, 745175575, 1, {-5.70973492F, -3.77467561F, 6.09893465F}, {-4013.20605F, -4738.31494F, 6.09893417F}},
             Aboard{Expansion::tbc, 295, 903542213, 0, {5.23421335F, -11.6804571F, 11.4540462F}, {-3640.43652F, -648.834534F, 11.4540462F}},
             Aboard{Expansion::tbc, 295, 783250760, 1, {-7.33720207F, 10.6802063F, 7.46929359F}, {6287.88623F, 684.265015F, 7.46929312F}},
             Aboard{Expansion::tbc, 295, 903538933, 0, {5.38253307F, -11.340395F, 11.4540462F}, {-3586.46118F, -654.632751F, 11.4540462F}},
             Aboard{Expansion::tbc, 295, 903537906, 0, {5.80987024F, -10.4123631F, 11.4555874F}, {-3568.66235F, -651.353699F, 11.4555874F}},
             Aboard{Expansion::tbc, 295, 783272446, 1, {-7.33720207F, 10.6802063F, 7.46929359F}, {6418.58057F, 826.955139F, 7.46929359F}},
             Aboard{Expansion::tbc, 295, 903460928, 1, {-4.28918505F, -9.69150162F, 6.09780741F}, {6398.21289F, 830.029053F, 6.09780741F}},
             Aboard{Expansion::tbc, 295, 903458969, 1, {-4.96526337F, -9.04156303F, 6.09780741F}, {6399.03271F, 830.484253F, 6.09780741F}},
             Aboard{Expansion::tbc, 295, 903468824, 1, {5.63818836F, -9.58617306F, 11.450881F}, {6395.396F, 820.509216F, 11.450881F}},
             Aboard{Expansion::wotlk, 302, 140122, 0, {2.98756528F, -11.390234F, -17.9284267F}, {2008.63232F, 330.934845F, 105.84166F}},
             Aboard{Expansion::wotlk, 302, 147367, 0, {-5.46648741F, -3.95775795F, -17.6867104F}, {2058.15356F, 298.252869F, 97.843399F}},
             Aboard{Expansion::wotlk, 302, 136295, 0, {-1.99405432F, -9.24655914F, -23.7716026F}, {1991.29077F, 362.019897F, 108.098572F}},
             Aboard{Expansion::wotlk, 302, 25882, 1, {-4.23217535F, 0.281919867F, -17.9121513F}, {1317.98633F, -4653.80713F, 53.9482765F}},
             Aboard{Expansion::wotlk, 302, 26988, 1, {-12.4731207F, -4.06585217F, -16.4325638F}, {1312.87708F, -4646.01514F, 55.4278641F}},
             Aboard{Expansion::wotlk, 302, 24507, 1, {-6.30319118F, -5.55302763F, -17.590641F}, {1311.98132F, -4652.29834F, 54.2697868F}},
             Aboard{Expansion::wotlk, 285, 30321, 0, {-5.41112089F, -15.4497185F, -17.7158966F}, {-12452.9404F, 219.497681F, 31.8186913F}},
             Aboard{Expansion::wotlk, 285, 27682, 0, {-16.8974533F, -6.58179569F, -15.1567249F}, {-12464.5703F, 216.168411F, 34.3282013F}},
             Aboard{Expansion::wotlk, 285, 158602, 1, {-5.51223898F, 0.140942574F, -17.8118019F}, {1363.7915F, -4635.86914F, 54.0433159F}},
             Aboard{Expansion::wotlk, 285, 173711, 1, {-17.580904F, -7.85382223F, -14.9861383F}, {1377.25415F, -4641.40088F, 56.8735504F}},
             Aboard{Expansion::wotlk, 285, 179964, 1, {-18.112484F, -6.48413849F, -14.8534164F}, {1376.42285F, -4642.6123F, 57.0062714F}},
             Aboard{Expansion::wotlk, 285, 174297, 1, {-18.3222256F, -6.28640175F, -14.8010445F}, {1376.37781F, -4642.89697F, 57.0586433F}},
             Aboard{Expansion::wotlk, 301, 251485, 0, {1.80497658F, -6.38740826F, -17.9394951F}, {2063.01489F, 228.639923F, 99.7941284F}},
             Aboard{Expansion::wotlk, 301, 256360, 0, {6.15854836F, -4.54328585F, -23.6426239F}, {2067.65967F, 229.523422F, 94.0910034F}},
             Aboard{Expansion::wotlk, 301, 251196, 0, {3.42102003F, -6.55343103F, -17.9243603F}, {2064.55957F, 228.13649F, 99.8092651F}},
             Aboard{Expansion::wotlk, 799, 26705, 571, {-4.04263639F, 15.0897284F, 7.58807087F}, {2624.6626F, 940.785828F, 7.58807087F}},
             Aboard{Expansion::wotlk, 799, 27277, 571, {-3.57587171F, 13.8560848F, 8.92801857F}, {2625.03809F, 942.51825F, 8.92801857F}},
             Aboard{Expansion::wotlk, 799, 30422, 571, {-4.82649851F, -1.59048867F, 13.5330162F}, {2621.62061F, 958.724121F, 13.5330162F}},
             Aboard{Expansion::wotlk, 799, 72285, 571, {-4.82649851F, -1.59048867F, 13.5330162F}, {2621.64771F, 958.740784F, 13.5330162F}},
             Aboard{Expansion::wotlk, 799, 71929, 571, {-4.82649851F, -1.59048867F, 13.5330162F}, {2621.64771F, 958.740784F, 13.5330162F}},
             Aboard{Expansion::wotlk, 799, 72430, 571, {-4.82649851F, -1.59048867F, 13.5330162F}, {2621.64771F, 958.740784F, 13.5330162F}},
             Aboard{Expansion::wotlk, 1221, 101101, 1, {-12.169692F, -9.27688885F, -16.5081196F}, {-1038.02917F, 364.919647F, 133.890976F}},
             Aboard{Expansion::wotlk, 1221, 115335, 1, {-7.07466507F, -8.81878471F, -21.9755268F}, {-1136.93982F, 340.020386F, 125.262344F}},
             Aboard{Expansion::wotlk, 1221, 115501, 1, {-7.87345982F, -7.9690671F, -21.973217F}, {-1140.43372F, 339.743744F, 125.154709F}},
             Aboard{Expansion::wotlk, 1221, 65135, 1, {0.561205864F, -4.6463933F, -23.7301025F}, {-1025.68274F, 371.253998F, 126.682632F}},
             Aboard{Expansion::wotlk, 1221, 66306, 1, {0.561205864F, -4.6463933F, -23.7301025F}, {-1025.68274F, 371.253998F, 126.682632F}},
             Aboard{Expansion::wotlk, 1221, 80838, 1, {8.3340807F, -10.3388615F, -23.6039486F}, {-1017.22272F, 366.644165F, 126.808784F}}})
    {
        auto const ship = ShipPath{(one.version == Expansion::tbc ? tbc : wotlk).ship(one.path), 30, 1}.at(one.clock_ms);
        BOOST_TEST(ship.map == one.map);
        float const c = std::cos(ship.facing);
        float const s = std::sin(ship.facing);
        Point const is{ship.at.x + one.aboard.x * c - one.aboard.y * s, ship.at.y + one.aboard.x * s + one.aboard.y * c, ship.at.z + one.aboard.z};
        BOOST_TEST(cm::movement::distance(is, one.in_world) < 0.03, one.path << " at " << one.clock_ms << ": " << cm::movement::distance(is, one.in_world));
    }
}

BOOST_AUTO_TEST_SUITE_END()
