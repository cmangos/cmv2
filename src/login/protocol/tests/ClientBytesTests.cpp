// SPDX-License-Identifier: MIT
// Whole connections of the three clients, byte for byte. Both sides were computed by another program (Python), from what the
// original clients write and read, never by the code under test: a mistake made in the server and in the test client alike
// is seen here.
#include <boost/test/unit_test.hpp>

#include "login/protocol/SessionProof.h"
#include "login/protocol/testing/TestWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace cm::login;
using namespace cm::login::test;

namespace
{

struct Recording
{
    std::uint16_t build;
    std::string_view logon_challenge; // client
    std::string_view challenge;
    std::string_view logon_proof; // client
    std::string_view accepted;
    std::string_view realms;
    std::string_view reconnect_challenge; // client
    std::string_view reconnect_random;
    std::string_view reconnect_proof; // client
    std::string_view reconnected;
    std::string_view second_factor_challenge;
    std::string_view second_factor_proof; // client
    std::string_view refused;
};

constexpr std::array<Recording, 3> recordings{{
    { // 1.12.1
        .build = 5875,
        .logon_challenge =
            "00032400576f5700010c01f316363878006e69570053556e653c0000007f00000106504c41594552",
        .challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad34847701013400",
        .logon_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e0000",
        .accepted =
            "0100bbbc56db182757c4b0e030241b8377b760dffc6400000000",
        .realms =
            "10510000000000020100000000416c706861003132372e302e302e313a38303835000000003f0201000600000002426574"
            "612028312c31322c3129003132372e302e302e313a38303835000000c03f0001000200",
        .reconnect_challenge =
            "02022400576f5700010c01f316363878006e69570053556e653c0000007f00000106504c41594552",
        .reconnect_random =
            "02001112131415161718191a1b1c1d1e1f20509abcfe3c1bbd8d7cad348477010134",
        .reconnect_proof =
            "03c1c2c3c4c5c6c7c8c9cacbcccdcecfd0f9561c64d2eef531c985edfa2def57a8a08ccd0bb8ca7355bfcd6ccf6dd6eb71"
            "a23910178dbc458700",
        .reconnected =
            "0300",
        .second_factor_challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad34847701013401000000006162636465666768696a6b6c6d6e6f70",
        .second_factor_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e0001a1a2a3a4a5a6a7a8a9aaabacadaeafb042b49da688ee7e"
            "efa0d61ad4af9c365faf216f28",
        .refused =
            "0104",
    },
    { // 2.4.3
        .build = 8606,
        .logon_challenge =
            "00082400576f57000204039e21363878006e69570053556e653c0000007f00000106504c41594552",
        .challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad34847701013400",
        .logon_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e0000",
        .accepted =
            "0100bbbc56db182757c4b0e030241b8377b760dffc6400008000000000000000",
        .realms =
            "104a00000000000200010000416c706861003132372e302e302e313a38303835000000003f020101060006426574610031"
            "32372e302e302e313a38303835000000c03f0009070204039e211000",
        .reconnect_challenge =
            "02082400576f57000204039e21363878006e69570053556e653c0000007f00000106504c41594552",
        .reconnect_random =
            "02001112131415161718191a1b1c1d1e1f20509abcfe3c1bbd8d7cad348477010134",
        .reconnect_proof =
            "03c1c2c3c4c5c6c7c8c9cacbcccdcecfd0f9561c64d2eef531c985edfa2def57a8a08ccd0bb8ca7355bfcd6ccf6dd6eb71"
            "a23910178dbc458700",
        .reconnected =
            "03000000",
        .second_factor_challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad3484770101340401",
        .second_factor_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e000406333039383438",
        .refused =
            "01040000",
    },
    { // 3.3.5a
        .build = 12340,
        .logon_challenge =
            "00082400576f57000303053430363878006e69570053556e653c0000007f00000106504c41594552",
        .challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad34847701013400",
        .logon_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e0000",
        .accepted =
            "0100bbbc56db182757c4b0e030241b8377b760dffc6400008000000000000000",
        .realms =
            "104a00000000000200010000416c706861003132372e302e302e313a38303835000000003f020101060006426574610031"
            "32372e302e302e313a38303835000000c03f00090703030534301000",
        .reconnect_challenge =
            "02082400576f57000303053430363878006e69570053556e653c0000007f00000106504c41594552",
        .reconnect_random =
            "02001112131415161718191a1b1c1d1e1f20509abcfe3c1bbd8d7cad348477010134",
        .reconnect_proof =
            "03c1c2c3c4c5c6c7c8c9cacbcccdcecfd0f9561c64d2eef531c985edfa2def57a8a08ccd0bb8ca7355bfcd6ccf6dd6eb71"
            "a23910178dbc458700",
        .reconnected =
            "03000000",
        .second_factor_challenge =
            "0000000593f2d488779e28f80b619a1fed871f94be1d63cb920d6fbafbde8db4eb5180010720b79b3e2a87823cab8f5ebf"
            "bf8eb10108535006298b5badbd5b53e1895e644b89202122232425262728292a2b2c2d2e2f303132333435363738393a3b"
            "3c3d3e3f509abcfe3c1bbd8d7cad3484770101340401",
        .second_factor_proof =
            "015f95520bf3a16df42c56a4a9fa250b749c7608f9bef93f2f51040c6302b3686aec732ff159c2e17165a61921ea279f32"
            "5af09949aa937a1ed4f3f68025cdfa08af8ab87d342a344e000406333039383438",
        .refused =
            "01040000",
    },
}};

constexpr std::string_view verifier =
    "0ce87b5299225d459cabdcfe84989cf4f17fab37701bfb134a5b66fb8eacc319";

std::vector<std::uint8_t> from_hex(std::string_view text)
{
    auto const digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(digit(text[i]) * 16 + digit(text[i + 1])));
    return out;
}

