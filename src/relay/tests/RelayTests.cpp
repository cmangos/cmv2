// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_relay
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "Bench.h"

#include <random>

using namespace cm::relay;
using namespace cm::relay::test;

namespace
{

constexpr std::uint8_t failed = 0; // why a character does not enter
constexpr std::uint8_t no_world = 1;
constexpr std::uint8_t no_character = 5;

template <class F>
void in_each_version(F test)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
            test(version);
}

std::string account_of(Expansion version, std::string const& name = "bob")
{
    return name + std::to_string(static_cast<int>(version));
}

} // namespace

BOOST_AUTO_TEST_SUITE(relay)

BOOST_AUTO_TEST_CASE(three_versions_come_through_one_port_each_to_its_realm)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        bench.account(account_of(version));
        auto player = bench.player(version, account_of(version));
        auto const realms = player.realms();
        BOOST_REQUIRE(realms.has_value());
        auto const entry = player.enter();
        BOOST_REQUIRE((entry.code == ResponseCode::AUTH_OK));
        BOOST_TEST(entry.expansion == static_cast<int>(version));
        BOOST_TEST(entry.addons == 2U);
        BOOST_TEST(player.challenge_size == 40U); // as long as 3.3.5a's, which the others read the beginning of
        auto const list = player.list();
        BOOST_REQUIRE(list.has_value());
        BOOST_TEST(list->empty());
        BOOST_TEST(bench.sessions() == 1);
        auto const status = bench.relay_status();
        for (auto const& realm : status.at("realms").as_array())
            BOOST_TEST(realm.at("at_characters").as_int64() == (realm.at("realm").as_int64() == realm_of(version) ? 1 : 0));
        player.send(Opcode::CMSG_PING, cm::client::write(cm::client::Ping{7, 20}));
        BOOST_TEST((player.wait_for(Opcode::SMSG_PONG) == Bytes{7, 0, 0, 0}));
        player.leave();
        BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
    });
}

BOOST_AUTO_TEST_CASE(a_character_is_made_listed_and_deleted)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        BOOST_TEST((player.create(maria("mARIA")) == ResponseCode::CHAR_CREATE_SUCCESS));
        auto list = player.list().value();
        BOOST_REQUIRE(list.size() == 1U);
        auto const& one = list.front();
        BOOST_TEST(one.name == "Maria");
        BOOST_TEST(one.race == 1);
        BOOST_TEST(one.skin == 1);
        BOOST_TEST(one.hair_colour == 2);
        BOOST_TEST(one.zone == 12U);
        BOOST_TEST(one.map == 0U);
        BOOST_TEST(one.x == -8949.95F);
        BOOST_TEST(one.first_login);
        BOOST_TEST(one.level == (version == Expansion::wotlk ? 1 : 0)); // 3.3.5a would show the 0
        BOOST_TEST(one.items[3].display == 9891U); // what it will wear: it has nothing yet
        BOOST_TEST(one.items[6].display == 9892U);
        // The list of the realms says it, once the login service heard it from the store: the player's answer did not wait for that.
        BOOST_TEST(eventually([&] {
            auto const realms = player.realms();
            return realms && std::ranges::any_of(realms->realms, [&](auto const& realm) {
                return realm.name.ends_with(cm::link::to_string(version)) && realm.characters == 1;
            });
        }));

        BOOST_TEST(player.play(one.guid) == no_world);
        BOOST_TEST(player.play(one.guid + 1000) == no_character);
        BOOST_TEST((player.remove(one.guid) == ResponseCode::CHAR_DELETE_SUCCESS));
        BOOST_TEST(player.list().value().empty());
        BOOST_TEST(player.play(one.guid) == no_character);
        BOOST_TEST((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS)); // its name is free
    });
}

