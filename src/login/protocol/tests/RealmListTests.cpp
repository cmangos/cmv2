// SPDX-License-Identifier: MIT
// The realm list in both layouts, and its visibility rules.
#include <boost/test/unit_test.hpp>

#include "login/protocol/testing/TestWorld.h"

#include "login/protocol/ClientData.h"
#include "login/protocol/RealmList.h"

#include <array>
#include <string>

using namespace cm::login;
using namespace cm::login::test;

namespace
{
RealmEntry realm(std::uint32_t id, std::string name, std::uint8_t allowed_security = 0, bool online = true)
{
    RealmEntry entry;
    entry.id = id;
    entry.name = std::move(name);
    entry.address = "127.0.0.1:8085";
    entry.icon = 1;
    entry.timezone = 1;
    entry.allowed_security = allowed_security;
    entry.population = 0.5f;
    entry.builds = {5875, 8606};
    entry.online = online;
    return entry;
}

ParsedRealmList list_for(MemoryRealms const& realms, std::uint8_t gm_level, std::uint16_t build)
{
    auto const bytes = encode_realm_list(realms, RealmListViewer{1, gm_level, build});
    auto const list = decode_realm_list(bytes, family_of(build));
    if (!list.has_value())
        BOOST_FAIL(list.error());
    return *list;
}
} // namespace

BOOST_AUTO_TEST_SUITE(realm_list)

BOOST_AUTO_TEST_CASE(modern_layout)
{
    MemoryRealms realms;
    realms.add(realm(1, "Alpha"));
    realms.set_characters(1, 1, 3);
    auto const list = list_for(realms, 0, 8606);
    BOOST_TEST(list.count == 1u);
    BOOST_TEST(list.footer == 0x0010);
    auto const& entry = list.realms.at(0);
    BOOST_TEST(entry.name == "Alpha");
    BOOST_TEST(entry.address == "127.0.0.1:8085");
    BOOST_TEST(entry.icon == 1u);
    BOOST_TEST(!entry.locked);
    BOOST_TEST(entry.flags == 0);
    BOOST_TEST(entry.population == 0.5f);
    BOOST_TEST(entry.characters == 3);
    BOOST_TEST(entry.category == 1);
    BOOST_TEST(entry.id == 1);
}

BOOST_AUTO_TEST_CASE(classic_layout)
{
    MemoryRealms realms;
    realms.add(realm(1, "Alpha"));
    realms.add(realm(2, "Beta"));
    auto const list = list_for(realms, 0, 5875);
    BOOST_TEST(list.count == 2u);
    BOOST_TEST(list.footer == 0x0002);
    BOOST_TEST(list.realms.at(1).name == "Beta");
    BOOST_TEST(list.realms.at(1).id == 0); // unused byte in 1.12
}

BOOST_AUTO_TEST_CASE(offline_when_not_ready_or_build_not_served)
{
    MemoryRealms realms;
    realms.add(realm(1, "Down", 0, false));
    auto served_elsewhere = realm(2, "Wotlk");
    served_elsewhere.builds = {12340};
    realms.add(served_elsewhere);
    auto const list = list_for(realms, 0, 8606);
    BOOST_TEST(list.realms.at(0).flags == realm_flag::offline);
    BOOST_TEST(list.realms.at(1).flags == realm_flag::offline);
}

