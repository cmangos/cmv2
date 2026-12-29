// SPDX-License-Identifier: MIT
// End-to-end tests of the login state machine, in memory, with the test client: every build family, every refusal,
// the second factors, reconnects.
#define BOOST_TEST_MODULE cm_login_protocol
#include <boost/test/included/unit_test.hpp>

#include "login/protocol/Clients.h"
#include "login/protocol/testing/TestWorld.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <variant>

using namespace cm::login;
using namespace cm::login::test;
using namespace std::chrono_literals;

namespace
{

constexpr std::array<std::uint16_t, 3> classic_builds{5875, 6005, 6141};
constexpr std::array<std::uint16_t, 9> modern_builds{8606, 9947, 10505, 11159, 11403, 11723, 12340, 13930, 15000};

// A number stored big-endian in hexadecimal (as the databases of realmd do), as little-endian bytes.
template <std::size_t N>
std::array<std::uint8_t, N> le_from_be_hex(std::string_view text)
{
    std::array<std::uint8_t, N> out{};
    auto const nibble = [](char c) {
        return static_cast<std::uint8_t>(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    };
    for (std::size_t i = 0; i < N; ++i)
    {
        auto const pos = text.size() - 2 * (i + 1);
        out[i] = static_cast<std::uint8_t>((nibble(text[pos]) << 4) | nibble(text[pos + 1]));
    }
    return out;
}

bool timer_is(Output const& out, std::chrono::milliseconds expected)
{
    return out.timer.has_value() && *out.timer == expected;
}

std::string proof_failure_hex(std::uint16_t build)
{
    return build <= 6005 ? "0104" : "01040000";
}

LoginSucceeded const* success_of(Output const& out)
{
    for (auto const& event : out.events)
    {
        if (auto const* success = std::get_if<LoginSucceeded>(&event))
            return success;
    }
    return nullptr;
}

// Logs `client` in on a new session and checks it worked.
void login_ok(TestWorld& world, LoginSession& session, TestClient& client, ProofOptions const& options = {})
{
    auto const trace = run_login(session, client, options);
    BOOST_REQUIRE_MESSAGE(trace.server_challenge.has_value(), "no challenge for build " << client.build());
    auto const answer = decode_proof_answer(trace.proof.send, client.build());
    BOOST_REQUIRE_MESSAGE(answer.has_value(), "proof answer: " << hex(trace.proof.send));
    BOOST_TEST(answer->result == AuthResult::success);
    BOOST_REQUIRE(answer->server_proof.has_value());
    BOOST_TEST(client.check_server_proof(*answer->server_proof));
    BOOST_TEST(session.state() == LoginState::authenticated);
    BOOST_TEST(!trace.proof.close);
    BOOST_TEST(has_success(trace.proof));
    auto const key = world.session_keys.find(client.account(), world.clock.unix_now());
    BOOST_REQUIRE(key.has_value());
    BOOST_TEST(hex(key->key) == hex(client.session_key()));
}

// A refusal with an answer: the connection stays open for the client to read it, refused_timeout at most.
void check_waits_for_the_client(TestWorld const& world, LoginSession const& session, Output const& out)
{
    BOOST_TEST(!out.send.empty());
    BOOST_TEST(!out.close);
    BOOST_TEST(session.state() == LoginState::refused);
    BOOST_TEST(timer_is(out, world.settings.refused_timeout));
}

// The proof answer of a login expected to fail at the proof.
Output failed_proof(TestWorld& world, TestClient& client, ProofOptions const& options = {})
{
    LoginSession session{world.services(), test_ip};
    auto trace = run_login(session, client, options);
    BOOST_REQUIRE_MESSAGE(trace.server_challenge.has_value(), "no challenge: " << hex(trace.challenge.send));
    check_waits_for_the_client(world, session, trace.proof);
    return trace.proof;
}

// The challenge answer of a login expected to be refused at the challenge.
Output refused_challenge(TestWorld& world, TestClient const& client, std::string const& ip = test_ip)
{
    LoginSession session{world.services(), ip};
    auto out = session.receive(client.logon_challenge());
    check_waits_for_the_client(world, session, out);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(full_login)

BOOST_AUTO_TEST_CASE(every_accepted_build_logs_in)
{
    for (auto const build : classic_builds)
    {
        TestWorld world;
        LoginSession session{world.services(), test_ip};
        TestClient client{build, "player", "player"};
        login_ok(world, session, client);
    }
    for (auto const build : modern_builds)
    {
        TestWorld world;
        LoginSession session{world.services(), test_ip};
        TestClient client{build, "Player", "PLAYER"}; // names and passwords are case-insensitive
        login_ok(world, session, client);
    }
}

BOOST_AUTO_TEST_CASE(answers_have_the_layout_of_each_family)
{
    TestWorld world;
    LoginSession classic_session{world.services(), test_ip};
    TestClient classic{5875, "player", "player"};
    auto const classic_trace = run_login(classic_session, classic);
    BOOST_TEST(classic_trace.challenge.send.size() == 119u); // 3 + B 32 + g 2 + N 33 + salt 32 + 16 + flags 1
    BOOST_TEST(classic_trace.proof.send.size() == 26u);      // command, result, M2, u32

    LoginSession modern_session{world.services(), test_ip};
    TestClient modern{8606, "player", "player"};
    auto const modern_trace = run_login(modern_session, modern);
    BOOST_TEST(modern_trace.challenge.send.size() == 119u);
    BOOST_TEST(modern_trace.proof.send.size() == 32u); // command, result, M2, u32, u32, u16
    BOOST_TEST(modern_trace.server_challenge->generator == 7);
}

BOOST_AUTO_TEST_CASE(success_event_and_timers)
{
    TestWorld world;
    LoginSession session{world.services(), test_ip};
    // The first request: challenge_timeout (10 s), shorter than the next steps' step_timeout (30 s).
    BOOST_TEST(timer_is(session.start(), 10s));
    TestClient client{8606, "player", "player"};
    auto const trace = run_login(session, client);
    BOOST_TEST(timer_is(trace.challenge, 30s));
    BOOST_TEST(timer_is(trace.proof, 120s));
    // Never longer than step_timeout.
    world.settings.step_timeout = 5s;
    LoginSession short_steps{world.services(), test_ip};
    BOOST_TEST(timer_is(short_steps.start(), 5s));
    auto const* success = success_of(trace.proof);
    BOOST_REQUIRE(success != nullptr);
    BOOST_TEST(success->account_id == 1u);
    BOOST_TEST(success->account == "PLAYER");
    BOOST_TEST(success->ip == test_ip);
    BOOST_TEST(success->build == 8606);
    BOOST_TEST(success->os == "Win");
    BOOST_TEST(success->platform == "x86");
    BOOST_TEST(success->locale == "enUS");
    BOOST_TEST(!success->reconnect);
    auto const key = world.session_keys.find("PLAYER", world.clock.unix_now());
    BOOST_REQUIRE(key.has_value());
    BOOST_TEST(key->expires_at == test_epoch + 24 * 3600);
}

// The demo accounts of the official realmd database log in with the salt and verifier realmd stored.
BOOST_AUTO_TEST_CASE(account_imported_from_realmd)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}})
    {
        TestWorld world;
        AccountRecord account;
        account.id = 10;
        account.name = "ADMINISTRATOR";
        account.gm_level = 3;
        account.salt = le_from_be_hex<32>("8EB5DE915AA3D805FA7099CF61C0BB8A77990EA869078A0C5B9EEE55828F4505");
        account.verifier = le_from_be_hex<32>("312B99EEF1C0196BB73B79D114CE161C5D089319E6EF54FAA6117DAB8B672C14");
        world.accounts.add(account);
        LoginSession session{world.services(), test_ip};
        TestClient client{build, "administrator", "administrator"};
        login_ok(world, session, client);
    }
}