// Consecutive values: 41 42 43..., then from another start at the next call.
class FixedRandom final : public cm::crypto::RandomSource
{
public:
    explicit FixedRandom(std::vector<std::uint8_t> starts) : m_starts(std::move(starts)) {}

    [[nodiscard]] cm::expected<void, cm::crypto::CryptoError> fill(std::span<std::uint8_t> out) noexcept override
    {
        auto value = m_next < m_starts.size() ? m_starts[m_next++] : std::uint8_t{0};
        for (auto& byte : out)
            byte = value++;
        return {};
    }

private:
    std::vector<std::uint8_t> m_starts;
    std::size_t m_next = 0;
};

// The account PLAYER, password PLAYER, and two realms: one up, one down that shows its version.
struct RecordedWorld : TestWorld
{
    explicit RecordedWorld(std::uint16_t build)
    {
        AccountRecord account;
        account.id = 1;
        account.name = "PLAYER";
        for (std::size_t i = 0; i < account.salt.size(); ++i)
            account.salt[i] = static_cast<std::uint8_t>(0x20 + i);
        std::ranges::copy(from_hex(verifier), account.verifier.begin());
        accounts.add(account);
        realms.add(RealmEntry{1, "Alpha", "127.0.0.1:8085", 1, 0, 1, 0, 0.5f, {build}, true});
        realms.add(RealmEntry{7, "Beta", "127.0.0.1:8085", 6, realm_flag::specify_build, 9, 0, 1.5f, {build}, false});
        realms.set_characters(1, 1, 2);
    }

    [[nodiscard]] LoginSession connect(cm::crypto::RandomSource& source)
    {
        return LoginSession{LoginServices{accounts, realms, session_keys, clock, source, settings}, test_ip};
    }
};

std::string answer(LoginSession& session, std::string_view request)
{
    return hex(session.receive(from_hex(request)).send);
}

} // namespace

BOOST_AUTO_TEST_SUITE(client_bytes)