// What each state becomes for a player, a game master, and the client that has no lock.
BOOST_AUTO_TEST_CASE(the_state_of_a_realm)
{
    auto const shown = [](RealmState state, std::uint32_t players, std::uint32_t most, std::uint16_t build, std::uint8_t gm) {
        MemoryRealms realms;
        auto one = realm(1, "One");
        one.builds = {5875, 8606, 12340};
        one.flags = 0xF8; // what is left of an earlier load goes
        one.state = state;
        one.players = players;
        one.max_players = most;
        show_load(one);
        realms.add(one);
        auto const list = decode_realm_list(encode_realm_list(realms, {1, gm, build}), family_of(build));
        BOOST_REQUIRE((list && list->realms.size() == 1u));
        return list->realms.front();
    };
    constexpr std::uint8_t loads = realm_flag::recommended | realm_flag::new_realm | realm_flag::full;
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}, std::uint16_t{12340}})
        BOOST_TEST_CONTEXT("build " << build)
        {
            BOOST_TEST((shown(RealmState::normal, 0, 0, build, 0).flags & loads) == 0);
            BOOST_TEST((shown(RealmState::recommended, 0, 0, build, 0).flags & loads) == realm_flag::recommended);
            BOOST_TEST((shown(RealmState::new_realm, 0, 0, build, 0).flags & loads) == realm_flag::new_realm);
            BOOST_TEST((shown(RealmState::full, 0, 0, build, 0).flags & loads) == realm_flag::full);
            BOOST_TEST((shown(RealmState::recommended, 0, 0, build, 0).flags & loads) == 0x20); // seen on the three clients
            BOOST_TEST((shown(RealmState::new_realm, 0, 0, build, 0).flags & loads) == 0x40);
            // Its load: 0 empty, 1 half full, 2 full, and "full" said by itself, before "recommended".
            BOOST_TEST(shown(RealmState::normal, 0, 100, build, 0).population == 0.0f);
            BOOST_TEST(shown(RealmState::normal, 50, 100, build, 0).population == 1.0f);
            BOOST_TEST((shown(RealmState::normal, 99, 100, build, 0).flags & loads) == 0);
            BOOST_TEST((shown(RealmState::recommended, 100, 100, build, 0).flags & loads) == realm_flag::full);
            BOOST_TEST(shown(RealmState::normal, 100, 100, build, 0).population == 2.0f);
            BOOST_TEST(shown(RealmState::normal, usual_players / 2, 0, build, 0).population == 1.0f);
            BOOST_TEST((shown(RealmState::normal, 1'000'000, 0, build, 0).flags & loads) == 0); // no limit: never full
            BOOST_TEST(shown(RealmState::normal, 1'000'000, 0, build, 0).population == 2.0f);   // never one of the clients' own numbers

            auto const player = shown(RealmState::locked, 0, 0, build, 0);
            auto const master = shown(RealmState::locked, 0, 0, build, 1);
            bool const classic = build == 5875;
            BOOST_TEST(player.locked == !classic);
            BOOST_TEST(((player.flags & realm_flag::offline) != 0) == classic);
            BOOST_TEST(!master.locked);
            BOOST_TEST((master.flags & realm_flag::offline) == 0);
        }
}

// realm_list.hide_offline: offline realms are left out, locked ones stay (they are up, the viewer may not enter).
BOOST_AUTO_TEST_CASE(offline_realms_hidden_on_request)
{
    MemoryRealms realms;
    realms.add(realm(1, "Down", 0, false));
    auto served_elsewhere = realm(2, "Wotlk");
    served_elsewhere.builds = {12340};
    realms.add(served_elsewhere);
    realms.add(realm(3, "Up"));
    realms.add(realm(4, "Admin", 3));
    for (std::uint16_t const build : {std::uint16_t{8606}, std::uint16_t{5875}})
    {
        auto const bytes = encode_realm_list(realms, RealmListViewer{1, 2, build}, RealmListOptions{true});
        auto const list = decode_realm_list(bytes, family_of(build));
        BOOST_REQUIRE(list.has_value());
        BOOST_TEST(list->count == 2u);
        BOOST_TEST(list->realms.at(0).name == "Up");
        BOOST_TEST(list->realms.at(1).name == "Admin");
    }
}

// The count is that of the realms sent, the locked ones included.
BOOST_AUTO_TEST_CASE(hidden_and_locked_realms_count_right)
{
    MemoryRealms realms;
    realms.add(realm(1, "Public"));
    realms.add(realm(2, "Staff", 1));
    realms.add(realm(3, "Admin", 3));

    auto const player = list_for(realms, 0, 8606);
    BOOST_TEST(player.count == 1u);
    BOOST_TEST(player.realms.at(0).name == "Public");

    auto const gm = list_for(realms, 2, 8606);
    BOOST_TEST(gm.count == 3u);
    BOOST_TEST(!gm.realms.at(1).locked);
    BOOST_TEST(gm.realms.at(2).locked);

    // 1.12 has no lock: the realm shows offline.
    auto const classic_gm = list_for(realms, 2, 5875);
    BOOST_TEST(classic_gm.count == 3u);
    BOOST_TEST(classic_gm.realms.at(2).flags == realm_flag::offline);
}

BOOST_AUTO_TEST_CASE(version_shown_with_specify_build)
{
    MemoryRealms realms;
    auto entry = realm(1, "Versioned");
    entry.flags = realm_flag::specify_build;
    realms.add(entry);

    auto const modern = list_for(realms, 0, 8606);
    BOOST_REQUIRE(modern.realms.at(0).version.has_value());
    BOOST_TEST(modern.realms.at(0).version.value().major == 2);
    BOOST_TEST(modern.realms.at(0).version.value().build == 8606);

    auto const classic = list_for(realms, 0, 5875);
    BOOST_TEST(classic.realms.at(0).name == "Versioned (1,12,1)");
    BOOST_TEST(classic.realms.at(0).flags == 0); // 1.12 does not know the flag
}

