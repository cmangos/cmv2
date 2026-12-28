// SPDX-License-Identifier: MIT
// Packet sizes, decoding and encoding of the login protocol.
#include <boost/test/unit_test.hpp>

#include "login/protocol/testing/TestWorld.h"

#include "login/protocol/Builds.h"
#include "login/protocol/Protocol.h"

#include <array>
#include <optional>
#include <vector>

using namespace cm::login;
using namespace cm::login::test;

namespace
{
template <std::size_t N>
std::array<std::uint8_t, N> sequence(std::uint8_t first)
{
    std::array<std::uint8_t, N> out{};
    for (std::size_t i = 0; i < N; ++i)
        out[i] = static_cast<std::uint8_t>(first + i);
    return out;
}

// The error of a result, or nothing when it succeeded: `error_of(f(...)) == e` fails cleanly on a success, where
// `f(...).error()` would read the error of a value (undefined behaviour).
template <class T>
std::optional<ParseError> error_of(cm::expected<T, ParseError> const& result)
{
    if (result)
        return std::nullopt;
    return result.error();
}

// A logon proof of the given family, flags and extra bytes.
std::vector<std::uint8_t> proof_bytes(std::uint8_t flags, std::vector<std::uint8_t> const& extra)
{
    std::vector<std::uint8_t> out(logon_proof_size, 0);
    out[0] = 0x01;
    out[logon_proof_size - 1] = flags;
    out.insert(out.end(), extra.begin(), extra.end());
    return out;
}
} // namespace

BOOST_AUTO_TEST_SUITE(protocol)

BOOST_AUTO_TEST_CASE(builds)
{
    BOOST_TEST(find_accepted_build(5875).has_value());
    BOOST_TEST(find_accepted_build(6141).has_value());
    BOOST_TEST(find_accepted_build(8606).value().minor == 4);
    BOOST_TEST(find_accepted_build(12340).value().hotfix == 'a');
    BOOST_TEST(find_accepted_build(20000).value().build == 20000);
    BOOST_TEST(!find_accepted_build(6142).has_value());
    BOOST_TEST(!find_accepted_build(8605).has_value());
    BOOST_TEST(!find_accepted_build(13929).has_value());
    BOOST_TEST((family_of(6141) == ClientFamily::classic));
    BOOST_TEST((family_of(8606) == ClientFamily::modern));
}

BOOST_AUTO_TEST_CASE(challenge_frame_and_fields)
{
    TestClient client{8606, "player", "x"};
    auto const bytes = client.logon_challenge();
    BOOST_TEST(bytes.size() == 4u + 30u + 6u);

    std::span<const std::uint8_t> const all{bytes};
    BOOST_TEST(*challenge_frame_size(all.first(0)) == 0u);
    BOOST_TEST(*challenge_frame_size(all.first(3)) == 0u);
    BOOST_TEST(*challenge_frame_size(all.first(bytes.size() - 1)) == 0u);
    BOOST_TEST(*challenge_frame_size(all) == bytes.size());

    auto const request = parse_challenge(all);
    BOOST_REQUIRE(request.has_value());
    BOOST_TEST((request->command == Command::logon_challenge));
    BOOST_TEST(request->game == "WoW");
    BOOST_TEST(request->major == 2);
    BOOST_TEST(request->minor == 4);
    BOOST_TEST(request->bugfix == 3);
    BOOST_TEST(request->build == 8606);
    BOOST_TEST(request->platform == "x86");
    BOOST_TEST(request->os == "Win");
    BOOST_TEST(request->locale == "enUS");
    BOOST_TEST(request->timezone_bias == 60u);
    BOOST_TEST(request->account == "PLAYER");

    auto const reconnect = parse_challenge(client.reconnect_challenge());
    BOOST_REQUIRE(reconnect.has_value());
    BOOST_TEST((reconnect->command == Command::reconnect_challenge));
}