BOOST_AUTO_TEST_CASE(a_character_that_may_not_be_is_refused_for_what_it_is)
{
    Bench bench;
    bench.account("other");
    in_each_version([&](Expansion version) {
        bench.ok("char.reserve", {{"name", "Admin"}, {"realm", realm_of(version)}});
        auto player = bench.at_screen(version, account_of(version));
        auto const refused = [&](ResponseCode code, auto change) {
            auto wanted = maria("Zoe");
            change(wanted);
            BOOST_TEST((player.create(wanted) == code), "expected " << cm::client::to_string(code));
        };
        refused(ResponseCode::CHAR_NAME_NO_NAME, [](auto& one) { one.name = ""; });
        refused(ResponseCode::CHAR_NAME_TOO_SHORT, [](auto& one) { one.name = "Z"; });
        refused(ResponseCode::CHAR_NAME_TOO_LONG, [](auto& one) { one.name = "Zoezoezoezoez"; });
        refused(ResponseCode::CHAR_NAME_INVALID_CHARACTER, [](auto& one) { one.name = "Zo3"; });
        refused(ResponseCode::CHAR_NAME_INVALID_CHARACTER, [](auto& one) { one.name = "Zo\xFF"; });
        refused(ResponseCode::CHAR_NAME_MIXED_LANGUAGES, [](auto& one) { one.name = "Zo\xD0\x96"; });
        refused(ResponseCode::CHAR_NAME_RESERVED, [](auto& one) { one.name = "Admin"; });
        refused(ResponseCode::CHAR_CREATE_FAILED, [](auto& one) { one.race = 9; });
        refused(ResponseCode::CHAR_CREATE_FAILED, [](auto& one) { one.race = 2, one.class_id = 8; });
        refused(ResponseCode::CHAR_CREATE_FAILED, [](auto& one) { one.gender = 2; });
        refused(ResponseCode::CHAR_CREATE_FAILED, [](auto& one) { one.skin = 9; });
        BOOST_TEST(bench.characters(version).empty());
        auto taken = bench.at_screen(version, account_of(version, "eve"));
        BOOST_TEST((taken.create(maria("Zoe")) == ResponseCode::CHAR_CREATE_SUCCESS));
        refused(ResponseCode::CHAR_CREATE_NAME_IN_USE, [](auto&) {});
        // Ten, and no more.
        for (char letter = 'a'; letter < 'k'; ++letter)
            BOOST_TEST((player.create(maria(std::string{"Za"} + letter)) == ResponseCode::CHAR_CREATE_SUCCESS));
        refused(ResponseCode::CHAR_CREATE_SERVER_LIMIT, [](auto& one) { one.name = "Zak"; });
        BOOST_TEST(player.list().value().size() == 10U);
    });
}

BOOST_AUTO_TEST_CASE(who_may_not_play_is_told_why)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto const name = account_of(version);
        bench.account(name);
        auto player = bench.player(version, name);
        BOOST_TEST((player.enter({.encrypted = false, .wrong_proof = true}).code == ResponseCode::AUTH_FAILED));
        // Of another version than the realms of this port; of none.
        BOOST_TEST((player.enter({.encrypted = false, .build = 9999}).code == ResponseCode::AUTH_VERSION_MISMATCH));
        // Banned after its login: it reads why.
        bench.ok("ban.account", {{"name", name}, {"duration", "permanent"}, {"reason", "test"}});
        BOOST_TEST((player.enter().code == ResponseCode::AUTH_BANNED));
        bench.ok("ban.lift", {{"kind", "account"}, {"target", name}});
        BOOST_TEST((player.enter({.client_seed = 78}).code == ResponseCode::AUTH_OK));
        // Its realm closed, or kept for the game masters.
        bench.ok("realm.set", {{"realm", std::to_string(realm_of(version))}, {"allowed_security", 2}});
        BOOST_TEST((player.enter({.client_seed = 79}).code == ResponseCode::AUTH_UNAVAILABLE));
        bench.ok("realm.set", {{"realm", std::to_string(realm_of(version))}, {"allowed_security", 0}});
        BOOST_TEST((player.enter({.client_seed = 80}).code == ResponseCode::AUTH_OK));
        BOOST_TEST(player.list().has_value());
    });
}

// Where 3.3.5a's clients are awaited too, the relay's seed is no surprise to the others: what was overheard must open nothing.
BOOST_AUTO_TEST_CASE(a_proof_is_good_once)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        bench.account(account_of(version));
        auto player = bench.player(version, account_of(version));
        auto const first = player.enter();
        BOOST_REQUIRE((first.code == ResponseCode::AUTH_OK));
        BOOST_TEST((first.seed == 1) == (version != Expansion::wotlk));
        auto const overheard = player.last_session;
        cm::login::test::Wire thief{bench.game_port()};
        auto const challenge = thief.read_until([](auto const came) { return came.size() >= 44; });
        BOOST_TEST(challenge.size() == 44U);
        thief.send(overheard);
        cm::login::test::Bytes said;
        BOOST_TEST(thief.wait_closed(20s, &said));
        BOOST_REQUIRE(said.size() == 5U); // in clear: a refusal, and nothing of the account
        BOOST_TEST(said[4] == 0x0D);
        // The player is still there.
        BOOST_TEST(player.list().has_value());
        // And comes back, from the list of the realms, with a new one.
        BOOST_TEST((player.enter({.client_seed = 1234}).code == ResponseCode::AUTH_OK));
    });
}

BOOST_AUTO_TEST_CASE(without_a_realm_of_3_3_5a_the_challenge_is_that_of_the_others)
{
    Bench bench{{.realms = {Expansion::classic, Expansion::tbc}}};
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        bench.account(account_of(version));
        auto player = bench.player(version, account_of(version));
        auto const entry = player.enter();
        BOOST_TEST((entry.code == ResponseCode::AUTH_OK));
        BOOST_TEST(player.challenge_size == 4U);
        BOOST_TEST(entry.seed != 1U);
    }
}