BOOST_AUTO_TEST_CASE(wrong_password_answers_04_and_waits_for_the_client)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{6005}, std::uint16_t{6141},
             std::uint16_t{8606}, std::uint16_t{12340}})
    {
        TestWorld world;
        TestClient client{build, "player", "wrong"};
        auto const out = failed_proof(world, client);
        BOOST_TEST(hex(out.send) == proof_failure_hex(build));
        BOOST_TEST(failure_of(out) == FailReason::wrong_password);
        BOOST_TEST(has_wrong_password(out));
        BOOST_TEST(!world.session_keys.find("PLAYER", world.clock.unix_now()).has_value());
    }
}

// An unknown account gets a fake challenge, stable across tries, then the same answer as a wrong password.
BOOST_AUTO_TEST_CASE(unknown_account_cannot_be_told_from_a_wrong_password)
{
    TestWorld world;
    auto const challenge_of = [&](std::string const& name) {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, name, "whatever"};
        auto const out = session.receive(client.logon_challenge());
        BOOST_TEST(!out.close);
        BOOST_TEST(session.state() == LoginState::logon_proof);
        auto const answer = decode_challenge_answer(out.send);
        BOOST_REQUIRE(answer.has_value());
        BOOST_REQUIRE(answer->challenge.has_value());
        return *answer->challenge;
    };
    auto const first = challenge_of("nobody");
    auto const again = challenge_of("NOBODY");
    auto const other = challenge_of("somebody");
    auto const real = challenge_of("player");
    BOOST_TEST(hex(first.salt) == hex(again.salt));                       // stable: retrying shows nothing
    BOOST_TEST(hex(first.salt) != hex(other.salt));                       // and specific to the name
    BOOST_TEST(hex(first.server_public_key) != hex(again.server_public_key)); // B is fresh each time, as for a real one
    BOOST_TEST(first.security_flags == real.security_flags);

    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{6141}, std::uint16_t{8606}})
    {
        TestClient unknown{build, "nobody", "nobody"};
        auto const out = failed_proof(world, unknown);
        BOOST_TEST(hex(out.send) == proof_failure_hex(build)); // byte for byte the wrong-password answer
        BOOST_TEST(failure_of(out) == FailReason::unknown_account);
        BOOST_TEST(!has_wrong_password(out)); // nothing to count
    }

    // Another server secret gives other fake salts.
    TestWorld other_world;
    other_world.settings.server_secret[0] ^= 0xFF;
    LoginSession session{other_world.services(), test_ip};
    TestClient client{8606, "nobody", "x"};
    auto const answer = decode_challenge_answer(session.receive(client.logon_challenge()).send);
    BOOST_TEST(hex(answer->challenge->salt) != hex(first.salt));
}