BOOST_AUTO_TEST_CASE(login_then_reconnect)
{
    for (auto const& recording : recordings)
    {
        BOOST_TEST_CONTEXT("build " << recording.build)
        {
            RecordedWorld world{recording.build};
            FixedRandom random{{0x41, 0x11}};
            auto login = world.connect(random);
            BOOST_TEST(answer(login, recording.logon_challenge) == recording.challenge);
            BOOST_TEST(answer(login, recording.logon_proof) == recording.accepted);
            BOOST_TEST(answer(login, "1000000000") == recording.realms);

            auto reconnect = world.connect(random);
            BOOST_TEST(answer(reconnect, recording.reconnect_challenge) == recording.reconnect_random);
            BOOST_TEST(answer(reconnect, recording.reconnect_proof) == recording.reconnected);
            BOOST_TEST(answer(reconnect, "1000000000") == recording.realms);
        }
    }
}

// 3.3.5a, set to add its region: "PLAYER#US". The password proves PLAYER, the reconnect proves the name as sent.
BOOST_AUTO_TEST_CASE(account_with_its_region)
{
    constexpr std::string_view logon_challenge =
        "00082700576f57000303053430363878006e69570053556e653c0000007f00000109504c41594552235553";
    constexpr std::string_view reconnect_challenge =
        "02082700576f57000303053430363878006e69570053556e653c0000007f00000109504c41594552235553";
    constexpr std::string_view reconnect_proof =
        "03c1c2c3c4c5c6c7c8c9cacbcccdcecfd058c2e25ec861ec9d683c128f044da6be093d532cb8ca7355bfcd6ccf6dd6eb71a2"
        "3910178dbc458700";
    auto const& recording = recordings[2];
    RecordedWorld world{recording.build};
    FixedRandom random{{0x41, 0x11}};
    auto login = world.connect(random);
    BOOST_TEST(answer(login, logon_challenge) == recording.challenge);
    BOOST_TEST(answer(login, recording.logon_proof) == recording.accepted);

    auto reconnect = world.connect(random);
    BOOST_TEST(answer(reconnect, reconnect_challenge) == recording.reconnect_random);
    BOOST_TEST(answer(reconnect, reconnect_proof) == recording.reconnected);
}

BOOST_AUTO_TEST_CASE(second_factor)
{
    for (auto const& recording : recordings)
    {
        BOOST_TEST_CONTEXT("build " << recording.build)
        {
            RecordedWorld world{recording.build};
            world.account(1).totp_secret = totp_secret;
            FixedRandom random{{0x41, 0x61}};
            auto login = world.connect(random);
            BOOST_TEST(answer(login, recording.logon_challenge) == recording.second_factor_challenge);
            BOOST_TEST(answer(login, recording.second_factor_proof) == recording.accepted);

            // The next day the same code is wrong.
            world.clock.advance(86400);
            FixedRandom again{{0x41, 0x61}};
            auto late = world.connect(again);
            BOOST_TEST(answer(late, recording.logon_challenge) == recording.second_factor_challenge);
            BOOST_TEST(answer(late, recording.second_factor_proof) == recording.refused);
        }
    }
}

BOOST_AUTO_TEST_CASE(refusals)
{
    for (auto const& recording : recordings)
    {
        BOOST_TEST_CONTEXT("build " << recording.build)
        {
            RecordedWorld world{recording.build};
            FixedRandom random{{0x41}};
            auto login = world.connect(random);
            BOOST_TEST(answer(login, recording.logon_challenge) == recording.challenge);
            auto wrong = from_hex(recording.logon_proof);
            wrong[33] ^= 1; // M1
            BOOST_TEST(hex(login.receive(wrong).send) == recording.refused);

            world.account(1).bans.push_back(AccountBan{std::nullopt});
            auto banned = world.connect(random);
            BOOST_TEST(answer(banned, recording.logon_challenge) == "000003");
        }
    }
}