// A client that is answered before its next image never sees the answer.
BOOST_AUTO_TEST_CASE(the_answer_leaves_the_client_the_time_to_wait_for_it)
{
    BOOST_TEST((RelayTimes{}.answer >= 200ms));
    Bench bench{{.times = {.proof = 10s, .answer = 300ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}}};
    bench.account("bob");
    auto player = bench.player(Expansion::wotlk, "bob");
    auto const before = std::chrono::steady_clock::now();
    BOOST_TEST((player.enter().code == ResponseCode::AUTH_OK));
    BOOST_TEST((std::chrono::steady_clock::now() - before >= 300ms));
    // Gone meanwhile: its session is closed all the same.
    BOOST_TEST((player.enter({.client_seed = 2, .wait = 50ms}).code == std::nullopt));
    player.leave();
    BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
}

// Its session is open already, and it was not told yet.
BOOST_AUTO_TEST_CASE(a_client_that_leaves_before_its_answer_leaves_no_session)
{
    Bench bench{{.times = {.proof = 10s, .answer = 3s, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}}};
    bench.account("bob");
    auto player = bench.player(Expansion::wotlk, "bob");
    BOOST_TEST(!player.enter({.wait = 300ms}).code.has_value());
    BOOST_TEST(eventually([&] { return bench.sessions() == 1; }, 2s));
    player.leave();
    BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
}

BOOST_AUTO_TEST_CASE(an_account_plays_once)
{
    Bench bench;
    auto first = bench.at_screen(Expansion::tbc, "bob");
    // Elsewhere, and in another version: the older one is sent away first.
    auto second = bench.player(Expansion::wotlk, "bob");
    BOOST_TEST((second.enter().code == ResponseCode::AUTH_OK));
    BOOST_TEST(first.is_closed());
    BOOST_TEST(second.list().has_value());
    BOOST_TEST(bench.sessions() == 1);
    // Banned, deleted: sent away.
    bench.ok("ban.account", {{"name", "bob"}, {"duration", "permanent"}, {"reason", "test"}});
    BOOST_TEST(second.is_closed());
    BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
}

// The second comes while the answer to the first is held: neither the relay nor the login service forgets it.
BOOST_AUTO_TEST_CASE(two_that_come_at_once_with_one_account_are_not_both_in)
{
    Bench bench{{.times = {.proof = 10s, .answer = 200ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}}};
    in_each_version([&](Expansion version) {
        auto const name = account_of(version);
        bench.account(name);
        auto first = bench.player(version, name);
        auto entry = std::async(std::launch::async, [&] { return first.enter(); });
        std::this_thread::sleep_for(50ms);
        auto second = bench.player(version, name); // another login: another key
        BOOST_TEST((second.enter().code == ResponseCode::AUTH_OK));
        auto const code = entry.get().code;
        BOOST_TEST((code != ResponseCode::AUTH_OK || first.is_closed(5s)));
        BOOST_TEST(bench.relay_status().at("clients").at("at_characters").as_int64() == 1);
        BOOST_TEST(bench.sessions() == 1);
        BOOST_TEST(second.list().has_value());
        second.leave();
        BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
    });
}

BOOST_AUTO_TEST_CASE(a_name_that_no_account_has_is_not_written_in_the_logs)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        for (std::string const name : {"\nFORGED", "A\x1b[2JB", "A\xC2\x9BJ", "A\xFF"})
        {
            cm::login::test::Wire wire{bench.game_port()};
            BOOST_TEST(wire.read_until([](auto const came) { return came.size() >= 44; }).size() == 44U);
            cm::client::VersionOf const scope{version};
            cm::client::AuthSession session;
            session.build = build_of(version);
            session.account = name;
            wire.send(cm::client::client_packet(Opcode::CMSG_AUTH_SESSION, cm::client::write(session), nullptr).value());
            cm::login::test::Bytes said;
            BOOST_TEST(wire.wait_closed(20s, &said));
            BOOST_REQUIRE(said.size() == 5U);
            BOOST_TEST(said[4] == 0x15); // unknown
        }
    });
    auto const log = bench.log();
    BOOST_TEST(!log.contains("FORGED"));
    BOOST_TEST(!log.contains('\x1b'));
    BOOST_TEST(!log.contains("\xC2\x9B"));
}

// Whoever only holds places loses them to those who come from the same address.
BOOST_AUTO_TEST_CASE(places_that_are_held_are_taken_back)
{
    Bench bench{{.times = {.proof = 60s, .held = 0ms, .answer = 0ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}, .exempt_loopback = false}};
    using cm::login::test::Wire;
    auto const greeted = [](Wire& one) { return one.read_until([](auto const came) { return came.size() >= 44; }, 5s).size() == 44; };
    std::vector<Wire> held;
    for (std::size_t i = 0; i < max_unproven_per_address; ++i)
        BOOST_TEST(greeted(held.emplace_back(bench.game_port())));
    BOOST_TEST(bench.relay_status().at("clients").at("open").as_int64() == std::int64_t{max_unproven_per_address});
    // More from there: the first goes, the new one is served.
    BOOST_TEST(greeted(held.emplace_back(bench.game_port())));
    BOOST_TEST(held.front().wait_closed(5s));
    BOOST_TEST(bench.relay_status().at("clients").at("open").as_int64() == std::int64_t{max_unproven_per_address});
}