BOOST_AUTO_TEST_CASE(banned_ip_is_refused_first)
{
    TestWorld world;
    world.accounts.ban_ip(test_ip, std::nullopt);
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000d");
    BOOST_TEST(failure_of(out) == FailReason::ip_banned);
    // Even for an unknown account.
    BOOST_TEST(hex(refused_challenge(world, TestClient{8606, "nobody", "x"}).send) == "00000d");
    // Another address is not concerned.
    LoginSession session{world.services(), "198.51.100.2"};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
}

BOOST_AUTO_TEST_CASE(expired_ip_ban_is_ignored)
{
    TestWorld world;
    world.accounts.ban_ip(test_ip, test_epoch - 1);
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
}

BOOST_AUTO_TEST_CASE(account_bans)
{
    {
        TestWorld world;
        world.account(1).bans.push_back(AccountBan{std::nullopt});
        auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
        BOOST_TEST(hex(out.send) == "000003");
        BOOST_TEST(failure_of(out) == FailReason::banned);
    }
    {
        TestWorld world;
        world.account(1).bans.push_back(AccountBan{test_epoch + 100});
        auto const out = refused_challenge(world, TestClient{5875, "player", "player"});
        BOOST_TEST(hex(out.send) == "00000c");
        BOOST_TEST(failure_of(out) == FailReason::suspended);
    }
    {
        TestWorld world; // a permanent ban wins over a temporary one
        world.account(1).bans.push_back(AccountBan{test_epoch + 100});
        world.account(1).bans.push_back(AccountBan{std::nullopt});
        BOOST_TEST(hex(refused_challenge(world, TestClient{8606, "player", "player"}).send) == "000003");
    }
    {
        TestWorld world;
        world.account(1).bans.push_back(AccountBan{test_epoch}); // ends now
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, "player", "player"};
        login_ok(world, session, client);
    }
}

BOOST_AUTO_TEST_CASE(ip_lock)
{
    TestWorld world;
    world.account(1).ip_locked = true;
    world.account(1).locked_ip = "198.51.100.1";
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000c");
    BOOST_TEST(failure_of(out) == FailReason::ip_locked);

    LoginSession session{world.services(), "198.51.100.1"};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
}

// When the lock and the verifier both fail.
BOOST_AUTO_TEST_CASE(one_code_only)
{
    TestWorld world;
    world.account(1).ip_locked = true;
    world.account(1).locked_ip = "198.51.100.1";
    world.account(1).credentials_valid = false;
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000c");
}

BOOST_AUTO_TEST_CASE(broken_credentials)
{
    TestWorld world;
    world.account(1).credentials_valid = false;
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000d");
    BOOST_TEST(failure_of(out) == FailReason::broken_credentials);

    TestWorld bad_secret;
    bad_secret.account(1).totp_secret = "not base32!";
    BOOST_TEST(hex(refused_challenge(bad_secret, TestClient{8606, "player", "player"}).send) == "00000d");
}

BOOST_AUTO_TEST_CASE(store_unavailable)
{
    TestWorld world;
    world.accounts.set_unavailable(true);
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "000008");
    BOOST_TEST(failure_of(out) == FailReason::store_failure);
}

BOOST_AUTO_TEST_CASE(build_not_accepted_is_refused_at_the_proof)
{
    for (std::uint16_t const build : {std::uint16_t{4000}, std::uint16_t{7000}, std::uint16_t{12000}})
    {
        TestWorld world;
        TestClient client{build, "player", "player"};
        auto const out = failed_proof(world, client);
        BOOST_TEST(hex(out.send) == "000009");
        BOOST_TEST(failure_of(out) == FailReason::unsupported_build);
    }
}

BOOST_AUTO_TEST_CASE(the_words_of_the_allowed_clients)
{
    using cm::link::Expansion;
    BOOST_TEST(AllowedClients{}.any());
    BOOST_TEST(AllowedClients{}.text().empty());
    BOOST_TEST(AllowedClients{}.allows_build(1234)); // refused elsewhere, not here
    auto const two = AllowedClients::parse(" WotLK, vanilla ").value();
    BOOST_TEST(two.text() == "classic wotlk");
    BOOST_TEST((two == AllowedClients::stored(two.text())));
    BOOST_TEST((two.allows(Expansion::classic) && !two.allows(Expansion::tbc) && two.allows(Expansion::wotlk)));
    BOOST_TEST((two.allows_build(6141) && !two.allows_build(8606) && two.allows_build(11723) && two.allows_build(15000)));
    BOOST_TEST(!two.allows_build(1234));
    BOOST_TEST(AllowedClients::parse("any").value().any());
    for (auto const* wrong : {"", " , ", "cata", "tbc,cata", "any,tbc", "any any"})
        BOOST_TEST(!AllowedClients::parse(wrong).has_value(), wrong);
    // A word this version does not know: never "any".
    BOOST_TEST(AllowedClients::stored("").any());
    BOOST_TEST(!AllowedClients::stored("cata").any());
    BOOST_TEST(!AllowedClients::stored("cata").allows_build(12340));
    BOOST_TEST(AllowedClients::stored("tbc cata").allows_build(8606));
}