// The test client writes what the original clients write.
BOOST_AUTO_TEST_CASE(test_client_packets)
{
    for (auto const& recording : recordings)
    {
        TestClient const client{recording.build, "player", "player"};
        BOOST_TEST(hex(client.logon_challenge()) == recording.logon_challenge);
        BOOST_TEST(hex(client.reconnect_challenge()) == recording.reconnect_challenge);
        BOOST_TEST(hex(TestClient::realm_list_request()) == "1000000000");
    }
}

// ... and cuts the server's answers where they do: complete at the last byte, not before, and nothing left over.
BOOST_AUTO_TEST_CASE(answer_sizes)
{
    for (auto const& recording : recordings)
    {
        for (auto const text : {recording.challenge, recording.accepted, recording.realms, recording.reconnect_random,
                 recording.reconnected, recording.second_factor_challenge, recording.refused})
        {
            auto const bytes = from_hex(text);
            std::span<const std::uint8_t> const all{bytes};
            for (std::size_t length = 0; length < bytes.size(); ++length)
                BOOST_TEST(answer_size(all.first(length), recording.build).value() == 0u);
            BOOST_TEST(answer_size(all, recording.build).value() == bytes.size());
        }
    }
    // Two bytes too many after a reconnect: 1.12.1 takes them, and the realm list's first, for a refused challenge.
    auto const realms = from_hex("0000" + std::string{recordings[0].realms});
    BOOST_TEST(answer_size(realms, 5875).value() == 3u);
    BOOST_TEST(!answer_size(from_hex("55aa"), 8606).has_value());
    BOOST_TEST(!decode_proof_answer(from_hex("01040000"), 5875).has_value());
    BOOST_TEST(!decode_proof_answer(from_hex("0104"), 12340).has_value());
    BOOST_TEST(!decode_proof_answer(from_hex("01080000"), 12340).has_value());
    BOOST_TEST(!decode_reconnect_answer(from_hex("03000000"), 5875).has_value());
    BOOST_TEST(!decode_reconnect_answer(from_hex("0300"), 8606).has_value());
}

BOOST_AUTO_TEST_CASE(session_proof)
{
    constexpr std::string_view expected = "78563412f0debc9ab5c904ce4a2a1a29150251bbd7b0c4e2a8099421";
    cm::crypto::srp6::SessionKey key{};
    std::ranges::copy(
        from_hex("dbbb1ce2f4be5114087f1cb5cd2860110f37aa37c6508a262e801c99535b20e82119a2aeea5c567f"), key.begin());
    BOOST_TEST(hex(make_session_proof("PLAYER", key, 0x12345678, 0x9ABCDEF0)) == expected);

    BOOST_TEST(client_family_of(5875).value_or("") == "classic-1.12.1");
    BOOST_TEST(client_family_of(8606).value_or("") == "tbc-2.4.3");
    BOOST_TEST(client_family_of(12340).value_or("") == "wotlk-3.3.5");
    BOOST_TEST(!client_family_of(4000).has_value());

    auto const proof = from_hex(expected);
    for (std::string_view const family : {"classic-1.12.1", "tbc-2.4.3", "wotlk-3.3.5"})
        BOOST_TEST(check_session_proof(family, "PLAYER", key, proof));
    BOOST_TEST(!check_session_proof("cata-4.3.4", "PLAYER", key, proof));
    BOOST_TEST(!check_session_proof("tbc-2.4.3", "OTHER", key, proof));
    BOOST_TEST(!check_session_proof("tbc-2.4.3", "PLAYER", key, std::span<const std::uint8_t>{proof}.first(27)));
    BOOST_TEST(!check_session_proof("tbc-2.4.3", "PLAYER", {}, proof));
    for (std::size_t i = 0; i < proof.size(); ++i)
    {
        auto changed = proof;
        changed[i] ^= 1;
        BOOST_TEST(!check_session_proof("tbc-2.4.3", "PLAYER", key, changed));
    }
}

BOOST_AUTO_TEST_SUITE_END()
