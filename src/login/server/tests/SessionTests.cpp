// SPDX-License-Identifier: MIT
// The game sessions, with no network: who may play, once per account, and with a proof that serves once.
#define BOOST_TEST_MODULE cm_login_session
#include <boost/test/included/unit_test.hpp>

#include "login/protocol/MemorySources.h"
#include "login/protocol/SessionProof.h"
#include "login/server/Memory.h"
#include "login/server/Sessions.h"

#include <string>
#include <vector>

using namespace cm;
using namespace cm::login;
namespace msg = cm::link::msg;
using Verdict = msg::SessionVerdict;

namespace
{

constexpr std::int64_t now = 1'800'000'000;
constexpr std::uint64_t relay = 1;

struct World
{
    AccountMemory accounts;
    MemorySessionKeys keys;
    RealmMemory realms;
    Sessions sessions{accounts, keys, realms};
    std::vector<db::AccountImage> all;

    World()
    {
        add(7, "BOB");
        add(8, "EVE");
        realms.set({realm(1, 12340), realm(2, 8606)});
    }
    static AccountRecord bob()
    {
        AccountRecord out;
        out.id = 7;
        out.name = "BOB";
        return out;
    }
    static RealmEntry realm(std::uint32_t id, std::uint16_t build)
    {
        RealmEntry out;
        out.id = id;
        out.name = "Realm " + std::to_string(id);
        out.address = "127.0.0.1:8085";
        out.builds = {build};
        out.online = out.is_open = true;
        return out;
    }
    void add(std::uint32_t id, std::string const& name)
    {
        db::AccountImage image;
        image.record.id = id;
        image.record.name = name;
        all.push_back(image);
        accounts.load(all, {});
        login(id, name, static_cast<std::uint8_t>(id));
    }
    // Its login leaves a key.
    void login(std::uint32_t id, std::string const& name, std::uint8_t seed)
    {
        SessionKeyEntry entry;
        entry.account_id = id;
        entry.account = name;
        entry.key.fill(seed);
        entry.expires_at = now + 1000;
        keys.put(entry);
    }
    template <class F>
    void change(std::size_t at, F what)
    {
        what(all[at].record);
        accounts.load(all, {});
    }
    static msg::SessionOpen asked(std::uint64_t session, std::string const& account, std::uint8_t seed, std::uint32_t client_seed)
    {
        crypto::srp6::SessionKey key{};
        key.fill(seed);
        msg::SessionOpen out;
        out.session = session;
        out.realm = 1;
        out.client_family = "wotlk-3.3.5";
        out.build = 12340;
        out.account = account;
        out.address = "192.0.2.1";
        out.proof = make_session_proof(account, key, client_seed, 1);
        return out;
    }
    Verdict open(msg::SessionOpen const& one) { return sessions.open(relay, one, now).answer.verdict; }
};

} // namespace

BOOST_FIXTURE_TEST_CASE(a_proof_opens_a_session_once, World)
{
    auto const first = asked(1, "BOB", 7, 100);
    auto const opened = sessions.open(relay, first, now);
    BOOST_TEST((opened.answer.verdict == Verdict::ok));
    BOOST_TEST(opened.answer.account == 7U);
    BOOST_TEST((opened.answer.session_key == std::vector<std::uint8_t>(40, 7)));
    BOOST_TEST((open(first) == Verdict::ok)); // asked again, its answer lost: the same session
    BOOST_TEST(sessions.size() == 1U);
    BOOST_TEST(sessions.close({relay, 1}, now));
    BOOST_TEST(!sessions.close({relay, 1}, now));
    // Overheard, sent again: by the same relay session or another, nothing, and no key.
    for (std::uint64_t const session : {std::uint64_t{1}, std::uint64_t{2}})
    {
        auto again = first;
        again.session = session;
        auto const refused = sessions.open(relay, again, now);
        BOOST_TEST((refused.answer.verdict == Verdict::bad_proof));
        BOOST_TEST(refused.answer.session_key.empty());
    }
    BOOST_TEST((open(asked(3, "BOB", 7, 101)) == Verdict::ok));
    // One that could not be served is asked again with the same proof.
    sessions.forget({relay, 3});
    BOOST_TEST((open(asked(3, "BOB", 7, 101)) == Verdict::ok));
    // A new login, a new key: what the old one opened opens nothing.
    sessions.close({relay, 3}, now);
    login(7, "BOB", 9);
    BOOST_TEST((open(asked(4, "BOB", 7, 102)) == Verdict::bad_proof));
    BOOST_TEST((open(asked(4, "BOB", 9, 100)) == Verdict::ok));
}