// Told after the password only: a wrong one gets the same answer as for any account.
BOOST_AUTO_TEST_CASE(an_account_limited_to_some_clients)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}, std::uint16_t{12340}})
        for (auto const* allowed : {"classic", "tbc", "wotlk", "classic wotlk"})
            BOOST_TEST_CONTEXT(build << " for " << allowed)
            {
                TestWorld world;
                auto const clients = AllowedClients::stored(allowed);
                world.account(1).clients = clients;
                {
                    LoginSession session{world.services(), test_ip};
                    TestClient client{build, "player", "wrong"};
                    BOOST_TEST(failure_of(run_login(session, client).proof) == FailReason::wrong_password);
                }
                LoginSession session{world.services(), test_ip};
                TestClient client{build, "player", "player"};
                if (clients.allows_build(build))
                {
                    login_ok(world, session, client);
                    continue;
                }
                auto const trace = run_login(session, client);
                BOOST_TEST(failure_of(trace.proof) == FailReason::client_not_allowed);
                BOOST_TEST(!has_wrong_password(trace.proof));
                BOOST_TEST(hex(trace.proof.send) == "0109");
                BOOST_TEST(session.state() == LoginState::refused);
                BOOST_TEST(!world.session_keys.find("PLAYER", world.clock.unix_now()).has_value());
            }
}

BOOST_AUTO_TEST_CASE(strict_version_check_without_fingerprints_lets_clients_in)
{
    TestWorld world;
    world.settings.strict_version_check = true;
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(second_factor)

BOOST_AUTO_TEST_CASE(authenticator_on_modern_builds)
{
    for (std::uint16_t const build : {std::uint16_t{8606}, std::uint16_t{12340}})
    {
        TestWorld world;
        world.account(1).totp_secret = totp_secret;
        LoginSession session{world.services(), test_ip};
        TestClient client{build, "player", "player"};
        ProofOptions options;
        options.second_factor = world.code();
        auto const trace = run_login(session, client, options);
        BOOST_REQUIRE(trace.server_challenge.has_value());
        BOOST_TEST(trace.server_challenge->security_flags == security_flag::authenticator);
        BOOST_TEST(trace.challenge.send.size() == 120u); // one more byte: the code is required
        auto const answer = decode_proof_answer(trace.proof.send, client.build());
        BOOST_REQUIRE(answer.has_value());
        BOOST_TEST(answer->result == AuthResult::success);
        BOOST_TEST(client.check_server_proof(*answer->server_proof));
    }
}

BOOST_AUTO_TEST_CASE(pin_on_classic_builds)
{
    for (auto const build : classic_builds)
    {
        TestWorld world;
        world.account(1).totp_secret = totp_secret;
        LoginSession session{world.services(), test_ip};
        TestClient client{build, "player", "player"};
        ProofOptions options;
        options.second_factor = world.code();
        auto const trace = run_login(session, client, options);
        BOOST_REQUIRE(trace.server_challenge.has_value());
        BOOST_TEST(trace.server_challenge->security_flags == security_flag::pin);
        BOOST_TEST(trace.server_challenge->pin_grid_seed == 0u);
        BOOST_TEST(trace.challenge.send.size() == 139u); // grid seed and PIN salt
        auto const answer = decode_proof_answer(trace.proof.send, client.build());
        BOOST_REQUIRE(answer.has_value());
        BOOST_TEST(answer->result == AuthResult::success);
        BOOST_TEST(session.state() == LoginState::authenticated);
    }
}

// Found by fuzzing: a PIN proof arriving in pieces must wait for its PIN data.
BOOST_AUTO_TEST_CASE(pin_proof_in_pieces)
{
    TestWorld world;
    world.account(1).totp_secret = totp_secret;
    LoginSession session{world.services(), test_ip};
    TestClient client{5875, "player", "player"};
    auto const answer = decode_challenge_answer(session.receive(client.logon_challenge()).send);
    BOOST_REQUIRE(answer.has_value());
    ProofOptions options;
    options.second_factor = world.code();
    auto const proof = *client.logon_proof(*answer->challenge, options);
    BOOST_REQUIRE(proof.size() == 111u);
    std::span<const std::uint8_t> const bytes{proof};
    auto const first = session.receive(bytes.first(80));
    BOOST_TEST(first.send.empty());
    BOOST_TEST(!first.close);
    auto const rest = session.receive(bytes.subspan(80));
    BOOST_TEST(decode_proof_answer(rest.send, client.build())->result == AuthResult::success);
    BOOST_TEST(session.state() == LoginState::authenticated);
}

BOOST_AUTO_TEST_CASE(codes_around_the_current_one)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}})
    {
        for (std::int64_t const step : {-1, 0, 1})
        {
            TestWorld world;
            world.account(1).totp_secret = totp_secret;
            LoginSession session{world.services(), test_ip};
            TestClient client{build, "player", "player"};
            ProofOptions options;
            options.second_factor = world.code(step);
            login_ok(world, session, client, options);
        }
        for (std::int64_t const step : {-3, 2})
        {
            TestWorld world;
            world.account(1).totp_secret = totp_secret;
            TestClient client{build, "player", "player"};
            ProofOptions options;
            options.second_factor = world.code(step);
            auto const out = failed_proof(world, client, options);
            BOOST_TEST(hex(out.send) == proof_failure_hex(build));
            BOOST_TEST(failure_of(out) == FailReason::wrong_second_factor);
            BOOST_TEST(has_wrong_password(out)); // counted as a password guess is
        }
    }
}