// Players behind one address, all at once and slow: none pushes another out.
BOOST_AUTO_TEST_CASE(many_players_come_at_once_behind_one_address)
{
    Bench bench{{.times = {.proof = 60s, .held = 60s, .answer = 0ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}, .exempt_loopback = false}};
    using cm::login::test::Wire;
    std::vector<Wire> slow;
    for (std::size_t i = 0; i < max_unproven_per_address; ++i)
        BOOST_TEST(slow.emplace_back(bench.game_port()).read_until([](auto const came) { return came.size() >= 44; }, 5s).size() == 44U);
    std::vector<Player> players;
    for (std::size_t i = 0; i < max_unproven_per_address + 10; ++i)
    {
        auto const name = "p" + std::to_string(i);
        bench.account(name);
        players.push_back(bench.player(Expansion::tbc, name));
    }
    std::vector<std::future<bool>> entries;
    for (auto& player : players)
        entries.push_back(std::async(std::launch::async, [&] { return player.enter().code == ResponseCode::AUTH_OK; }));
    BOOST_TEST(static_cast<std::size_t>(std::ranges::count_if(entries, [](auto& entry) { return entry.get(); })) == players.size());
    BOOST_TEST(bench.relay_status().at("clients").at("open").as_int64() == std::int64_t{max_unproven_per_address * 2 + 10});
}

BOOST_AUTO_TEST_CASE(a_character_that_must_be_renamed_is_renamed)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        BOOST_REQUIRE((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
        BOOST_REQUIRE((player.create(maria("Kira")) == ResponseCode::CHAR_CREATE_SUCCESS));
        auto const guid = player.list().value().front().guid;
        BOOST_TEST((player.rename(guid, "Zoe").code == ResponseCode::CHAR_NAME_FAILURE)); // nobody asked for it
        BOOST_TEST(bench.ok("char.ask_name", {{"character", "Maria"}, {"realm", realm_of(version)}}).at("already").as_bool() == false);
        auto const before = player.list().value();
        BOOST_TEST((before.front().flags & cm::client::char_flags::rename) != 0U);
        BOOST_TEST((before.back().flags & cm::client::char_flags::rename) == 0U);
        BOOST_TEST(player.play(guid) == failed); // not under this name
        BOOST_TEST((player.rename(guid, "Kira").code == ResponseCode::CHAR_CREATE_NAME_IN_USE));
        BOOST_TEST((player.rename(guid, "Maria").code == ResponseCode::CHAR_CREATE_NAME_IN_USE));
        BOOST_TEST((player.rename(guid, "Z").code == ResponseCode::CHAR_NAME_TOO_SHORT));
        BOOST_TEST((player.rename(guid + 1000, "Zoe").code == ResponseCode::CHAR_NAME_FAILURE));
        BOOST_TEST((player.rename(guid, "zOE") == cm::client::CharRenamed{ResponseCode::RESPONSE_SUCCESS, {guid, "Zoe"}}));
        BOOST_TEST(player.play(guid) == no_world);
        auto const after = player.list().value();
        BOOST_TEST(after.front().name == "Zoe");
        BOOST_TEST((after.front().flags & cm::client::char_flags::rename) == 0U);
        BOOST_TEST((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS)); // the old name is free
    });
}

// From the question to the answer, nothing else is done of a character; and every question has its answer.
BOOST_AUTO_TEST_CASE(a_character_is_locked_until_the_store_has_answered)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        BOOST_REQUIRE((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
        auto const guid = player.list().value().front().guid;
        bench.ok("char.ask_name", {{"character", "Maria"}, {"realm", realm_of(version)}});
        BOOST_REQUIRE(player.list().has_value());
        bench.hold_answers(true);
        player.send(Opcode::CMSG_CHAR_RENAME, cm::client::write(cm::client::CharRename{guid, "Zoe"}));
        BOOST_TEST(eventually([&] { return bench.characters(version).front().at("name").as_string() == "Zoe"; })); // written, not confirmed
        BOOST_TEST(player.play(guid) == failed);
        BOOST_TEST((player.rename(guid, "Lea").code == ResponseCode::CHAR_NAME_FAILURE));
        BOOST_TEST((player.remove(guid) != ResponseCode::CHAR_DELETE_SUCCESS));
        BOOST_TEST((player.create(maria("Lea")) == ResponseCode::CHAR_CREATE_ERROR));
        player.send(Opcode::CMSG_CHAR_ENUM); // waits
        bench.hold_answers(false);
        BOOST_TEST((player.read_renamed() == cm::client::CharRenamed{ResponseCode::RESPONSE_SUCCESS, {guid, "Zoe"}}));
        auto const list = player.read_list().value();
        BOOST_REQUIRE(list.size() == 1U);
        BOOST_TEST(list.front().name == "Zoe");
        BOOST_TEST(player.play(guid) == no_world);
        // Being deleted, it does not enter either.
        bench.hold_answers(true);
        player.send(Opcode::CMSG_CHAR_DELETE, cm::client::write_char_delete(guid));
        BOOST_TEST(player.play(guid) == failed);
        bench.hold_answers(false);
        BOOST_TEST((player.result(Opcode::SMSG_CHAR_DELETE) == ResponseCode::CHAR_DELETE_SUCCESS));
        BOOST_TEST(player.play(guid) == no_character);
    });
}

