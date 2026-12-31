// SPDX-License-Identifier: MIT
// Who is there: who enters and leaves, the older news, the moves, what a map tells again.
#include <boost/test/unit_test.hpp>

#include "CoreSupport.h"

#include "social/core/Names.h"
#include "social/core/Presence.h"

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;

namespace
{

struct Fixture
{
    Presence presence{10s, 60s};
    Clock::time_point now = Clock::now();
    Presence::Changes changes;

    PresenceResult enter(std::uint64_t map, msg::PlayerPresence const& p)
    {
        return presence.enter(map, p, now, changes);
    }
    PresenceResult leave(std::uint64_t map, std::uint32_t guid, std::uint64_t epoch, msg::LeaveReason reason)
    {
        return presence.leave(map, guid, epoch, reason, now, changes);
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(presence)

BOOST_FIXTURE_TEST_CASE(entries_are_indexed_by_guid_name_and_zone, Fixture)
{
    BOOST_TEST((enter(2001, player(4211, 12, "Maria", {3001, 77}, 7)) == PresenceResult::applied));
    BOOST_TEST((enter(2001, player(4212, 13, "Bob", {3001, 78}, 3)) == PresenceResult::applied));
    BOOST_TEST(presence.size() == 2u);
    BOOST_REQUIRE(presence.find(4211) != nullptr);
    BOOST_TEST(presence.find(4211)->route.session == 77u);
    BOOST_TEST(presence.find(4211)->route.character == 4211u);
    BOOST_TEST(presence.find_name("MARIA")->guid == 4211u);
    BOOST_TEST(presence.find_name("maria")->guid == 4211u);
    BOOST_TEST(presence.find_name("Nobody") == nullptr);
    BOOST_TEST((presence.in_zone(12) == std::vector<std::uint32_t>{4211, 4212}));
    BOOST_TEST(changes.entered.size() == 2u);

    // A change of zone moves the zone index; a rename moves the name index.
    auto facts = presence.find(4211)->facts;
    facts.zone = 1519;
    facts.name = "Mariah";
    BOOST_TEST((presence.facts(2001, 4211, 7, facts) == PresenceResult::applied));
    BOOST_TEST(presence.in_zone(1519) == std::vector<std::uint32_t>{4211});
    BOOST_TEST(presence.in_zone(12) == std::vector<std::uint32_t>{4212});
    BOOST_TEST(presence.find_name("Maria") == nullptr);
    BOOST_TEST(presence.find_name("mariah")->guid == 4211u);
}

BOOST_FIXTURE_TEST_CASE(an_older_epoch_is_ignored, Fixture)
{
    BOOST_TEST((enter(2002, player(4211, 12, "Maria", {3001, 77}, 8)) == PresenceResult::applied));
    // Map A's messages of epoch 7 arrive late: ignored.
    BOOST_TEST((enter(2001, player(4211, 12, "Maria", {3001, 77}, 7)) == PresenceResult::stale));
    BOOST_TEST((leave(2001, 4211, 7, msg::LeaveReason::logout) == PresenceResult::stale));
    BOOST_TEST((presence.facts(2001, 4211, 7, {}) == PresenceResult::stale));
    BOOST_TEST(presence.find(4211)->map == 2002u);
    BOOST_TEST(presence.counters().stale == 3u);
    BOOST_TEST(changes.offline.empty());
    // Facts of an epoch never entered: ignored.
    BOOST_TEST((presence.facts(2002, 4211, 9, {}) == PresenceResult::unknown));
}

BOOST_FIXTURE_TEST_CASE(a_transfer_never_shows_the_player_offline, Fixture)
{
    enter(2001, player(4211, 12, "Maria", {3001, 77}, 7));
    // A hands over to B: Left{transfer_out} then B's Entered, in either order.
    BOOST_TEST((leave(2001, 4211, 7, msg::LeaveReason::transfer_out) == PresenceResult::applied));
    BOOST_TEST(presence.find(4211) != nullptr);
    BOOST_TEST(presence.find(4211)->in_transit);
    BOOST_TEST(presence.in_transit() == 1u);
    now += 5s;
    presence.tick(now, changes);
    BOOST_TEST(presence.find(4211) != nullptr); // still there: no "offline"
    BOOST_TEST((enter(2002, player(4211, 12, "Maria", {3001, 77}, 8)) == PresenceResult::applied));
    BOOST_TEST(!presence.find(4211)->in_transit);
    now += 20s;
    presence.tick(now, changes);
    BOOST_TEST(presence.find(4211) != nullptr);
    BOOST_TEST(changes.offline.empty());

    // B's entry first, then A's late leave: ignored, still online.
    enter(2003, player(4211, 12, "Maria", {3001, 77}, 9));
    BOOST_TEST((leave(2002, 4211, 8, msg::LeaveReason::transfer_out) == PresenceResult::stale));
    BOOST_TEST(!presence.find(4211)->in_transit);
}

BOOST_FIXTURE_TEST_CASE(a_transit_without_arrival_ends_offline, Fixture)
{
    enter(2001, player(4211, 12, "Maria", {3001, 77}, 7));
    leave(2001, 4211, 7, msg::LeaveReason::transfer_out);
    now += 9s;
    presence.tick(now, changes);
    BOOST_TEST(presence.find(4211) != nullptr);
    now += 2s;
    presence.tick(now, changes);
    BOOST_TEST(presence.find(4211) == nullptr);
    BOOST_TEST(changes.offline == std::vector<std::uint32_t>{4211});
    BOOST_TEST(presence.counters().transit_expired == 1u);
    // A late message of that epoch cannot bring it back (its tombstone).
    BOOST_TEST((enter(2001, player(4211, 12, "Maria", {3001, 77}, 7)) == PresenceResult::stale));
    BOOST_TEST(presence.find_name("Maria") == nullptr);
    // A new login (a new lease, a newer epoch) does.
    BOOST_TEST((enter(2001, player(4211, 12, "Maria", {3002, 5}, 8)) == PresenceResult::applied));
}

BOOST_FIXTURE_TEST_CASE(a_logout_is_offline_at_once, Fixture)
{
    enter(2001, player(4211, 12, "Maria", {3001, 77}, 7));
    BOOST_TEST((leave(2001, 4211, 7, msg::LeaveReason::logout) == PresenceResult::applied));
    BOOST_TEST(changes.quit == std::vector<Guid>{4211});
    BOOST_TEST(presence.find(4211) == nullptr);
    BOOST_TEST(presence.find_name("Maria") == nullptr);
    BOOST_TEST(presence.in_zone(12).empty());
    BOOST_TEST(changes.offline == std::vector<std::uint32_t>{4211});
    BOOST_TEST((leave(2001, 4211, 7, msg::LeaveReason::logout) == PresenceResult::stale));
    BOOST_TEST((leave(2001, 9999, 1, msg::LeaveReason::logout) == PresenceResult::unknown));
}

BOOST_FIXTURE_TEST_CASE(a_resync_takes_the_list_and_puts_the_missing_in_transit, Fixture)
{
    enter(2001, player(4211, 12, "Maria", {3001, 77}, 7));
    enter(2001, player(4212, 13, "Bob", {3001, 78}, 7));
    // Back: it declares Maria (now on session 80) and Carl; Bob left during the cut (or moved).
    std::vector<msg::PlayerPresence> list{player(4211, 12, "Maria", {3001, 80}, 7),
                                          player(4214, 15, "Carl", {3001, 81}, 2)};
    BOOST_TEST(presence.resync(2001, list, now, changes) == 2u);
    BOOST_TEST(presence.find(4211)->route.session == 80u);
    BOOST_TEST(presence.find(4211)->route.character == 4211u);
    BOOST_TEST(presence.find(4214) != nullptr);
    BOOST_TEST(presence.find(4212)->in_transit);
    now += 11s;
    presence.tick(now, changes);
    BOOST_TEST(presence.find(4212) == nullptr);
    BOOST_TEST(changes.offline == std::vector<std::uint32_t>{4212});
}

BOOST_AUTO_TEST_CASE(names_fold_their_case)
{
    BOOST_TEST(name_key("MaRiA") == "maria");
    BOOST_TEST(name_key("ÉLODIE") == "élodie");
    BOOST_TEST(name_key("Дмитрий") == "дмитрий");
    BOOST_TEST(normalise_name("mARIA") == "Maria");
    BOOST_TEST(normalise_name("élodie") == "Élodie");
    BOOST_TEST(clip_characters("ééé", 2) == "éé");
    BOOST_TEST(clip_characters("abc", 5) == "abc");
}

BOOST_AUTO_TEST_SUITE_END()