// Whoever saw the code typed, and has the password, is too late.
BOOST_AUTO_TEST_CASE(a_code_works_once)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}, std::uint16_t{12340}})
    {
        TestWorld world;
        world.account(1).totp_secret = totp_secret;
        world.account(2).totp_secret = totp_secret;
        auto const with = [&](std::string const& code) {
            LoginSession session{world.services(), test_ip};
            TestClient client{build, "player", "player"};
            ProofOptions options;
            options.second_factor = code;
            return run_login(session, client, options).proof;
        };
        auto const code = world.code();
        BOOST_TEST(has_success(with(code)));
        for (int i = 0; i < 2; ++i)
        {
            auto const again = with(code);
            BOOST_TEST(hex(again.send) == proof_failure_hex(build)); // as a wrong one
            BOOST_TEST(failure_of(again) == FailReason::used_second_factor);
            BOOST_TEST(!has_wrong_password(again));
        }
        BOOST_TEST(failure_of(with(world.code(-1))) == FailReason::used_second_factor); // one before it, seen earlier
        BOOST_TEST(has_success(with(world.code(1))));
        world.clock.advance(60);
        BOOST_TEST(has_success(with(world.code())));
        // Of this account only.
        LoginSession session{world.services(), test_ip};
        TestClient other{build, "gm", "gm"};
        ProofOptions options;
        options.second_factor = world.code();
        BOOST_TEST(has_success(run_login(session, other, options).proof));
    }
}

// A client that leaves the flag out does not go around the code.
BOOST_AUTO_TEST_CASE(second_factor_cannot_be_left_out)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{6141}, std::uint16_t{8606}})
    {
        TestWorld world;
        world.account(1).totp_secret = totp_secret;
        TestClient client{build, "player", "player"};
        ProofOptions options;
        options.omit_second_factor = true;
        auto const out = failed_proof(world, client, options);
        BOOST_TEST(hex(out.send) == proof_failure_hex(build));
        BOOST_TEST(failure_of(out) == FailReason::missing_second_factor);
    }
}

// The code left empty in the client's dialog: refused with a message, as a wrong one.
BOOST_AUTO_TEST_CASE(empty_code_is_a_wrong_code)
{
    TestWorld world;
    world.account(1).totp_secret = totp_secret;
    TestClient client{12340, "player", "player"};
    ProofOptions options;
    options.second_factor = "";
    auto const out = failed_proof(world, client, options);
    BOOST_TEST(hex(out.send) == "01040000");
    BOOST_TEST(failure_of(out) == FailReason::wrong_second_factor);
}

BOOST_AUTO_TEST_CASE(wrong_password_is_checked_before_the_code)
{
    TestWorld world;
    world.account(1).totp_secret = totp_secret;
    TestClient client{8606, "player", "wrong"};
    ProofOptions options;
    options.second_factor = world.code();
    auto const out = failed_proof(world, client, options);
    BOOST_TEST(failure_of(out) == FailReason::wrong_password);
    BOOST_TEST(has_wrong_password(out));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(wrong_password_ban)

BOOST_AUTO_TEST_CASE(ip_ban_after_max_count)
{
    TestWorld world;
    WrongPassPolicy policy;
    policy.max_count = 2;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        TestClient client{8606, "player", "wrong"};
        auto const out = failed_proof(world, client);
        for (auto const& event : out.events)
            world.accounts.apply(event, world.clock.unix_now(), policy);
    }
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000d");
    world.clock.advance(policy.ban_time.count());
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
}

BOOST_AUTO_TEST_CASE(account_ban_and_reset_on_success)
{
    TestWorld world;
    WrongPassPolicy policy;
    policy.max_count = 2;
    policy.target = WrongPassPolicy::Target::account;

    auto const fail_once = [&] {
        TestClient client{8606, "player", "wrong"};
        auto const out = failed_proof(world, client);
        for (auto const& event : out.events)
            world.accounts.apply(event, world.clock.unix_now(), policy);
    };
    fail_once();
    BOOST_TEST(world.accounts.failed_logins(1) == 1u);
    {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, "player", "player"};
        auto const trace = run_login(session, client);
        for (auto const& event : trace.proof.events)
            world.accounts.apply(event, world.clock.unix_now(), policy);
        BOOST_TEST(world.accounts.failed_logins(1) == 0u);
    }
    fail_once();
    fail_once();
    auto const out = refused_challenge(world, TestClient{8606, "player", "player"});
    BOOST_TEST(hex(out.send) == "00000c");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(reconnect)