BOOST_AUTO_TEST_CASE(challenge_rejections)
{
    TestClient client{8606, "player", "x"};
    auto const good = client.logon_challenge();

    auto wrong_command = good;
    wrong_command[0] = 0x01;
    BOOST_TEST((error_of(challenge_frame_size(wrong_command)) == ParseError::unexpected_command));

    auto too_small = good;
    too_small[2] = 30; // no room for a name
    too_small[3] = 0;
    BOOST_TEST((error_of(challenge_frame_size(too_small)) == ParseError::malformed));

    auto control_char = good;
    control_char.back() = 0x01;
    BOOST_TEST((error_of(parse_challenge(control_char)) == ParseError::malformed));

    auto trailing = good;
    trailing.push_back(0);
    BOOST_TEST((error_of(parse_challenge(trailing)) == ParseError::malformed));
}

// "PLAYER#US": the region is not in the name the password proves.
BOOST_AUTO_TEST_CASE(account_with_its_region)
{
    auto const request_of = [](std::uint16_t build, std::string_view name) {
        return parse_challenge(TestClient{build, name, "x"}.logon_challenge());
    };
    for (std::uint16_t const build : {std::uint16_t{8606}, std::uint16_t{12340}})
    {
        auto const decorated = request_of(build, "ABCDEFGHIJKLMNOP#US"); // the longest: 16 and 3
        BOOST_REQUIRE(decorated.has_value());
        BOOST_TEST(decorated->account == "ABCDEFGHIJKLMNOP#US");
        BOOST_TEST(decorated->identity == "ABCDEFGHIJKLMNOP");
        BOOST_TEST(request_of(build, "PLAYER")->identity == "PLAYER");
        BOOST_TEST((error_of(request_of(build, "#US")) == ParseError::malformed));
        BOOST_TEST((error_of(request_of(build, "ABCDEFGHIJKLMNOPQ")) == ParseError::malformed));
        BOOST_TEST((error_of(request_of(build, "ABCDEFGHIJKLMNOPQ#U")) == ParseError::malformed));
    }
    // 1.12 proves the whole name.
    BOOST_TEST(request_of(5875, "PLAYER#US")->identity == "PLAYER#US");
    BOOST_TEST((error_of(request_of(5875, "ABCDEFGHIJKLMNOP#US")) == ParseError::malformed));
}

BOOST_AUTO_TEST_CASE(logon_proof_sizes)
{
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(0, {}), ClientFamily::classic) == 75u);
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(0, {}), ClientFamily::modern) == 75u);
    // Found by fuzzing: the PIN data must be there before the frame is complete.
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(security_flag::pin, {}), ClientFamily::classic) == 0u);
    BOOST_TEST(*logon_proof_frame_size(
                   proof_bytes(security_flag::pin, std::vector<std::uint8_t>(35, 0)), ClientFamily::classic) == 0u);
    BOOST_TEST(*logon_proof_frame_size(
                   proof_bytes(security_flag::pin, std::vector<std::uint8_t>(36, 0)), ClientFamily::classic) == 111u);
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(security_flag::authenticator, {}), ClientFamily::modern) == 0u);
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(security_flag::authenticator, {6}), ClientFamily::modern) == 0u);
    BOOST_TEST(*logon_proof_frame_size(
                   proof_bytes(security_flag::authenticator, {6, '1', '2', '3', '4', '5', '6'}), ClientFamily::modern) ==
        82u);
    BOOST_TEST(*logon_proof_frame_size(std::vector<std::uint8_t>(74, 1), ClientFamily::modern) == 0u);

    // Flags of the other family, unknown flags, empty or too long codes.
    auto const proof_error = [](std::uint8_t flags, std::vector<std::uint8_t> const& extra, ClientFamily family) {
        return error_of(logon_proof_frame_size(proof_bytes(flags, extra), family));
    };
    BOOST_TEST((proof_error(security_flag::authenticator, {}, ClientFamily::classic) == ParseError::malformed));
    BOOST_TEST((proof_error(security_flag::pin, {}, ClientFamily::modern) == ParseError::malformed));
    BOOST_TEST((proof_error(security_flag::matrix, {}, ClientFamily::classic) == ParseError::malformed));
    // An empty code is a packet like any other: the player typed nothing.
    BOOST_TEST(*logon_proof_frame_size(proof_bytes(security_flag::authenticator, {0}), ClientFamily::modern) == 76u);
    BOOST_TEST((proof_error(security_flag::authenticator, {17}, ClientFamily::modern) == ParseError::malformed));
    BOOST_TEST(
        (error_of(logon_proof_frame_size(bytes_of({0x00}), ClientFamily::modern)) == ParseError::unexpected_command));
}