// A list of before a change, taken for one of after it, would hide what became of the change: its answer would never come.
BOOST_AUTO_TEST_CASE(a_list_never_shows_what_was_before_a_change)
{
    Bench bench;
    auto player = bench.at_screen(Expansion::wotlk, "bob");
    auto const made = [&] {
        BOOST_REQUIRE((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
        return player.list().value().front().guid;
    };
    // Both wait for the store, and are asked again each in its time: the list may be the first ready, one time out of two.
    for (int i = 0; i < 8; ++i)
    {
        auto const guid = made();
        bench.cut();
        std::this_thread::sleep_for(20ms);
        player.send(Opcode::CMSG_CHAR_DELETE, cm::client::write_char_delete(guid));
        std::this_thread::sleep_for(std::chrono::milliseconds{5 + i});
        player.send(Opcode::CMSG_CHAR_ENUM);
        BOOST_TEST((player.result(Opcode::SMSG_CHAR_DELETE) == ResponseCode::CHAR_DELETE_SUCCESS));
        BOOST_TEST(player.read_list().value().empty());
    }
    // Asked before the change, answered once the change began.
    auto const guid = made();
    bench.hold_answers(true);
    player.send(Opcode::CMSG_CHAR_ENUM);
    std::this_thread::sleep_for(100ms); // read there
    player.send(Opcode::CMSG_CHAR_DELETE, cm::client::write_char_delete(guid));
    BOOST_TEST(eventually([&] { return bench.characters(Expansion::wotlk).empty(); }));
    bench.hold_answers(false);
    BOOST_TEST((player.result(Opcode::SMSG_CHAR_DELETE) == ResponseCode::CHAR_DELETE_SUCCESS));
    BOOST_TEST(player.read_list().value().empty());
}

// Each moment at which an answer may be lost: before the store heard, once it has written, for good.
BOOST_AUTO_TEST_CASE(a_link_that_falls_makes_no_character_twice)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        // Not heard.
        bench.hold_questions(true);
        player.send(Opcode::CMSG_CHAR_CREATE, cm::client::write(maria()));
        std::this_thread::sleep_for(100ms);
        BOOST_TEST(bench.characters(version).empty());
        bench.cut();
        bench.hold_questions(false);
        BOOST_TEST((player.result(Opcode::SMSG_CHAR_CREATE) == ResponseCode::CHAR_CREATE_SUCCESS));
        BOOST_TEST(bench.characters(version).size() == 1U);
        // Written, its answer lost.
        for (auto const& name : {"Kira", "Zoe"})
        {
            bench.hold_answers(true);
            player.send(Opcode::CMSG_CHAR_CREATE, cm::client::write(maria(name)));
            auto const size = bench.characters(version).size() + 1;
            BOOST_TEST(eventually([&] { return bench.characters(version).size() >= 2 && bench.characters(version).size() >= size - 1; }));
            bench.cut();
            bench.hold_answers(false);
            BOOST_TEST((player.result(Opcode::SMSG_CHAR_CREATE) == ResponseCode::CHAR_CREATE_SUCCESS));
        }
        BOOST_TEST(bench.characters(version).size() == 3U);
        auto const list = player.list().value();
        BOOST_REQUIRE(list.size() == 3U);
        // The same of a deletion, and of a name.
        bench.hold_answers(true);
        player.send(Opcode::CMSG_CHAR_DELETE, cm::client::write_char_delete(list[0].guid));
        BOOST_TEST(eventually([&] { return bench.characters(version).size() == 2; }));
        bench.cut();
        bench.hold_answers(false);
        BOOST_TEST((player.result(Opcode::SMSG_CHAR_DELETE) == ResponseCode::CHAR_DELETE_SUCCESS));
        bench.ok("char.ask_name", {{"character", "Kira"}, {"realm", realm_of(version)}});
        BOOST_REQUIRE(player.list().has_value());
        bench.hold_answers(true);
        player.send(Opcode::CMSG_CHAR_RENAME, cm::client::write(cm::client::CharRename{list[1].guid, "Maria"}));
        BOOST_TEST(eventually([&] { return bench.characters(version).front().at("name").as_string() == "Maria"; }));
        bench.cut();
        bench.hold_answers(false);
        BOOST_TEST((player.read_renamed() == cm::client::CharRenamed{ResponseCode::RESPONSE_SUCCESS, {list[1].guid, "Maria"}}));
    });
}