namespace
{
// Logs in on one session, then returns a client holding the session key, as after a lost world connection.
TestClient logged_in_client(TestWorld& world, std::uint16_t build = 8606)
{
    LoginSession session{world.services(), test_ip};
    TestClient client{build, "player", "player", 99};
    login_ok(world, session, client);
    return client;
}

Output reconnect_challenge(LoginSession& session, TestClient const& client)
{
    return session.receive(client.reconnect_challenge());
}

void check_closed(LoginSession const& session, Output const& out, FailReason reason)
{
    BOOST_TEST(out.send.empty());
    BOOST_TEST(out.close);
    BOOST_TEST(session.state() == LoginState::closed);
    BOOST_TEST(failure_of(out) == reason);
}
} // namespace

BOOST_AUTO_TEST_CASE(reconnect_after_login)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}, std::uint16_t{12340}})
    {
        TestWorld world;
        auto client = logged_in_client(world, build);
        LoginSession session{world.services(), test_ip};
        auto const challenge = reconnect_challenge(session, client);
        BOOST_TEST(challenge.send.size() == 34u);
        BOOST_TEST(session.state() == LoginState::reconnect_proof);
        auto const proof = client.reconnect_proof(challenge.send);
        BOOST_REQUIRE(proof.has_value());
        auto const out = session.receive(*proof);
        BOOST_TEST(hex(out.send) == (build == 5875 ? "0300" : "03000000"));
        BOOST_TEST((decode_reconnect_answer(out.send, build) == AuthResult::success));
        BOOST_TEST(session.state() == LoginState::authenticated);
        auto const* success = success_of(out);
        BOOST_REQUIRE(success != nullptr);
        BOOST_TEST(success->reconnect);
        BOOST_TEST(timer_is(out, 120s));

        auto const list = session.receive(TestClient::realm_list_request());
        BOOST_TEST(decode_realm_list(list.send, client.family()).has_value());
    }
}

BOOST_AUTO_TEST_CASE(wrong_session_key_closes_without_answer)
{
    TestWorld world;
    auto client = logged_in_client(world);
    client.set_session_key({});
    LoginSession session{world.services(), test_ip};
    auto const proof = client.reconnect_proof(reconnect_challenge(session, client).send);
    auto const out = session.receive(*proof);
    BOOST_TEST(out.send.empty());
    BOOST_TEST(out.close);
    BOOST_TEST(failure_of(out) == FailReason::wrong_session_proof);
}

BOOST_AUTO_TEST_CASE(no_session_and_unknown_account_look_the_same)
{
    TestWorld world;
    for (std::string const name : {"player", "nobody"})
    {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, name, name};
        auto const challenge = reconnect_challenge(session, client);
        BOOST_TEST(challenge.send.size() == 34u); // a challenge, whatever the account
        auto const out = session.receive(*client.reconnect_proof(challenge.send));
        BOOST_TEST(out.send.empty());
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == (name == "player" ? FailReason::no_session : FailReason::unknown_account));
    }
}

BOOST_AUTO_TEST_CASE(expired_session_key)
{
    TestWorld world;
    auto client = logged_in_client(world);
    world.clock.advance(world.settings.session_key_lifetime.count());
    LoginSession session{world.services(), test_ip};
    auto const out = session.receive(*client.reconnect_proof(reconnect_challenge(session, client).send));
    BOOST_TEST(failure_of(out) == FailReason::no_session);
}

// Refused by closing: no client reads a failure there (they wait for 18 bytes, then drop the connection without a
// message), and the full login that follows gives the reason.
BOOST_AUTO_TEST_CASE(reconnect_checks_bans_and_lock)
{
    {
        TestWorld world;
        auto const client = logged_in_client(world);
        world.account(1).bans.push_back(AccountBan{std::nullopt});
        LoginSession session{world.services(), test_ip};
        check_closed(session, reconnect_challenge(session, client), FailReason::banned);
    }
    {
        TestWorld world;
        auto const client = logged_in_client(world);
        world.account(1).bans.push_back(AccountBan{test_epoch + 60});
        LoginSession session{world.services(), test_ip};
        check_closed(session, reconnect_challenge(session, client), FailReason::suspended);
    }
    {
        TestWorld world;
        auto const client = logged_in_client(world);
        world.account(1).ip_locked = true;
        world.account(1).locked_ip = "198.51.100.1";
        LoginSession session{world.services(), test_ip};
        check_closed(session, reconnect_challenge(session, client), FailReason::ip_locked);
    }
    {
        TestWorld world;
        auto const client = logged_in_client(world);
        world.accounts.ban_ip(test_ip, std::nullopt);
        LoginSession session{world.services(), test_ip};
        check_closed(session, reconnect_challenge(session, client), FailReason::ip_banned);
    }
    {
        TestWorld world;
        auto const client = logged_in_client(world);
        world.accounts.set_unavailable(true);
        LoginSession session{world.services(), test_ip};
        check_closed(session, reconnect_challenge(session, client), FailReason::store_failure);
    }
}