BOOST_AUTO_TEST_CASE(logon_proof_fields)
{
    std::vector<std::uint8_t> extra(36, 0xAB);
    auto const pin = parse_logon_proof(proof_bytes(security_flag::pin, extra), ClientFamily::classic);
    BOOST_REQUIRE(pin.has_value());
    BOOST_REQUIRE(pin->pin.has_value());
    BOOST_TEST(pin->pin.value().client_salt[0] == 0xAB);
    BOOST_TEST(!pin->authenticator_code.has_value());

    auto const code = parse_logon_proof(
        proof_bytes(security_flag::authenticator, {3, '1', '2', '3'}), ClientFamily::modern);
    BOOST_REQUIRE(code.has_value());
    BOOST_TEST(code->authenticator_code.value() == "123");

    BOOST_TEST((error_of(parse_logon_proof(proof_bytes(0, {0}), ClientFamily::modern)) == ParseError::malformed));
}

BOOST_AUTO_TEST_CASE(fixed_size_commands)
{
    std::vector<std::uint8_t> reconnect(reconnect_proof_size, 0);
    reconnect[0] = 0x03;
    BOOST_TEST(parse_reconnect_proof(reconnect).has_value());
    reconnect.push_back(0);
    BOOST_TEST(!parse_reconnect_proof(reconnect).has_value());

    BOOST_TEST(parse_realm_list_request(TestClient::realm_list_request()).has_value());
    BOOST_TEST(!parse_realm_list_request(bytes_of({0x10, 0, 0, 0})).has_value());
}

BOOST_AUTO_TEST_CASE(server_answers)
{
    BOOST_TEST(hex(encode_challenge_failure(AuthResult::banned)) == "000003");
    BOOST_TEST(hex(encode_build_rejected()) == "000009");
    BOOST_TEST(hex(encode_proof_failure(5875, AuthResult::unknown_account)) == "0104");
    BOOST_TEST(hex(encode_proof_failure(6005, AuthResult::unknown_account)) == "0104");
    BOOST_TEST(hex(encode_proof_failure(6141, AuthResult::unknown_account)) == "01040000");
    // The two more bytes follow the code 4 only.
    BOOST_TEST(hex(encode_proof_failure(5875, AuthResult::db_busy)) == "0108");
    BOOST_TEST(hex(encode_proof_failure(8606, AuthResult::db_busy)) == "0108");
    BOOST_TEST(hex(encode_proof_failure(12340, AuthResult::db_busy)) == "0108");
    BOOST_TEST(hex(encode_proof_version_invalid()) == "0109");
    BOOST_TEST(hex(encode_reconnect_success(ClientFamily::classic)) == "0300");
    BOOST_TEST(hex(encode_reconnect_success(ClientFamily::modern)) == "03000000");
    BOOST_TEST(hex(encode_reconnect_version_invalid()) == "0309");
    BOOST_TEST(encode_reconnect_challenge(RandomBlock{}).size() == 34u);

    cm::crypto::Sha1Digest const m2{};
    BOOST_TEST(encode_proof_success(ClientFamily::classic, m2).size() == 26u);
    auto const modern = encode_proof_success(ClientFamily::modern, m2);
    BOOST_TEST(modern.size() == 32u);
    BOOST_TEST(hex(std::span<const std::uint8_t>{modern}.subspan(22)) == "00008000000000000000"); // account flags
}

// Byte layouts computed independently (Python).
BOOST_AUTO_TEST_CASE(protocol_hashes)
{
    auto const pin = pin_proof_hash(sequence<16>(0), sequence<16>(16), "123456");
    BOOST_REQUIRE(pin.has_value());
    BOOST_TEST(hex(*pin) == "ad6e11b150ebf529a5c44dd6f1ced089a67fb35c");

    auto const reconnect = reconnect_proof_hash("PLAYER", sequence<16>(0), sequence<16>(100), sequence<40>(0));
    BOOST_REQUIRE(reconnect.has_value());
    BOOST_TEST(hex(*reconnect) == "057c5479ead0dbc99a51cdb6b7593c2696ec7ebf");
}

BOOST_AUTO_TEST_SUITE_END()