BOOST_AUTO_TEST_CASE(the_store_falls_and_comes_back)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        bench.stop_store();
        BOOST_TEST(eventually([&] { return bench.open_realms() == 0; }));
        // Nobody new comes in meanwhile, nor is sent away: they wait.
        bench.account(account_of(version, "eve"));
        auto late = bench.player(version, account_of(version, "eve"));
        auto entry = std::async(std::launch::async, [&] { return late.enter(); });
        player.send(Opcode::CMSG_CHAR_CREATE, cm::client::write(maria()));
        std::this_thread::sleep_for(200ms);
        bench.start_store();
        BOOST_TEST((player.result(Opcode::SMSG_CHAR_CREATE) == ResponseCode::CHAR_CREATE_SUCCESS));
        BOOST_TEST(player.list().value().size() == 1U);
        BOOST_TEST((entry.get().code == ResponseCode::AUTH_OK));
        BOOST_TEST(eventually([&] { return bench.open_realms() == 3; }));
        // During a list.
        bench.stop_store();
        player.send(Opcode::CMSG_CHAR_ENUM);
        std::this_thread::sleep_for(100ms);
        bench.start_store();
        BOOST_TEST(player.read_list().value().size() == 1U);
    });
}

// The store does not come back in time: the client is told, and nothing is done of the character until what became of it is known.
BOOST_AUTO_TEST_CASE(an_answer_that_never_comes_is_a_failure_and_the_lock_stays)
{
    Bench bench{{.times = {.proof = 10s, .answer = 0ms, .opening = 1s, .screen = 1s, .request = 400ms, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms}}};
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        BOOST_REQUIRE((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
        auto const guid = player.list().value().front().guid;
        bench.ok("char.ask_name", {{"character", "Maria"}, {"realm", realm_of(version)}});
        BOOST_REQUIRE(player.list().has_value());
        bench.hold_answers(true);
        BOOST_TEST((player.rename(guid, "Zoe").code == ResponseCode::CHAR_NAME_FAILURE)); // told late, and not that it was done
        BOOST_TEST(bench.characters(version).front().at("name").as_string() == "Zoe");
        BOOST_TEST(player.play(guid) == failed);
        BOOST_TEST((player.rename(guid, "Lea").code == ResponseCode::CHAR_NAME_FAILURE));
        BOOST_TEST(!player.list().has_value()); // it failed, and says so
        bench.hold_answers(false);
        // The truth, by itself: nobody asked for anything.
        BOOST_TEST(eventually([&] { return player.play(guid) == no_world; }));
        BOOST_TEST(player.list().value().front().name == "Zoe");
        BOOST_TEST((player.remove(guid) == ResponseCode::CHAR_DELETE_SUCCESS));
    });
    // Nor does anyone come in whom the store does not know.
    bench.account("eve");
    auto late = bench.player(Expansion::wotlk, "eve");
    bench.stop_store();
    BOOST_TEST((late.enter().code == ResponseCode::AUTH_UNAVAILABLE));
}

BOOST_AUTO_TEST_CASE(the_login_service_falls_and_nobody_leaves)
{
    Bench bench;
    auto player = bench.at_screen(Expansion::wotlk, "bob");
    auto other = bench.at_screen(Expansion::classic, "eve");
    bench.stop_login();
    BOOST_TEST((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS)); // the store is asked, not the login service
    bench.start_login();
    BOOST_TEST(eventually([&] { return bench.sessions() == 2; }));
    BOOST_TEST(player.list().value().size() == 1U);
    BOOST_TEST(eventually([&] { return bench.open_realms() == 3; }));
    // Its login is forgotten there: from the list of the realms, it logs in again.
    BOOST_TEST((other.enter({.encrypted = false, .client_seed = 5}).code == ResponseCode::AUTH_SESSION_EXPIRED));
    // One that was banned meanwhile does not go on.
    bench.stop_relay();
    BOOST_TEST(eventually([&] { return bench.open_realms() == 0; }));
    BOOST_TEST(player.is_closed());
    bench.start_relay();
    BOOST_TEST(eventually([&] { return bench.sessions() == 0 && bench.open_realms() == 3; }));
    auto again = bench.player(Expansion::wotlk, "bob");
    BOOST_TEST((again.enter().code == ResponseCode::AUTH_OK));
    BOOST_TEST(again.list().value().size() == 1U);
}

