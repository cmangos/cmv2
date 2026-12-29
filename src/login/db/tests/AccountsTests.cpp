// SPDX-License-Identifier: MIT
// The login's accounts and realms in the database: accounts and their bans, IP bans, what login events change, realms, what
// memory takes after a write; and a whole login over them.
#include <boost/test/unit_test.hpp>

#include "login/db/Accounts.h"
#include "login/db/Database.h"
#include "login/db/Image.h"
#include "login/db/Trash.h"
#include "login/db/tests/TestData.h"
#include "login/protocol/RealmList.h"
#include "login/protocol/testing/TestWorld.h"

#include <chrono>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::login;
using namespace cm::login::test;
using namespace std::chrono_literals;

namespace
{

constexpr std::int64_t now = data_epoch + 1000;

struct Fixture
{
    TestDatabase place;
    store::Database& db = *place;
    std::vector<std::string> errors;
    StoredAccounts accounts;
    StoredRealms realms;

    Fixture()
        : accounts(db, [this](store::Error const& e) { errors.push_back(e.message); }),
          realms(db, [this](store::Error const& e) { errors.push_back(e.message); })
    {
        BOOST_REQUIRE(fill_accounts_and_realms(db).has_value());
    }

    AccountRecord account(std::string_view name, std::int64_t at = now)
    {
        auto const found = accounts.find_account(name, at);
        BOOST_REQUIRE(found.has_value());
        BOOST_REQUIRE(found->has_value());
        return **found;
    }

