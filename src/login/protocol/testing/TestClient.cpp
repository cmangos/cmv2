// SPDX-License-Identifier: MIT
#include "login/protocol/testing/TestClient.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::login::test
{

namespace
{

// Platform, OS and locale travel reversed and NUL-padded: "x86" is sent as "68x\0".
void write_tag(bytes::Writer& w, std::string_view tag)
{
    std::array<std::uint8_t, 4> bytes{};
    for (std::size_t i = 0; i < tag.size() && i < bytes.size(); ++i)
        bytes[i] = static_cast<std::uint8_t>(tag[tag.size() - 1 - i]);
    w.bytes(bytes);
}

std::string read_error(std::string_view what)
{
    return "malformed " + std::string{what};
}

} // namespace

cm::expected<std::size_t, std::string> answer_size(std::span<const std::uint8_t> data, std::uint16_t build)
{
    bool const classic = family_of(build) == ClientFamily::classic;
    // `size` once all of it is there.
    auto const complete = [&](std::size_t size) { return data.size() < size ? std::size_t{0} : size; };
    if (data.size() < 2)
        return 0;
    switch (data[0])
    {
    case 0x00: // challenge
    {
        if (data[1] != 0)
            return cm::unexpected(read_error("challenge answer"));
        if (data.size() < 3)
            return 0;
        if (data[2] != 0)
            return 3;
        std::size_t size = 3 + 32; // B
        for (int field = 0; field < 2; ++field) // g, then N: a length, then its bytes
        {
            if (data.size() <= size)
                return 0;
            size += 1 + std::size_t{data[size]};
        }
        size += 32 + 16; // salt, version challenge
        if (data.size() <= size)
            return 0;
        auto const flags = data[size++];
        if (classic)
            return complete(size + (flags != 0 ? 20u : 0u));
        return complete(size + ((flags & 1) != 0 ? 20u : 0u) + ((flags & 2) != 0 ? 12u : 0u) + ((flags & 4) != 0 ? 1u : 0u));
    }
    case 0x01: // proof
        if (data[1] == 0)
            return complete(classic ? 26 : 32);
        return complete(data[1] == 4 && build > last_short_failure_build ? 4 : 2);
    case 0x02: // reconnect challenge: nothing is read before the 18th byte, not even the result
        if (data.size() < 18)
            return 0;
        if (data[1] != 0)
            return cm::unexpected(read_error("reconnect challenge"));
        return complete(34);
    case 0x03: // reconnect proof
        return complete(classic || data[1] != 0 ? 2 : 4);
    case 0x10: // realm list
        if (data.size() < 3)
            return 0;
        return complete(3 + (std::size_t{data[1]} | std::size_t{data[2]} << 8));
    default:
        return cm::unexpected(read_error("command"));
    }
}

cm::expected<ChallengeAnswer, std::string> decode_challenge_answer(std::span<const std::uint8_t> data)
{
    bytes::Reader r{data};
    auto const command = r.u8();
    r.u8();
    ChallengeAnswer answer;
    answer.result = static_cast<AuthResult>(r.u8());
    if (!r.ok() || command != static_cast<std::uint8_t>(Command::logon_challenge))
        return cm::unexpected(read_error("challenge answer header"));
    if (answer.result != AuthResult::success)
    {
        if (!r.at_end())
            return cm::unexpected(read_error("challenge failure"));
        return answer;
    }

    ServerChallenge challenge;
    challenge.server_public_key = r.array<crypto::srp6::key_size>();
    auto const generator_size = r.u8();
    challenge.generator = r.u8();
    auto const prime_size = r.u8();
    challenge.prime = r.array<crypto::srp6::key_size>();
    challenge.salt = r.array<crypto::srp6::salt_size>();
    challenge.version_challenge = r.array<16>();
    challenge.security_flags = r.u8();
    if ((challenge.security_flags & security_flag::pin) != 0)
    {
        challenge.pin_grid_seed = r.u32();
        challenge.pin_salt = r.array<random_block_size>();
    }
    if ((challenge.security_flags & security_flag::authenticator) != 0 && r.u8() != 1)
        return cm::unexpected(read_error("authenticator request"));
    if (!r.at_end() || generator_size != 1 || prime_size != crypto::srp6::key_size)
        return cm::unexpected(read_error("challenge"));
    answer.challenge = challenge;
    return answer;
}

cm::expected<ProofAnswer, std::string> decode_proof_answer(std::span<const std::uint8_t> data, std::uint16_t build)
{
    auto const size = answer_size(data, build);
    if (!size)
        return cm::unexpected(size.error());
    if (*size != data.size()) // 0: too short
        return cm::unexpected(read_error("proof answer size"));
    auto const family = family_of(build);
    bytes::Reader r{data};
    ProofAnswer answer;
    answer.command = r.u8();
    if (answer.command == static_cast<std::uint8_t>(Command::logon_challenge))
    {
        // Build rejected: the challenge's command, a zero, the code.
        r.u8();
        answer.result = static_cast<AuthResult>(r.u8());
        if (!r.at_end())
            return cm::unexpected(read_error("build rejection"));
        return answer;
    }
    answer.result = static_cast<AuthResult>(r.u8());
    if (!r.ok() || answer.command != static_cast<std::uint8_t>(Command::logon_proof))
        return cm::unexpected(read_error("proof answer header"));
    if (answer.result != AuthResult::success)
        return answer;
    answer.server_proof = r.array<crypto::sha1_size>();
    if (family == ClientFamily::modern)
        r.u32(); // account flags
    if (r.u32() != 0) // with a survey, the client does not go further than its login dialog
        return cm::unexpected(read_error("survey id"));
    if (family == ClientFamily::modern)
        r.u16(); // login flags
    if (!r.at_end())
        return cm::unexpected(read_error("proof success"));
    return answer;
}

cm::expected<AuthResult, std::string> decode_reconnect_answer(std::span<const std::uint8_t> data, std::uint16_t build)
{
    auto const size = answer_size(data, build);
    if (!size)
        return cm::unexpected(size.error());
    if (*size != data.size() || data[0] != static_cast<std::uint8_t>(Command::reconnect_proof))
        return cm::unexpected(read_error("reconnect answer"));
    return static_cast<AuthResult>(data[1]);
}

cm::expected<ParsedRealmList, std::string> decode_realm_list(std::span<const std::uint8_t> data, ClientFamily family)
{
    bytes::Reader r{data};
    auto const command = r.u8();
    auto const size = r.u16();
    if (!r.ok() || command != static_cast<std::uint8_t>(Command::realm_list) || size != r.remaining())
        return cm::unexpected(read_error("realm list header"));
    r.u32();
    ParsedRealmList list;
    list.count = family == ClientFamily::classic ? r.u8() : r.u16();
    for (std::size_t i = 0; i < list.count && r.ok(); ++i)
    {
        ParsedRealm realm;
        if (family == ClientFamily::classic)
        {
            realm.icon = r.u32();
            realm.flags = r.u8();
        }
        else
        {
            realm.icon = r.u8();
            realm.locked = r.u8() != 0;
            realm.flags = r.u8();
        }
        realm.name = std::string{r.cstring(255)};
        realm.address = std::string{r.cstring(31)}; // one byte more and the client drops the whole list
        realm.population = r.f32();
        realm.characters = r.u8();
        realm.category = r.u8();
        realm.id = r.u8();
        if (family == ClientFamily::modern && (realm.flags & 0x04) != 0)
        {
            BuildInfo version;
            version.major = r.u8();
            version.minor = r.u8();
            version.bugfix = r.u8();
            version.build = r.u16();
            realm.version = version;
        }
        list.realms.push_back(std::move(realm));
    }
    list.footer = r.u16();
    if (!r.at_end())
        return cm::unexpected(read_error("realm list"));
    return list;
}

TestClient::TestClient(std::uint16_t build, std::string_view account, std::string password, std::uint64_t seed)
    : m_build(build), m_account(crypto::srp6::upper_latin(account)), m_password(std::move(password)), m_random(seed)
{
}

std::vector<std::uint8_t> TestClient::challenge(Command command) const
{
    auto const info = find_accepted_build(m_build).value_or(BuildInfo{m_build, 0, 0, 0, ' '});
    bytes::Writer body;
    body.bytes(std::array<std::uint8_t, 4>{'W', 'o', 'W', 0});
    body.u8(info.major);
    body.u8(info.minor);
    body.u8(info.bugfix);
    body.u16(m_build);
    write_tag(body, "x86");
    write_tag(body, "Win");
    write_tag(body, "enUS");
    body.u32(60);         // time zone bias
    body.u32(0x0100007F); // 127.0.0.1
    body.string_u8(m_account);

    bytes::Writer w;
    w.u8(static_cast<std::uint8_t>(command));
    // The protocol version, unused by the server.
    auto const classic_version = command == Command::logon_challenge ? 3 : 2;
    w.u8(static_cast<std::uint8_t>(family() == ClientFamily::classic ? classic_version : 8));
    w.u16(static_cast<std::uint16_t>(body.size()));
    w.bytes(body.view());
    return std::move(w).take();
}

std::vector<std::uint8_t> TestClient::logon_challenge() const
{
    return challenge(Command::logon_challenge);
}

std::vector<std::uint8_t> TestClient::reconnect_challenge() const
{
    return challenge(Command::reconnect_challenge);
}

cm::expected<std::vector<std::uint8_t>, std::string> TestClient::logon_proof(
    ServerChallenge const& challenge, ProofOptions const& options)
{
    auto const private_key = crypto::random_array<crypto::srp6::private_key_size>(m_random);
    if (!private_key)
        return cm::unexpected(std::string{"random"});
    auto const identity = family() == ClientFamily::classic ? m_account : m_account.substr(0, m_account.find('#'));
    auto const result = crypto::srp6::client_compute(
        identity, m_password, challenge.salt, challenge.server_public_key, *private_key);
    if (!result)
        return cm::unexpected(std::string{"srp6 client"});
    m_client_public_key = result->public_key;
    m_client_proof = result->proof;
    m_session_key = result->session_key;

    auto proof = m_client_proof;
    if (options.corrupt_proof)
        proof[0] ^= 0x01;
    auto const version_proof = version_proof_hash(m_client_public_key, crypto::Sha1Digest{});
    if (!version_proof)
        return cm::unexpected(std::string{"version proof"});

    bytes::Writer w;
    w.u8(static_cast<std::uint8_t>(Command::logon_proof));
    w.bytes(m_client_public_key);
    w.bytes(proof);
    w.bytes(*version_proof);
    w.u8(0); // key count

    auto const asked = challenge.security_flags & (security_flag::pin | security_flag::authenticator);
    if (asked == 0 || options.omit_second_factor)
    {
        w.u8(0);
        return std::move(w).take();
    }
    if (!options.second_factor)
        return cm::unexpected(std::string{"second factor asked but not given"});
    if (asked == security_flag::pin)
    {
        if (challenge.pin_grid_seed != 0)
            return cm::unexpected(std::string{"grid seed not supported"});
        auto const client_salt = crypto::random_array<random_block_size>(m_random);
        if (!client_salt)
            return cm::unexpected(std::string{"random"});
        auto const hash = pin_proof_hash(challenge.pin_salt, *client_salt, *options.second_factor);
        if (!hash)
            return cm::unexpected(std::string{"pin proof"});
        w.u8(security_flag::pin);
        w.bytes(*client_salt);
        w.bytes(*hash);
    }
    else
    {
        w.u8(security_flag::authenticator);
        w.string_u8(*options.second_factor);
    }
    return std::move(w).take();
}

bool TestClient::check_server_proof(crypto::Sha1Digest const& server_proof) const
{
    auto const expected = crypto::srp6::server_proof(m_client_public_key, m_client_proof, m_session_key);
    return expected && *expected == server_proof;
}

cm::expected<std::vector<std::uint8_t>, std::string> TestClient::reconnect_proof(
    std::span<const std::uint8_t> server_answer)
{
    bytes::Reader r{server_answer};
    auto const command = r.u8();
    auto const result = r.u8();
    auto const server_random = r.array<random_block_size>();
    r.skip(16); // version challenge
    if (!r.at_end() || command != static_cast<std::uint8_t>(Command::reconnect_challenge) || result != 0)
        return cm::unexpected(read_error("reconnect challenge"));

    auto const client_random = crypto::random_array<random_block_size>(m_random);
    if (!client_random)
        return cm::unexpected(std::string{"random"});
    auto const proof = reconnect_proof_hash(m_account, *client_random, server_random, m_session_key);
    auto const version_proof = version_proof_hash(*client_random, crypto::Sha1Digest{});
    if (!proof || !version_proof)
        return cm::unexpected(std::string{"reconnect hashes"});

    bytes::Writer w;
    w.u8(static_cast<std::uint8_t>(Command::reconnect_proof));
    w.bytes(*client_random);
    w.bytes(*proof);
    w.bytes(*version_proof);
    w.u8(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> TestClient::realm_list_request()
{
    return {static_cast<std::uint8_t>(Command::realm_list), 0, 0, 0, 0};
}

} // namespace cm::login::test