// Limited after its login: its key does not bring it back.
BOOST_AUTO_TEST_CASE(reconnect_checks_the_allowed_clients)
{
    for (std::uint16_t const build : {std::uint16_t{5875}, std::uint16_t{8606}, std::uint16_t{12340}})
        BOOST_TEST_CONTEXT("build " << build)
        {
            TestWorld world;
            auto client = logged_in_client(world, build);
            for (bool const allowed : {false, true})
            {
                auto const* const others = build == 5875 ? "tbc wotlk" : "classic";
                world.account(1).clients = allowed ? AllowedClients{} : AllowedClients::stored(others);
                LoginSession session{world.services(), test_ip};
                auto const challenge = reconnect_challenge(session, client);
                auto const out = session.receive(client.reconnect_proof(challenge.send).value());
                BOOST_TEST(has_success(out) == allowed);
                if (!allowed)
                {
                    BOOST_TEST(failure_of(out) == FailReason::client_not_allowed);
                    BOOST_TEST(hex(out.send) == "0309");
                }
            }
        }
}

BOOST_AUTO_TEST_CASE(strict_version_check_on_reconnect)
{
    TestWorld world;
    world.settings.strict_version_check = true;
    auto client = logged_in_client(world);
    {
        LoginSession session{world.services(), test_ip};
        auto const out = session.receive(*client.reconnect_proof(reconnect_challenge(session, client).send));
        BOOST_TEST(hex(out.send) == "03000000");
    }
    {
        LoginSession session{world.services(), test_ip};
        auto proof = *client.reconnect_proof(reconnect_challenge(session, client).send);
        proof[1 + 16 + 20] ^= 0x01; // first byte of R3
        auto const out = session.receive(proof);
        BOOST_TEST(hex(out.send) == "0309");
        check_waits_for_the_client(world, session, out);
        BOOST_TEST(failure_of(out) == FailReason::version_mismatch);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(protocol_errors)

BOOST_AUTO_TEST_CASE(out_of_state_commands_close_without_answer)
{
    TestWorld world;
    {
        LoginSession session{world.services(), test_ip};
        auto const out = session.receive(TestClient::realm_list_request()); // realm list before login
        BOOST_TEST(out.send.empty());
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::unexpected_command);
    }
    {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, "player", "player"};
        (void)session.receive(client.logon_challenge());
        auto const out = session.receive(client.logon_challenge()); // a second challenge
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::unexpected_command);
    }
    {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, "player", "player"};
        login_ok(world, session, client);
        auto const out = session.receive(client.logon_challenge()); // a challenge once authenticated
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::unexpected_command);
    }
    {
        LoginSession session{world.services(), test_ip};
        auto const out = session.receive(bytes_of({0x31, 0, 0, 0})); // patch transfer: not implemented
        BOOST_TEST(out.close);
    }
}

BOOST_AUTO_TEST_CASE(malformed_challenges_close)
{
    TestWorld world;
    TestClient client{8606, "player", "player"};
    auto const good = client.logon_challenge();
    auto const size = good.size();
    if (size <= 8) // a challenge always carries its header and a name: makes the size known to the optimiser too
    {
        BOOST_FAIL("logon challenge too short");
        return;
    }

    auto too_long = good;
    too_long[2] = 200; // body size larger than any valid challenge
    auto mismatched = good;
    mismatched[size - 1] = 'X';
    mismatched[size - 1 - 6] = 7; // name length no longer matches the body size

    for (auto const& bytes : {too_long, mismatched})
    {
        LoginSession session{world.services(), test_ip};
        auto const out = session.receive(bytes);
        BOOST_TEST(out.send.empty());
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::malformed);
    }

    // A name of 17 characters cannot be sent: the body size is out of range.
    LoginSession session{world.services(), test_ip};
    TestClient long_name{8606, "abcdefghijklmnopq", "x"};
    BOOST_TEST(failure_of(session.receive(long_name.logon_challenge())) == FailReason::malformed);
}

BOOST_AUTO_TEST_CASE(byte_by_byte_delivery)
{
    TestWorld world;
    LoginSession session{world.services(), test_ip};
    TestClient client{12340, "player", "player"};
    auto const challenge = client.logon_challenge();
    Output last;
    for (std::size_t i = 0; i < challenge.size(); ++i)
    {
        last = session.receive(std::span<const std::uint8_t>{&challenge[i], 1});
        if (i + 1 < challenge.size())
        {
            BOOST_TEST(last.send.empty());
            BOOST_TEST(!last.timer.has_value()); // partial data never re-arms the timer
        }
    }
    auto const answer = decode_challenge_answer(last.send);
    BOOST_REQUIRE(answer.has_value());
    auto const proof = *client.logon_proof(*answer->challenge);
    for (std::size_t i = 0; i < proof.size(); ++i)
        last = session.receive(std::span<const std::uint8_t>{&proof[i], 1});
    BOOST_TEST(session.state() == LoginState::authenticated);
}

BOOST_AUTO_TEST_CASE(several_commands_in_one_read)
{
    TestWorld world;
    world.realms.add(RealmEntry{1, "Realm", "127.0.0.1:8085", 0, 0, 1, 0, 0.0f, {8606}, true});
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "player"};
    login_ok(world, session, client);
    auto requests = TestClient::realm_list_request();
    auto const second = TestClient::realm_list_request();
    requests.insert(requests.end(), second.begin(), second.end());
    auto const out = session.receive(requests);
    BOOST_TEST(!out.close);
    auto const half = out.send.size() / 2;
    BOOST_TEST(decode_realm_list(std::span<const std::uint8_t>{out.send}.first(half), client.family()).has_value());
    BOOST_TEST(decode_realm_list(std::span<const std::uint8_t>{out.send}.subspan(half), client.family()).has_value());
}