// So many with one login, then it logs in again: with its new key, it begins afresh.
BOOST_FIXTURE_TEST_CASE(a_login_opens_so_many_sessions_and_no_more, World)
{
    std::uint32_t opened = 0;
    while (opened < 2000 && open(asked(1, "BOB", 7, opened)) == Verdict::ok)
    {
        ++opened;
        BOOST_REQUIRE(sessions.close({relay, 1}, now));
    }
    BOOST_TEST(opened == 512U);
    BOOST_TEST((open(asked(1, "BOB", 7, opened)) == Verdict::no_session_key));
    BOOST_TEST((open(asked(2, "EVE", 8, 1)) == Verdict::ok));
    login(7, "BOB", 9);
    BOOST_TEST((open(asked(1, "BOB", 9, 1)) == Verdict::ok));
}

BOOST_FIXTURE_TEST_CASE(who_may_not_play, World)
{
    BOOST_TEST((open(asked(1, "NOBODY", 7, 1)) == Verdict::unknown_account));
    BOOST_TEST((open(asked(1, "BOB", 6, 1)) == Verdict::bad_proof));
    keys.erase("EVE");
    BOOST_TEST((open(asked(1, "EVE", 8, 1)) == Verdict::no_session_key));
    auto other = asked(1, "BOB", 7, 2);
    other.realm = 2; // of another version
    BOOST_TEST((open(other) == Verdict::build_refused));
    other.realm = 9;
    BOOST_TEST((open(other) == Verdict::realm_closed));
    auto family = asked(1, "BOB", 7, 2);
    family.client_family = "tbc-2.4.3";
    BOOST_TEST((open(family) == Verdict::bad_proof));

    auto const refused = [&](Verdict verdict, auto what) {
        change(0, what);
        auto const answer = sessions.open(relay, asked(1, "BOB", 7, 3), now).answer;
        BOOST_TEST((answer.verdict == verdict), "expected " << link::to_string(verdict));
        BOOST_TEST(answer.session_key.empty() == (verdict == Verdict::unknown_account)); // its client reads why, encrypted
        change(0, [](AccountRecord& one) { one = bob(); });
    };
    refused(Verdict::banned, [](AccountRecord& one) { one.bans = {{now + 10}}; });
    refused(Verdict::ok, [](AccountRecord& one) { one.bans = {{now - 10}}; });
    // Its address.
    accounts.load(all, {{"192.0.2.1", now + 10}});
    BOOST_TEST((open(asked(2, "BOB", 7, 4)) == Verdict::banned));
}

BOOST_FIXTURE_TEST_CASE(what_an_account_or_a_realm_does_not_allow, World)
{
    std::uint32_t seed = 10;
    auto const refused = [&](Verdict verdict, auto what) {
        change(0, what);
        BOOST_TEST((open(asked(1, "BOB", 7, seed++)) == verdict), "expected " << link::to_string(verdict));
        change(0, [](AccountRecord& one) { one = bob(); });
        sessions.close({relay, 1}, now);
    };
    refused(Verdict::unknown_account, [](AccountRecord& one) { one.deleting = true; });
    refused(Verdict::locked_to_other_ip, [](AccountRecord& one) { one.ip_locked = true, one.locked_ip = "192.0.2.9"; });
    refused(Verdict::ok, [](AccountRecord& one) { one.ip_locked = true, one.locked_ip = "192.0.2.1"; });
    refused(Verdict::build_refused, [](AccountRecord& one) { one.clients = *AllowedClients::parse("tbc"); });
    auto closed = realm(1, 12340);
    closed.is_open = false;
    realms.set({closed});
    refused(Verdict::realm_closed, [](AccountRecord&) {});
    auto locked = realm(1, 12340);
    locked.state = RealmState::locked;
    realms.set({locked});
    refused(Verdict::realm_closed, [](AccountRecord&) {});
    refused(Verdict::ok, [](AccountRecord& one) { one.gm_level = 1; });
    auto staff = realm(1, 12340);
    staff.allowed_security = 2;
    realms.set({staff});
    refused(Verdict::realm_closed, [](AccountRecord& one) { one.gm_level = 1; });
    refused(Verdict::ok, [](AccountRecord& one) { one.gm_level = 2; });
}

BOOST_FIXTURE_TEST_CASE(an_account_has_one_session, World)
{
    BOOST_TEST((open(asked(1, "BOB", 7, 1)) == Verdict::ok));
    auto const second = sessions.open(relay, asked(2, "BOB", 7, 2), now);
    BOOST_TEST((second.answer.verdict == Verdict::unavailable));
    BOOST_REQUIRE(second.in_the_way.has_value());
    BOOST_TEST(second.in_the_way->id.session == 1U);
    BOOST_TEST((open(asked(3, "EVE", 8, 2)) == Verdict::ok));
    sessions.close({relay, 1}, now);
    BOOST_TEST((open(asked(2, "BOB", 7, 2)) == Verdict::ok)); // its proof still serves
    BOOST_TEST(sessions.size() == 2U);
}