    std::int64_t count(std::string_view sql)
    {
        auto const value = db.scalar_int64(sql);
        BOOST_REQUIRE(value.has_value());
        return value->value_or(-1);
    }
};

LoginSucceeded success(std::uint32_t id, std::string account, bool reconnect = false)
{
    return LoginSucceeded{id, std::move(account), "198.51.100.4", 8606, "Win", "x86", "frFR", reconnect};
}

WrongPassword wrong(std::uint32_t id, std::string account, std::string ip = "198.51.100.4")
{
    return WrongPassword{id, std::move(account), std::move(ip)};
}

RealmEntry const* realm_named(std::vector<RealmEntry> const& realms, std::string_view name)
{
    for (auto const& realm : realms)
    {
        if (realm.name == name)
            return &realm;
    }
    return nullptr;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(stored_accounts, Fixture)

BOOST_AUTO_TEST_CASE(finds_accounts_by_upper_case_name)
{
    auto const unknown = accounts.find_account("NOBODY", now);
    BOOST_REQUIRE(unknown.has_value());
    BOOST_TEST(!unknown->has_value());
    // Names are stored upper case: the login always asks in upper case.
    BOOST_TEST(!accounts.find_account("player", now)->has_value());

    auto const player = account("PLAYER");
    BOOST_TEST(player.id == player_id);
    BOOST_TEST(player.name == "PLAYER");
    BOOST_TEST(player.credentials_valid);
    BOOST_TEST(player.gm_level == 0);
    BOOST_TEST(!player.ip_locked);
    BOOST_TEST(player.bans.empty());
    BOOST_TEST(player.totp_secret.empty());

    // The stored verifier is the password's: the client side of SRP6 agrees with the server side.
    auto const identity = crypto::srp6::identity_hash("PLAYER", "player");
    BOOST_REQUIRE(identity.has_value());
    BOOST_TEST((crypto::srp6::make_verifier(player.salt, *identity).value() == player.verifier));

    BOOST_TEST(account("GM").gm_level == 2);
    BOOST_TEST(account("TOTP").totp_secret == data_totp_secret);
    auto const locked = account("LOCKED");
    BOOST_TEST(locked.ip_locked);
    BOOST_TEST(locked.locked_ip == "10.9.8.7");
    BOOST_TEST(errors.empty());
}

BOOST_AUTO_TEST_CASE(only_bans_in_force_are_read)
{
    auto const banned = account("BANNED");
    BOOST_REQUIRE(banned.bans.size() == 1u);
    BOOST_TEST(!banned.bans[0].expires_at.has_value());
    auto const suspended = account("SUSPENDED");
    BOOST_REQUIRE(suspended.bans.size() == 1u);
    BOOST_TEST(suspended.bans[0].expires_at.has_value());
    BOOST_TEST(account("SUSPENDED", data_epoch + 11 * 365 * 86400).bans.empty()); // expired by then

    // Lifted and expired bans are history.
    BOOST_REQUIRE(db.execute_script("INSERT INTO account_ban (account_id, created_at, expires_at, lifted_at) "
                                    "VALUES (1, 0, NULL, 3), (1, 0, 5, NULL)")
                      .has_value());
    BOOST_TEST(account("PLAYER").bans.empty());
}

BOOST_AUTO_TEST_CASE(ip_bans)
{
    BOOST_REQUIRE(db.execute_script(R"sql(
        INSERT INTO ip_ban (ip, created_at, expires_at) VALUES ('192.0.2.1', 0, NULL);
        INSERT INTO ip_ban (ip, created_at, expires_at) VALUES ('192.0.2.2', 0, 1800000500);
        INSERT INTO ip_ban (ip, created_at, expires_at) VALUES ('192.0.2.3', 0, 1800002000);
    )sql")
                      .has_value());
    BOOST_TEST(accounts.is_ip_banned("192.0.2.1", now).value_or(false));
    BOOST_TEST(!accounts.is_ip_banned("192.0.2.2", now).value_or(true));
    BOOST_TEST(accounts.is_ip_banned("192.0.2.3", now).value_or(false));
    BOOST_TEST(!accounts.is_ip_banned("192.0.2.4", now).value_or(true));

    auto const purged = accounts.purge_expired_ip_bans(now);
    BOOST_REQUIRE(purged.has_value());
    BOOST_TEST(*purged == 1);
    BOOST_TEST(count("SELECT count(*) FROM ip_ban") == 2);
}

BOOST_AUTO_TEST_CASE(success_journals_full_logins_only)
{
    BOOST_REQUIRE(db.exec("UPDATE account SET failed_logins = 2 WHERE account_id = 1").has_value());
    WrongPassPolicy const policy{3, 600s, WrongPassPolicy::Target::ip};
    BOOST_REQUIRE(accounts.apply(success(player_id, "PLAYER"), now, policy).has_value());

    auto row = db.query("SELECT failed_logins, last_locale, last_os, last_platform FROM account WHERE account_id = 1");
    BOOST_REQUIRE(row.has_value() && row->next().value_or(false));
    BOOST_TEST(row->int64(0) == 0);
    BOOST_TEST(row->text(1) == "frFR");
    BOOST_TEST(row->text(2) == "Win");
    BOOST_TEST(row->text(3) == "x86");
    auto logon = db.query("SELECT ip, logged_at FROM account_logon WHERE account_id = 1");
    BOOST_REQUIRE(logon.has_value() && logon->next().value_or(false));
    BOOST_TEST(logon->text(0) == "198.51.100.4");
    BOOST_TEST(logon->int64(1) == now);

    BOOST_REQUIRE(accounts.apply(success(player_id, "PLAYER", true), now, policy).has_value());
    BOOST_TEST(count("SELECT count(*) FROM account_logon") == 1);

    // Failures change nothing; an account deleted meanwhile is no error.
    BOOST_REQUIRE(
        accounts.apply(LoginFailed{FailReason::timeout, "PLAYER", "198.51.100.4"}, now, policy).has_value());
    BOOST_REQUIRE(accounts.apply(success(77, "GONE"), now, policy).has_value());
    BOOST_REQUIRE(accounts.apply(wrong(77, "GONE"), now, policy).has_value());
    BOOST_TEST(count("SELECT count(*) FROM account_logon") == 1);
}

BOOST_AUTO_TEST_CASE(wrong_passwords_without_policy_only_count)
{
    WrongPassPolicy const never{0, 600s, WrongPassPolicy::Target::ip};
    for (std::uint32_t i = 1; i <= 5; ++i)
    {
        auto const applied = accounts.apply(wrong(brute_id, "BRUTE"), now, never);
        BOOST_REQUIRE(applied.has_value());
        BOOST_TEST(applied->failed_logins == i);
        BOOST_TEST((applied->ban == AppliedEvent::Ban::none));
    }
    BOOST_TEST(count("SELECT count(*) FROM ip_ban") == 0);
    BOOST_REQUIRE(accounts.apply(success(brute_id, "BRUTE"), now, never).has_value());
    BOOST_TEST(count("SELECT failed_logins FROM account WHERE account_id = 8") == 0);
}

BOOST_AUTO_TEST_CASE(wrong_passwords_ban_the_ip)
{
    WrongPassPolicy const policy{3, 600s, WrongPassPolicy::Target::ip};
    BOOST_TEST(accounts.apply(wrong(brute_id, "BRUTE"), now, policy)->failed_logins == 1u);
    BOOST_TEST(accounts.apply(wrong(brute_id, "BRUTE"), now, policy)->failed_logins == 2u);
    auto const third = accounts.apply(wrong(brute_id, "BRUTE"), now, policy);
    BOOST_REQUIRE(third.has_value());
    BOOST_TEST((third->ban == AppliedEvent::Ban::ip));
    BOOST_TEST(third->failed_logins == 0u);
    BOOST_TEST(count("SELECT failed_logins FROM account WHERE account_id = 8") == 0);
    BOOST_TEST(accounts.is_ip_banned("198.51.100.4", now).value_or(false));
    BOOST_TEST(!accounts.is_ip_banned("198.51.100.4", now + 600).value_or(true));
    BOOST_TEST(account("BRUTE").bans.empty());
}

// Whoever writes it, a ban of an IPv6 address is kept as its whole range.
BOOST_AUTO_TEST_CASE(an_automatic_ban_of_an_ipv6_address_closes_its_range)
{
    WrongPassPolicy const policy{1, 600s, WrongPassPolicy::Target::ip};
    BOOST_REQUIRE(accounts.apply(wrong(brute_id, "BRUTE", "2001:db8:5:6::7"), now, policy).has_value());
    BOOST_TEST(count("SELECT count(*) FROM ip_ban WHERE ip = '2001:db8:5:6::/64'") == 1);
    BOOST_TEST(accounts.is_ip_banned("2001:db8:5:6:1::1", now).value_or(false));
    BOOST_TEST(!accounts.is_ip_banned("2001:db8:5:7::7", now).value_or(true));
}

BOOST_AUTO_TEST_CASE(automatic_ban_never_shortens_a_ban)
{
    BOOST_REQUIRE(db.execute_script(R"sql(
        INSERT INTO ip_ban (ip, created_at, expires_at, reason) VALUES ('192.0.2.1', 0, NULL, 'by hand');
        INSERT INTO ip_ban (ip, created_at, expires_at, reason) VALUES ('192.0.2.2', 0, 1900000000, 'long');
        INSERT INTO ip_ban (ip, created_at, expires_at, reason) VALUES ('192.0.2.3', 0, 1800001010, 'short');
    )sql")
                      .has_value());
    WrongPassPolicy const policy{1, 600s, WrongPassPolicy::Target::ip};
    for (auto const* ip : {"192.0.2.1", "192.0.2.2", "192.0.2.3"})
        BOOST_REQUIRE(accounts.apply(wrong(brute_id, "BRUTE", ip), now, policy).has_value());
    BOOST_TEST(count("SELECT count(*) FROM ip_ban WHERE ip = '192.0.2.1' AND expires_at IS NULL") == 1);
    BOOST_TEST(count("SELECT expires_at FROM ip_ban WHERE ip = '192.0.2.2'") == 1'900'000'000);
    BOOST_TEST(count("SELECT expires_at FROM ip_ban WHERE ip = '192.0.2.3'") == now + 600);
}

BOOST_AUTO_TEST_CASE(wrong_passwords_ban_the_account)
{
    WrongPassPolicy const policy{2, 3600s, WrongPassPolicy::Target::account};
    BOOST_REQUIRE(accounts.apply(wrong(brute_id, "BRUTE"), now, policy).has_value());
    auto const second = accounts.apply(wrong(brute_id, "BRUTE"), now, policy);
    BOOST_REQUIRE(second.has_value());
    BOOST_TEST((second->ban == AppliedEvent::Ban::account));
    auto const brute = account("BRUTE");
    BOOST_REQUIRE(brute.bans.size() == 1u);
    BOOST_TEST(brute.bans[0].expires_at.value_or(0) == now + 3600);
    BOOST_TEST(account("BRUTE", now + 3600).bans.empty());
    BOOST_TEST(count("SELECT count(*) FROM account_ban WHERE account_id = 8 AND author = 'login'") == 1);
    BOOST_TEST(count("SELECT count(*) FROM ip_ban") == 0);
}

BOOST_AUTO_TEST_CASE(store_errors_reach_the_sink)
{
    BOOST_REQUIRE(db.execute_script("DROP TABLE account_logon; DROP TABLE account_ban; DROP TABLE ip_ban").has_value());
    auto const found = accounts.find_account("PLAYER", now);
    BOOST_REQUIRE(!found.has_value());
    BOOST_TEST((found.error() == StoreError::unavailable));
    BOOST_TEST(!accounts.is_ip_banned("1.2.3.4", now).has_value());
    BOOST_TEST(errors.size() == 2u);
    WrongPassPolicy const policy{};
    BOOST_TEST(!accounts.apply(success(player_id, "PLAYER"), now, policy).has_value());
    // The failed transaction left nothing behind.
    BOOST_TEST(!db.in_transaction());
    BOOST_TEST(count("SELECT CASE WHEN last_locale = '' THEN 1 ELSE 0 END FROM account WHERE account_id = 1") == 1);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(stored_realms, Fixture)

BOOST_AUTO_TEST_CASE(realms_come_from_the_table)
{
    auto const list = realms.realms();
    BOOST_REQUIRE(list.size() == 4u);
    BOOST_TEST(list[0].id == orchard_id); // by id
    auto const* orchard = realm_named(list, "Orchard");
    BOOST_REQUIRE(orchard != nullptr);
    BOOST_TEST(orchard->address == "127.0.0.1:8085");
    BOOST_TEST(orchard->icon == 1);
    BOOST_TEST(orchard->timezone == 1);
    BOOST_TEST(orchard->online);
    BOOST_TEST((orchard->builds == std::vector<std::uint16_t>{8606})); // tbc's, none being set
    auto const* ashwood = realm_named(list, "Ashwood");
    BOOST_REQUIRE(ashwood != nullptr);
    BOOST_TEST((ashwood->builds == std::vector<std::uint16_t>{5875, 6005, 6141}));
    BOOST_TEST(ashwood->address == "127.0.0.1:8086");
    auto const* northgate = realm_named(list, "Northgate");
    BOOST_REQUIRE(northgate != nullptr);
    BOOST_TEST(!northgate->online);
    BOOST_TEST((northgate->builds == std::vector<std::uint16_t>{12340}));
    BOOST_TEST(realm_named(list, "GM Island")->allowed_security == 2);

    // None until the store tells them.
    BOOST_TEST(realms.character_count(player_id, orchard_id) == 0);
    BOOST_TEST(realms.character_count(player_id, ashwood_id) == 0);
    BOOST_TEST(realms.character_count(gm_id, orchard_id) == 0);

    // Changes made in the table show at the next request.
    BOOST_REQUIRE(db.execute_script("UPDATE realm SET is_online = 1 WHERE realm_id = 3; DELETE FROM realm_build WHERE realm_id = 3; "
                                    "INSERT INTO realm_build VALUES (3, 12340), (3, 13930);").has_value());
    auto const again = realms.realms();
    BOOST_TEST(realm_named(again, "Northgate")->online);
    BOOST_TEST((realm_named(again, "Northgate")->builds == std::vector<std::uint16_t>{12340, 13930}));
    BOOST_TEST(errors.empty());
}

BOOST_AUTO_TEST_CASE(store_error_gives_no_realm)
{
    BOOST_REQUIRE(db.execute_script("DROP TABLE realm_setting; DROP TABLE realm_build; DROP TABLE realm").has_value());
    BOOST_TEST(realms.realms().empty());
    BOOST_TEST(realms.character_count(player_id, orchard_id) == 0);
    BOOST_TEST(errors.size() == 1u);
}

// Notes taken during a write give the new rows, on its connection; without tracking, or once read, nothing.
BOOST_AUTO_TEST_CASE(memory_learns_what_a_write_changed)
{
    db::note_account(player_id);
    db::begin_tracking();
    BOOST_REQUIRE(db::add_account_ban(db, player_id, now, std::nullopt, "x", "").has_value());
    BOOST_REQUIRE(db::ban_address(db, "192.0.2.9", now, now + 5, "x", "", true).has_value());
    BOOST_REQUIRE(db::mark_to_erase(db, gm_id, now).has_value());
    BOOST_REQUIRE(db::erase_account(db, gm_id).value_or(false));
    db::note_account(player_id);
    db::note_account(gm_id);
    db::note_ip("192.0.2.9");
    db::note_ip("192.0.2.10");
    auto const changes = db::end_tracking(db, now);
    BOOST_REQUIRE(changes.has_value());
    BOOST_REQUIRE(changes->accounts.size() == 2u);
    BOOST_REQUIRE(changes->accounts[0].second.has_value());
    BOOST_TEST(changes->accounts[0].second->record.bans.size() == 1u);
    BOOST_TEST(changes->accounts[1].first == gm_id);
    BOOST_TEST(!changes->accounts[1].second.has_value());
    BOOST_REQUIRE(changes->ip_bans.size() == 2u);
    BOOST_TEST(!changes->ip_bans[0].second.has_value()); // 192.0.2.10: no ban
    BOOST_REQUIRE(changes->ip_bans[1].second.has_value());
    BOOST_TEST(changes->ip_bans[1].second->expires_at.value_or(0) == now + 5);
    BOOST_TEST(!changes->realms.has_value());
    BOOST_TEST(db::end_tracking(db, now)->empty());

    db::begin_tracking();
    db::note_realms();
    BOOST_TEST(db::end_tracking(db, now)->realms->realms.size() == 4u);

    std::vector<db::AccountImage> all;
    BOOST_REQUIRE(db::read_accounts(db, now, [&](db::AccountImage image) { all.push_back(std::move(image)); }).has_value());
    BOOST_REQUIRE(all.size() == 8u);
    BOOST_TEST(all[0].record.name == "PLAYER");
    BOOST_TEST(all[0].record.bans.size() == 1u);
    BOOST_TEST(all[1].record.bans.empty());
    BOOST_TEST(db::read_ip_bans(db, now)->size() == 1u);
    BOOST_TEST(db::read_ip_bans(db, now + 5)->empty());
}

BOOST_AUTO_TEST_CASE(builds_parsing)
{
    BOOST_TEST((parse_builds("8606") == std::vector<std::uint16_t>{8606}));
    BOOST_TEST((parse_builds("  5875 6005   6141 ") == std::vector<std::uint16_t>{5875, 6005, 6141}));
    BOOST_TEST((parse_builds("0 99999 abc 12340") == std::vector<std::uint16_t>{12340}));
    BOOST_TEST(parse_builds("").empty());
    BOOST_TEST(default_builds(3).empty());
}

BOOST_AUTO_TEST_SUITE_END()

// A whole login in memory, the state machine reading the database.
BOOST_FIXTURE_TEST_SUITE(login_over_the_database, Fixture)

BOOST_AUTO_TEST_CASE(player_logs_in_and_lists_realms)
{
    MemorySessionKeys keys;
    ManualClock clock{now};
    crypto::SeededRandom random{3};
    LoginSettings settings;
    LoginServices const services{accounts, realms, keys, clock, random, settings};

    LoginSession session{services, "198.51.100.4"};
    TestClient client{8606, "player", "player"};
    auto const trace = run_login(session, client);
    BOOST_REQUIRE(has_success(trace.proof));
    auto const answer = decode_proof_answer(trace.proof.send, 8606);
    BOOST_REQUIRE(answer.has_value());
    BOOST_REQUIRE(answer->server_proof.has_value());
    BOOST_TEST(client.check_server_proof(*answer->server_proof));
    for (auto const& event : trace.proof.events)
        BOOST_REQUIRE(accounts.apply(event, now, WrongPassPolicy{}).has_value());
    BOOST_TEST(count("SELECT count(*) FROM account_logon WHERE account_id = 1") == 1);

    auto const list_out = session.receive(TestClient::realm_list_request());
    auto const list = decode_realm_list(list_out.send, ClientFamily::modern);
    BOOST_REQUIRE(list.has_value());
    BOOST_REQUIRE(list->realms.size() == 1u); // GM Island hidden from players, the others from this client
    BOOST_TEST(list->realms[0].name == "Orchard");
    BOOST_TEST(list->realms[0].characters == 0);
    BOOST_TEST((list->realms[0].flags & realm_flag::offline) == 0);
}

BOOST_AUTO_TEST_CASE(wrong_password_is_counted)
{
    MemorySessionKeys keys;
    ManualClock clock{now};
    crypto::SeededRandom random{4};
    LoginSettings settings;
    LoginServices const services{accounts, realms, keys, clock, random, settings};

    LoginSession session{services, "198.51.100.4"};
    TestClient client{5875, "gm", "not the password"};
    auto const trace = run_login(session, client);
    BOOST_REQUIRE(has_wrong_password(trace.proof));
    for (auto const& event : trace.proof.events)
        BOOST_REQUIRE(accounts.apply(event, now, WrongPassPolicy{}).has_value());
    BOOST_TEST(count("SELECT failed_logins FROM account WHERE account_id = 2") == 1);
}

BOOST_AUTO_TEST_SUITE_END()
