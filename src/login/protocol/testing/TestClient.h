// SPDX-License-Identifier: MIT
// The client side of the login protocol, for the tests and the fuzzers: builds the packets a real client sends and
// decodes the server's answers, as strictly as the real clients (their sizes: the table of Protocol.h). Bytes only: over a
// network, append what arrives and ask answer_size() when an answer is complete.
#pragma once

#include "login/protocol/Builds.h"
#include "login/protocol/Protocol.h"

#include <cm/bytes/Expected.h>
#include <cm/crypto/Random.h>
#include <cm/crypto/Srp6.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::login::test
{

// The size of the server's answer at the start of `data`, as the client of this build reads it; 0 while more bytes are
// needed. An error where the real client would drop the connection. What follows is the next answer.
[[nodiscard]] cm::expected<std::size_t, std::string> answer_size(std::span<const std::uint8_t> data, std::uint16_t build);

struct ServerChallenge
{
    crypto::srp6::PublicKey server_public_key{};
    std::uint8_t generator = 0;
    crypto::srp6::PublicKey prime{};
    crypto::srp6::Salt salt{};
    std::array<std::uint8_t, 16> version_challenge{};
    std::uint8_t security_flags = 0;
    std::uint32_t pin_grid_seed = 0;
    RandomBlock pin_salt{};
};

// The answer to a logon challenge: the challenge, or the error code. Malformed answers are errors (strings).
struct ChallengeAnswer
{
    AuthResult result = AuthResult::success;
    std::optional<ServerChallenge> challenge;
};
[[nodiscard]] cm::expected<ChallengeAnswer, std::string> decode_challenge_answer(std::span<const std::uint8_t> data);

struct ProofAnswer
{
    std::uint8_t command = 0;
    AuthResult result = AuthResult::success;
    std::optional<crypto::Sha1Digest> server_proof;
};
[[nodiscard]] cm::expected<ProofAnswer, std::string> decode_proof_answer(
    std::span<const std::uint8_t> data, std::uint16_t build);

// The answer to a reconnect proof: its result.
[[nodiscard]] cm::expected<AuthResult, std::string> decode_reconnect_answer(
    std::span<const std::uint8_t> data, std::uint16_t build);

struct ParsedRealm
{
    std::uint32_t icon = 0;
    bool locked = false;
    std::uint8_t flags = 0;
    std::string name;
    std::string address;
    float population = 0.0f;
    std::uint8_t characters = 0;
    std::uint8_t category = 0;
    std::uint8_t id = 0;
    std::optional<BuildInfo> version;
};

struct ParsedRealmList
{
    std::size_t count = 0;
    std::vector<ParsedRealm> realms;
    std::uint16_t footer = 0;
};
[[nodiscard]] cm::expected<ParsedRealmList, std::string> decode_realm_list(
    std::span<const std::uint8_t> data, ClientFamily family);

struct ProofOptions
{
    std::optional<std::string> second_factor; // the TOTP code, used when the challenge asks for one
    bool omit_second_factor = false;           // answer without it even when asked
    bool corrupt_proof = false;                // flip a bit of M1
};

class TestClient
{
public:
    TestClient(std::uint16_t build, std::string_view account, std::string password, std::uint64_t seed = 1);

    [[nodiscard]] std::uint16_t build() const noexcept { return m_build; }
    [[nodiscard]] ClientFamily family() const noexcept { return family_of(m_build); }
    [[nodiscard]] std::string const& account() const noexcept { return m_account; }

    [[nodiscard]] std::vector<std::uint8_t> logon_challenge() const;
    [[nodiscard]] std::vector<std::uint8_t> reconnect_challenge() const;

    // The proof for this challenge; computes A, M1 and K.
    [[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> logon_proof(
        ServerChallenge const& challenge, ProofOptions const& options = {});
    // True when the server's M2 matches.
    [[nodiscard]] bool check_server_proof(crypto::Sha1Digest const& server_proof) const;
    [[nodiscard]] crypto::srp6::SessionKey const& session_key() const noexcept { return m_session_key; }
    void set_session_key(crypto::srp6::SessionKey const& key) noexcept { m_session_key = key; }

    // The reconnect proof for the server's reconnect challenge (34 bytes), with the current session key.
    [[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> reconnect_proof(
        std::span<const std::uint8_t> server_answer);

    [[nodiscard]] static std::vector<std::uint8_t> realm_list_request();

private:
    [[nodiscard]] std::vector<std::uint8_t> challenge(Command command) const;

    std::uint16_t m_build;
    std::string m_account; // upper case, as the real client sends it
    std::string m_password;
    crypto::SeededRandom m_random;
    crypto::srp6::PublicKey m_client_public_key{};
    crypto::Sha1Digest m_client_proof{};
    crypto::srp6::SessionKey m_session_key{};
};

} // namespace cm::login::test