BOOST_AUTO_TEST_CASE(two_realms_of_a_version_do_not_share_a_port)
{
    Bench bench;
    bench.ok("realm.create", {{"name", "Second"}, {"expansion", "wotlk"}, {"port", bench.game_port()}});
    auto const second = [&] {
        for (auto const& one : bench.realms())
            if (one.at("name").as_string() == "Second")
                return one.as_object();
        return json::object{};
    };
    BOOST_TEST(eventually([&] { return second().contains("no_door"); }));
    BOOST_TEST(!second().at("online").as_bool());
    auto const why = std::string{second().at("no_door").as_string()};
    BOOST_TEST(why.contains("Realm wotlk"), why);
    BOOST_TEST(why.contains("cm realm set 4 --port"), why);
    auto const port = cm::link::test::pick_port();
    bench.ok("realm.set", {{"realm", "4"}, {"port", port}});
    BOOST_TEST(eventually([&] { return second().at("online").as_bool(); }));
    BOOST_TEST(!second().contains("no_door"));
    // Without a port, one is found.
    auto const base = cm::link::test::pick_port(2);
    bench.ok("setting.set", {{"key", "game.port"}, {"value", std::to_string(base)}});
    BOOST_TEST(bench.ok("realm.create", {{"name", "Third"}, {"expansion", "wotlk"}}).at("port").as_int64() == base);
    BOOST_TEST(bench.ok("realm.create", {{"name", "Fourth"}, {"expansion", "wotlk"}}).at("port").as_int64() == base + 1);
    BOOST_TEST(bench.ok("realm.create", {{"name", "Fifth"}, {"expansion", "tbc"}}).at("port").as_int64() == base);
}

BOOST_AUTO_TEST_CASE(a_port_that_is_taken_is_said_and_tried_again)
{
    asio::io_context io;
    asio::ip::tcp::acceptor other{io, {asio::ip::address_v4::loopback(), 0}};
    auto const port = other.local_endpoint().port();
    Bench bench;
    bench.ok("realm.create", {{"name", "Second"}, {"expansion", "wotlk"}, {"port", port}});
    BOOST_TEST(eventually([&] { return bench.log().contains("no game client can come: port " + std::to_string(port)); }));
    BOOST_TEST(bench.open_realms() == 3U);
    other.close();
    BOOST_TEST(eventually([&] { return bench.open_realms() == 4U; }));
}

BOOST_AUTO_TEST_CASE(without_the_data_of_the_client_everything_but_creating_works)
{
    Bench bench{{.with_creation = false}};
    in_each_version([&](Expansion version) {
        auto player = bench.at_screen(version, account_of(version));
        BOOST_TEST(player.list().value().empty());
        BOOST_TEST((player.create(maria()) == ResponseCode::CHAR_CREATE_DISABLED));
    });
    BOOST_TEST(bench.relay_status().at("no_creation").as_array().size() == 3U);
}

BOOST_AUTO_TEST_CASE(a_race_without_a_place_is_not_made)
{
    Bench bench{{.places = "tbc 1 * 1 0 12 1 2 3 0 9"}};
    auto player = bench.at_screen(Expansion::wotlk, "bob");
    BOOST_TEST((player.create(maria()) == ResponseCode::CHAR_CREATE_DISABLED));
}