// A realm the viewer's build cannot enter shows its own version.
BOOST_AUTO_TEST_CASE(version_of_a_realm_for_another_client)
{
    MemoryRealms realms;
    auto entry = realm(1, "Northgate");
    entry.flags = realm_flag::specify_build;
    entry.builds = {12340};
    realms.add(entry);

    auto const modern = list_for(realms, 0, 8606);
    BOOST_REQUIRE(modern.realms.at(0).version.has_value());
    BOOST_TEST(modern.realms.at(0).version.value().major == 3);
    BOOST_TEST(modern.realms.at(0).version.value().build == 12340);
    BOOST_TEST(modern.realms.at(0).flags == (realm_flag::specify_build | realm_flag::offline));
    BOOST_TEST(list_for(realms, 0, 5875).realms.at(0).name == "Northgate (3,3,5)");
}

// A client hides a realm of a category it does not know.
BOOST_AUTO_TEST_CASE(categories_every_client_shows)
{
    auto const category = [](std::uint16_t build, std::uint8_t timezone) { return int{realm_category(build, timezone)}; };
    for (auto const timezone : std::to_array<std::uint8_t>({0, 1, 9, 26, 37, 255}))
        BOOST_TEST(category(5875, timezone) == 1);
    for (std::uint16_t const build : {std::uint16_t{8606}, std::uint16_t{12340}})
    {
        BOOST_TEST(category(build, 0) == 1);
        BOOST_TEST(category(build, 1) == 1);
        BOOST_TEST(category(build, 9) == 9);
        BOOST_TEST(category(build, 30) == 30);
        BOOST_TEST(category(build, 38) == 1);
        BOOST_TEST(category(build, 255) == 1);
    }
    BOOST_TEST(category(8606, 31) == 1);
    BOOST_TEST(category(12340, 31) == 31);
    BOOST_TEST(category(12340, 37) == 37);
}

// The clients drop the whole list for one address of 32 bytes or one name of 256: that realm alone is left out.
BOOST_AUTO_TEST_CASE(realms_too_long_are_left_out)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}})
    {
        MemoryRealms realms;
        auto longest = realm(1, std::string(255, 'n'));
        longest.address = std::string(26, 'a') + ":8085";
        realms.add(longest);
        auto address = realm(2, "Address");
        address.address = std::string(27, 'a') + ":8085";
        realms.add(address);
        auto const name = realm(3, std::string(256, 'n'));
        realms.add(name);
        auto version = realm(4, std::string(255, 'v')); // no room for the version 1.12 needs in the name: left off
        version.flags = realm_flag::specify_build;
        realms.add(version);
        auto const list = list_for(realms, 0, build);
        BOOST_TEST((realm_problem(address) == RealmProblem::address_too_long));
        BOOST_TEST((realm_problem(name) == RealmProblem::name_too_long));
        BOOST_TEST((realm_problem(realm(5, std::string{"a\0b", 3})) == RealmProblem::nul_character));
        BOOST_TEST(!realm_problem(longest).has_value());
        BOOST_REQUIRE(list.count == 2u);
        BOOST_TEST(list.realms.at(1).name == version.name);
        BOOST_TEST(list.realms.at(0).name == longest.name);
        BOOST_TEST(list.realms.at(0).address == longest.address);
    }
}

BOOST_AUTO_TEST_CASE(unwritable_realms_are_left_out)
{
    MemoryRealms realms;
    realms.add(realm(1, std::string{"Bad\0Name", 8}));
    realms.add(realm(2, "Good"));
    auto const list = list_for(realms, 0, 8606);
    BOOST_TEST(list.count == 1u);
    BOOST_TEST(list.realms.at(0).name == "Good");
}

BOOST_AUTO_TEST_CASE(classic_count_is_capped)
{
    MemoryRealms realms;
    for (std::uint32_t id = 1; id <= 300; ++id)
        realms.add(realm(id, "R" + std::to_string(id)));
    BOOST_TEST(list_for(realms, 0, 5875).count == 255u);
    BOOST_TEST(list_for(realms, 0, 8606).count == 300u);
}

BOOST_AUTO_TEST_SUITE_END()