BOOST_FIXTURE_TEST_CASE(a_relay_brings_its_sessions_back, World)
{
    BOOST_TEST((open(asked(1, "BOB", 7, 1)) == Verdict::ok));
    add(9, "JOE");
    change(2, [](AccountRecord& one) { one.bans = {{std::nullopt}}; });
    // One it holds, a new one, one that is banned, one of nobody, a second one of an account, one of a realm that is gone.
    auto const refused = sessions.adopt(relay, {{1, 1, 7, 0}, {5, 1, 8, 0}, {6, 1, 9, 0}, {8, 1, 77, 0}, {9, 1, 8, 0}, {10, 4, 7, 0}}, now);
    BOOST_TEST((refused == std::vector<std::uint64_t>{6, 8, 9, 10}));
    BOOST_TEST(sessions.size() == 2U);
    BOOST_TEST(sessions.find({relay, 5})->name == "EVE");
    BOOST_TEST(sessions.find({relay, 5})->family == "wotlk-3.3.5");
    // What it does not name any more is over.
    BOOST_TEST(sessions.adopt(relay, {{5, 1, 8, 0}}, now).empty());
    BOOST_TEST(sessions.size() == 1U);
    BOOST_TEST(sessions.ended(now).empty());
    change(1, [](AccountRecord& one) { one.bans = {{now + 5}}; });
    auto const ended = sessions.ended(now);
    BOOST_REQUIRE(ended.size() == 1U);
    BOOST_TEST((ended.front().second == msg::KickReason::banned));
}

// Silenced while he plays, then free again: the relay hears of it, once, and of nobody else.
BOOST_FIXTURE_TEST_CASE(what_changes_of_an_account_is_told, World)
{
    using Tells = Sessions::Tells;
    BOOST_TEST((open(asked(1, "BOB", 7, 1)) == Verdict::ok));
    BOOST_TEST((open(asked(2, "EVE", 8, 1)) == Verdict::ok));
    auto const mute = [this](std::optional<std::int64_t> until) { change(0, [until](AccountRecord& one) { one.muted_until = until; }); };
    mute(now + 100); // before the answer that opens the session is gone: it says it
    BOOST_TEST(sessions.changed(now).empty());
    BOOST_TEST(sessions.tell({relay, 1}, Tells::opening, now).mute_remaining_s == 100U);
    BOOST_TEST(sessions.tell({relay, 2}, Tells::opening, now).mute_remaining_s == 0U);
    BOOST_TEST(sessions.changed(now + 10).empty()); // less is left, and it ends when it was said to
    mute(now + 500);
    BOOST_TEST(sessions.changed(now + 1).empty()); // the relay would not hear it yet
    auto told = sessions.changed(now + 10);
    BOOST_REQUIRE(told.size() == 1U);
    BOOST_TEST(told[0].account == 7U);
    BOOST_TEST(told[0].mute_remaining_s == 490U);
    BOOST_TEST(sessions.changed(now + 10).empty());
    mute(std::nullopt);
    told = sessions.changed(now + 10); // at once: the session is open since long
    BOOST_REQUIRE(told.size() == 1U);
    BOOST_TEST(told[0].mute_remaining_s == 0U);
    // One that runs out by itself: the relay counted it too.
    mute(now + 20);
    BOOST_TEST(sessions.changed(now + 11).size() == 1U);
    BOOST_TEST(sessions.changed(now + 21).empty());
    mute(now + 40);
    BOOST_TEST(sessions.changed(now + 22).size() == 1U);
    // His other rights, and those of who is gone.
    change(0, [](AccountRecord& one) { one.gm_level = 2; });
    told = sessions.changed(now + 23);
    BOOST_REQUIRE(told.size() == 1U);
    BOOST_TEST(told[0].security == 2);
    BOOST_TEST(sessions.find({relay, 1})->security == 2);
    BOOST_TEST(sessions.close({relay, 1}, now));
    mute(std::nullopt);
    BOOST_TEST(sessions.changed(now + 24).empty());
}