BOOST_AUTO_TEST_CASE(what_faces_the_internet_is_bounded)
{
    Bench bench{{.times = {.proof = 300ms, .answer = 0ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms},
        .settings = {{"login.exempt_loopback", "false"}}}};
    using cm::login::test::Wire;
    // Says nothing.
    Wire silent{bench.game_port()};
    BOOST_TEST(silent.wait_closed(5s));
    // Something else than its proof; a size no packet has; a proof with no end.
    for (auto const& bytes : {Bytes{0, 4, 0x37, 0, 0, 0}, Bytes{0xFF, 0xFF, 0xFF, 0xED, 1, 0, 0}, Bytes{0, 2, 0xED, 1}, Bytes(20'000, 0x41)})
    {
        Wire wrong{bench.game_port()};
        wrong.send(bytes);
        BOOST_TEST(wrong.wait_closed(5s));
    }
    auto player = bench.at_screen(Expansion::tbc, "bob");
    // More packets than a client ever sends.
    for (int i = 0; i < 1000; ++i)
        player.send(Opcode::CMSG_REALM_SPLIT, {0, 0, 0, 0});
    BOOST_TEST(player.is_closed());
    auto pings = bench.at_screen(Expansion::tbc, "eve");
    for (int i = 0; i < 5; ++i)
        pings.send(Opcode::CMSG_PING, cm::client::write(cm::client::Ping{1, 1}));
    BOOST_TEST(pings.is_closed());
    BOOST_TEST(bench.at_screen(Expansion::tbc, "joe").list().has_value());
    // Refused, and it does not go: its place is free all the same.
    bench.account("kim");
    auto stays = bench.player(Expansion::tbc, "kim");
    BOOST_TEST((stays.enter({.encrypted = false, .wrong_proof = true}).code == ResponseCode::AUTH_FAILED));
    BOOST_TEST(eventually([&] { return bench.relay_status().at("clients").at("open").as_int64() == 0; }));
}

// At its characters: a client that is there no more, and a player who is.
BOOST_AUTO_TEST_CASE(who_does_nothing_for_long_gives_its_place_back)
{
    for (auto const& [silent, idle] : {std::pair{500ms, 900'000ms}, std::pair{120'000ms, 500ms}})
    {
        Bench bench{{.times = {.proof = 10s, .answer = 0ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = silent, .idle = idle, .port = 100ms, .sweep = 50ms}}};
        auto player = bench.at_screen(Expansion::wotlk, "bob");
        BOOST_TEST(player.is_closed());
        BOOST_TEST(eventually([&] { return bench.sessions() == 0; }));
    }
}

// Any packet of any size, from one that logged in: the relay stands, and the others play.
BOOST_AUTO_TEST_CASE(whatever_a_client_sends_the_relay_stands)
{
    Bench bench;
    in_each_version([&](Expansion version) {
        auto witness = bench.at_screen(version, account_of(version, "eve"));
        bench.account(account_of(version));
        auto player = bench.player(version, account_of(version));
        std::mt19937 dice{static_cast<unsigned>(version) + 1}; // NOLINT(cert-msc51-cpp): the same each time
        std::uint32_t seed = 1000;
        std::size_t cut = 0;
        auto const opcodes = std::to_array({Opcode::CMSG_CHAR_CREATE, Opcode::CMSG_CHAR_DELETE, Opcode::CMSG_CHAR_RENAME, Opcode::CMSG_CHAR_ENUM, Opcode::CMSG_PLAYER_LOGIN,
            Opcode::CMSG_PING, Opcode::CMSG_AUTH_SESSION, Opcode::CMSG_UPDATE_ACCOUNT_DATA, Opcode::CMSG_MESSAGECHAT});
        for (int i = 0; i < 40; ++i)
        {
            BOOST_REQUIRE((player.enter({.client_seed = seed++}).code == ResponseCode::AUTH_OK));
            for (int j = 0; j < 20; ++j)
            {
                Bytes body(dice() % 80);
                std::ranges::generate(body, [&] { return static_cast<std::uint8_t>(dice() % 4 == 0 ? 0 : dice()); });
                player.send(opcodes.at(dice() % opcodes.size()), body);
            }
            if (i % 4 == 0)
                player.send_raw(Bytes(200, static_cast<std::uint8_t>(dice())));
            cut += player.is_closed(20ms) ? 1 : 0;
        }
        BOOST_TEST(cut > 0U);
        BOOST_TEST(witness.list().has_value());
        BOOST_TEST((witness.create(maria("Lea")) == ResponseCode::CHAR_CREATE_SUCCESS));
        BOOST_TEST((witness.remove(witness.list().value().front().guid) == ResponseCode::CHAR_DELETE_SUCCESS));
    });
}

BOOST_AUTO_TEST_CASE(there_is_room_for_so_many_and_no_more)
{
    Bench bench{{.settings = {{"game.max_clients", "3"}}}};
    using cm::login::test::Wire;
    auto const answers = [](Wire& one) { return one.read_until([](auto const came) { return came.size() >= 44; }, 5s).size() == 44; };
    std::vector<Wire> all;
    for (int i = 0; i < 3; ++i)
        BOOST_TEST(answers(all.emplace_back(bench.game_port())));
    Wire more{bench.game_port()};
    BOOST_TEST(more.wait_closed(5s));
    all.pop_back();
    BOOST_TEST(eventually([&] { Wire next{bench.game_port()}; return answers(next); }));
    BOOST_TEST(bench.relay_status().at("clients").at("turned_away").as_int64() >= 1);
}

BOOST_AUTO_TEST_CASE(an_account_does_not_fill_the_database)
{
    Bench bench;
    auto player = bench.at_screen(Expansion::wotlk, "bob");
    // Those that are refused are not counted.
    auto other = bench.at_screen(Expansion::wotlk, "eve");
    BOOST_REQUIRE((other.create(maria("Kira")) == ResponseCode::CHAR_CREATE_SUCCESS));
    for (std::size_t i = 0; i < max_creations + 5; ++i)
        BOOST_TEST((player.create(maria("Kira")) == ResponseCode::CHAR_CREATE_NAME_IN_USE));
    std::size_t made = 0;
    for (std::size_t i = 0; i < max_creations + 5; ++i)
    {
        if (player.create(maria()) != ResponseCode::CHAR_CREATE_SUCCESS)
            break;
        ++made;
        BOOST_TEST((player.remove(player.list().value().front().guid) == ResponseCode::CHAR_DELETE_SUCCESS));
    }
    BOOST_TEST(made == max_creations);
}

BOOST_AUTO_TEST_SUITE_END()