BOOST_AUTO_TEST_CASE(flood_is_cut)
{
    TestWorld world;
    LoginSession session{world.services(), test_ip};
    std::vector<std::uint8_t> flood(2000, 0x00);
    auto const out = session.receive(flood);
    BOOST_TEST(out.close);
    BOOST_TEST(failure_of(out) == FailReason::malformed);
}

BOOST_AUTO_TEST_CASE(idle_timeout_in_every_state)
{
    TestWorld world;
    {
        LoginSession session{world.services(), test_ip};
        (void)session.start();
        auto const out = session.timeout();
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::timeout);
        BOOST_TEST(session.state() == LoginState::closed);
    }
    {
        LoginSession session{world.services(), test_ip};
        TestClient client{8606, "player", "player"};
        login_ok(world, session, client);
        auto const out = session.timeout();
        BOOST_TEST(out.close);
        BOOST_TEST(failure_of(out) == FailReason::timeout);
    }
}

BOOST_AUTO_TEST_CASE(closed_session_stays_closed)
{
    TestWorld world;
    LoginSession session{world.services(), test_ip};
    (void)session.receive(bytes_of({0x10}));
    BOOST_TEST(session.state() == LoginState::closed);
    TestClient client{8606, "player", "player"};
    auto const out = session.receive(client.logon_challenge());
    BOOST_TEST(out.close);
    BOOST_TEST(out.send.empty());
    BOOST_TEST(out.events.empty());
    BOOST_TEST(session.timeout().events.empty());
}

BOOST_AUTO_TEST_CASE(corrupted_proof_is_a_wrong_password)
{
    TestWorld world;
    TestClient client{8606, "player", "player"};
    ProofOptions options;
    options.corrupt_proof = true;
    auto const out = failed_proof(world, client, options);
    BOOST_TEST(hex(out.send) == "01040000");
    BOOST_TEST(failure_of(out) == FailReason::wrong_password);
}

BOOST_AUTO_TEST_SUITE_END()

// A refusal with an answer leaves the connection open: closed at once, the client may see the end of
// the connection before the answer and show "Disconnected" instead of the message. It closes it itself once it has
// read the answer; until then nothing more is read, so no second try on the same connection.
BOOST_AUTO_TEST_SUITE(refusals)

BOOST_AUTO_TEST_CASE(second_proof_after_a_wrong_password_is_not_read)
{
    TestWorld world;
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "wrong"};
    auto const trace = run_login(session, client);
    BOOST_REQUIRE(trace.server_challenge.has_value());
    BOOST_TEST(hex(trace.proof.send) == "01040000");
    BOOST_TEST(has_wrong_password(trace.proof));
    BOOST_TEST(session.state() == LoginState::refused);

    // Even the right password, proven against the same challenge: closed without an answer, counted nowhere.
    TestClient right{8606, "player", "player"};
    auto const proof = right.logon_proof(*trace.server_challenge);
    BOOST_REQUIRE(proof.has_value());
    auto const out = session.receive(*proof);
    BOOST_TEST(out.send.empty());
    BOOST_TEST(out.close);
    BOOST_TEST(out.events.empty());
    BOOST_TEST(session.state() == LoginState::closed);
    BOOST_TEST(!world.session_keys.find("PLAYER", world.clock.unix_now()).has_value());
}

BOOST_AUTO_TEST_CASE(bytes_after_the_refused_command_close)
{
    TestWorld world;
    world.account(1).bans.push_back(AccountBan{std::nullopt});
    LoginSession session{world.services(), test_ip};
    TestClient client{8606, "player", "player"};
    auto bytes = client.logon_challenge();
    auto const again = client.logon_challenge();
    bytes.insert(bytes.end(), again.begin(), again.end()); // in the same read
    auto const out = session.receive(bytes);
    BOOST_TEST(hex(out.send) == "000003"); // the answer still goes out, then the connection closes
    BOOST_TEST(out.close);
    BOOST_TEST(out.events.size() == 1u);
    BOOST_TEST(failure_of(out) == FailReason::banned);
    BOOST_TEST(session.state() == LoginState::closed);
}

BOOST_AUTO_TEST_CASE(refused_timeout_closes_a_client_that_stays)
{
    TestWorld world;
    world.settings.refused_timeout = 2s;
    LoginSession session{world.services(), test_ip};
    TestClient client{5875, "player", "wrong"};
    auto const trace = run_login(session, client);
    BOOST_TEST(hex(trace.proof.send) == "0104");
    BOOST_TEST(timer_is(trace.proof, 2s));
    BOOST_TEST(trace.proof.events.size() == 2u); // WrongPassword and LoginFailed: the failure is reported once
    auto const out = session.timeout();
    BOOST_TEST(out.close);
    BOOST_TEST(out.send.empty());
    BOOST_TEST(out.events.empty());
    BOOST_TEST(session.state() == LoginState::closed);
}

BOOST_AUTO_TEST_SUITE_END()