BOOST_FIXTURE_TEST_CASE(a_full_realm_takes_masters_and_who_was_there, World)
{
    auto two = realm(1, 12340);
    two.max_players = 2;
    auto other = realm(3, 12340);
    realms.set({two, other});
    for (std::uint32_t id = 9; id < 14; ++id)
        add(id, "P" + std::to_string(id));
    auto const come = [this](std::uint64_t session, std::uint32_t id, std::uint32_t seed, std::int64_t at = now, std::uint8_t to = 1) {
        auto wanted = asked(session, all[id - 7].record.name, static_cast<std::uint8_t>(id), seed);
        wanted.realm = to;
        return sessions.open(relay, wanted, at);
    };
    BOOST_TEST((come(1, 7, 1).answer.verdict == Verdict::ok));
    BOOST_TEST((come(2, 8, 1, now, 3).answer.verdict == Verdict::ok)); // on another realm: it does not count here
    BOOST_TEST((come(3, 9, 1).answer.verdict == Verdict::ok));
    BOOST_TEST(sessions.players(1) == 2U);
    BOOST_TEST(sessions.players(3) == 1U);
    auto const refused = come(4, 10, 1);
    BOOST_TEST((refused.answer.verdict == Verdict::realm_closed));
    BOOST_TEST(refused.full);
    BOOST_TEST(!refused.answer.session_key.empty()); // he reads why
    BOOST_TEST(sessions.players(1) == 2U);
    BOOST_TEST((come(3, 9, 1).answer.verdict == Verdict::ok)); // asked again, its answer lost
    // From the other realm: no place there gives one here, and he keeps the one he has.
    auto const moves = come(5, 8, 2);
    BOOST_TEST(moves.full);
    BOOST_TEST(!moves.in_the_way.has_value());
    // A game master.
    change(4, [](AccountRecord& one) { one.gm_level = 1; });
    BOOST_TEST((come(6, 11, 1).answer.verdict == Verdict::ok));
    BOOST_TEST(sessions.players(1) == 3U);
    // His connection fell and the relay has not seen it: the old session goes, he takes its place.
    auto const again = come(7, 9, 2);
    BOOST_TEST((again.answer.verdict == Verdict::unavailable));
    BOOST_REQUIRE(again.in_the_way.has_value());
    BOOST_TEST(sessions.close(again.in_the_way->id, now));
    BOOST_TEST((come(7, 9, 2).answer.verdict == Verdict::ok));
    // It saw it, and others came meanwhile: his place is kept a while, not for ever, and on this realm only.
    BOOST_TEST(sessions.close({relay, 7}, now));
    BOOST_TEST(sessions.close({relay, 2}, now));
    BOOST_TEST(sessions.players(1) == 2U);
    sessions.purge(now + 599);
    BOOST_TEST(come(8, 8, 3, now + 1).full);
    BOOST_TEST((come(8, 9, 3, now + 599).answer.verdict == Verdict::ok));
    BOOST_TEST(sessions.close({relay, 8}, now));
    BOOST_TEST(come(9, 9, 4, now + 600).full);
    // One that was never let in keeps nothing.
    BOOST_TEST(sessions.close({relay, 1}, now));
    BOOST_TEST((come(10, 12, 1).answer.verdict == Verdict::ok));
    sessions.forget({relay, 10});
    BOOST_TEST(sessions.players(1) == 1U);
    BOOST_TEST((come(11, 13, 1).answer.verdict == Verdict::ok));
    BOOST_TEST(come(12, 12, 1).full);
    // Without a limit, everybody.
    two.max_players = 0;
    realms.set({two, other});
    BOOST_TEST((come(12, 12, 1).answer.verdict == Verdict::ok));
}

// The relay fell with all its players: each finds his place again, and nobody is counted twice.
BOOST_FIXTURE_TEST_CASE(players_are_counted_across_a_relay_that_falls, World)
{
    auto one = realm(1, 12340);
    one.max_players = 1;
    realms.set({one});
    BOOST_TEST((open(asked(1, "BOB", 7, 1)) == Verdict::ok));
    BOOST_TEST(sessions.adopt(relay, {{1, 1, 7, 0}}, now).empty());
    BOOST_TEST(sessions.players(1) == 1U);
    BOOST_TEST(sessions.adopt(relay, {}, now).empty());
    BOOST_TEST(sessions.players(1) == 0U);
    BOOST_TEST((open(asked(1, "EVE", 8, 1)) == Verdict::ok));
    BOOST_TEST((open(asked(2, "BOB", 7, 2)) == Verdict::ok));
    BOOST_TEST(sessions.players(1) == 2U);
    // The login service that starts again takes what the relay has, full or not.
    Sessions fresh{accounts, keys, realms};
    BOOST_TEST(fresh.adopt(relay, {{1, 1, 8, 0}, {2, 1, 7, 0}}, now).empty());
    BOOST_TEST(fresh.players(1) == 2U);
    // One number for two accounts, one after the other: one session.
    one.max_players = 0;
    realms.set({one});
    add(9, "JOE");
    BOOST_TEST((open(asked(2, "JOE", 9, 1)) == Verdict::ok));
    BOOST_TEST(sessions.players(1) == 2U);
    BOOST_TEST(sessions.size() == 2U);
    BOOST_TEST((open(asked(3, "BOB", 7, 3)) == Verdict::ok)); // his is gone: nothing in the way
}
