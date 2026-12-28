// SPDX-License-Identifier: MIT
#include "login/protocol/Protocol.h"
#include "login/protocol/ClientData.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>

namespace cm::login
{

namespace
{

// Account flags sent with a successful proof to modern clients: no trial restrictions.
constexpr std::uint32_t account_flag_propass = 0x00800000;

constexpr std::uint8_t byte_of(Command command) noexcept
{
    return static_cast<std::uint8_t>(command);
}

constexpr std::uint8_t byte_of(AuthResult result) noexcept
{
    return static_cast<std::uint8_t>(result);
}

// Platform, OS and locale travel as four bytes in reverse order ("68x\0" for "x86"). Keeps printable characters.
std::string reversed_tag(std::array<std::uint8_t, 4> const& bytes)
{
    std::string out;
    for (auto it = bytes.rbegin(); it != bytes.rend(); ++it)
    {
        if (*it > 0x20 && *it < 0x7F)
            out.push_back(static_cast<char>(*it));
    }
    return out;
}

// The game name travels in order ("WoW\0").
std::string forward_tag(std::array<std::uint8_t, 4> const& bytes)
{
    std::string out;
    for (auto const b : bytes)
    {
        if (b > 0x20 && b < 0x7F)
            out.push_back(static_cast<char>(b));
    }
    return out;
}

bool valid_account_name(std::string_view name) noexcept
{
    if (name.empty())
        return false;
    return std::none_of(name.begin(), name.end(),
        [](char c) { return static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) == 0x7F; });
}

bool valid_proof_flags(std::uint8_t flags, ClientFamily family) noexcept
{
    auto const allowed = family == ClientFamily::classic ? security_flag::pin : security_flag::authenticator;
    return flags == 0 || flags == allowed;
}

std::vector<std::uint8_t> bytes_of(std::initializer_list<std::uint8_t> values)
{
    return {values};
}

} // namespace

cm::expected<std::size_t, ParseError> challenge_frame_size(std::span<const std::uint8_t> data) noexcept
{
    if (data.empty())
        return 0;
    if (data[0] != byte_of(Command::logon_challenge) && data[0] != byte_of(Command::reconnect_challenge))
        return cm::unexpected(ParseError::unexpected_command);
    if (data.size() < challenge_header_size)
        return 0;
    auto const body_size = static_cast<std::size_t>(data[2] | (data[3] << 8));
    if (body_size < challenge_fixed_body_size + 1 || body_size > challenge_fixed_body_size + max_sent_account_name)
        return cm::unexpected(ParseError::malformed);
    auto const total = challenge_header_size + body_size;
    return data.size() < total ? 0 : total;
}

cm::expected<std::size_t, ParseError> logon_proof_frame_size(
    std::span<const std::uint8_t> data, ClientFamily family) noexcept
{
    if (data.empty())
        return 0;
    if (data[0] != byte_of(Command::logon_proof))
        return cm::unexpected(ParseError::unexpected_command);
    if (data.size() < logon_proof_size)
        return 0;
    auto const flags = data[logon_proof_size - 1];
    if (!valid_proof_flags(flags, family))
        return cm::unexpected(ParseError::malformed);
    if (flags == 0)
        return logon_proof_size;
    if (family == ClientFamily::classic)
    {
        auto const with_pin = logon_proof_size + pin_data_size;
        return data.size() < with_pin ? 0 : with_pin;
    }
    if (data.size() < logon_proof_size + 1)
        return 0;
    auto const code_length = static_cast<std::size_t>(data[logon_proof_size]);
    if (code_length > max_authenticator_code) // 0: the player typed nothing, a wrong code like any other
        return cm::unexpected(ParseError::malformed);
    auto const total = logon_proof_size + 1 + code_length;
    return data.size() < total ? 0 : total;
}

cm::expected<ChallengeRequest, ParseError> parse_challenge(std::span<const std::uint8_t> frame)
{
    bytes::Reader r{frame};
    ChallengeRequest request;
    auto const command = r.u8();
    request.protocol_version = r.u8();
    auto const body_size = r.u16();
    request.game = forward_tag(r.array<4>());
    request.major = r.u8();
    request.minor = r.u8();
    request.bugfix = r.u8();
    request.build = r.u16();
    request.platform = reversed_tag(r.array<4>());
    request.os = reversed_tag(r.array<4>());
    request.locale = reversed_tag(r.array<4>());
    request.timezone_bias = r.u32();
    request.client_ip = r.u32();
    request.account = std::string{r.string_u8(max_sent_account_name)};
    request.identity = request.account;
    if (family_of(request.build) == ClientFamily::modern)
        request.identity.resize(std::min(request.identity.find('#'), request.identity.size()));
    if (!r.at_end() || body_size != frame.size() - challenge_header_size || !valid_account_name(request.account) ||
        request.identity.empty() || request.identity.size() > max_account_name)
        return cm::unexpected(ParseError::malformed);

    if (command == byte_of(Command::logon_challenge))
        request.command = Command::logon_challenge;
    else if (command == byte_of(Command::reconnect_challenge))
        request.command = Command::reconnect_challenge;
    else
        return cm::unexpected(ParseError::unexpected_command);
    return request;
}

cm::expected<LogonProof, ParseError> parse_logon_proof(std::span<const std::uint8_t> frame, ClientFamily family)
{
    bytes::Reader r{frame};
    LogonProof proof;
    auto const command = r.u8();
    proof.client_public_key = r.array<crypto::srp6::key_size>();
    proof.client_proof = r.array<crypto::sha1_size>();
    proof.version_proof = r.array<crypto::sha1_size>();
    proof.key_count = r.u8();
    proof.security_flags = r.u8();
    if (!r.ok() || !valid_proof_flags(proof.security_flags, family))
        return cm::unexpected(ParseError::malformed);

    if (proof.security_flags == security_flag::pin)
    {
        PinData pin;
        pin.client_salt = r.array<random_block_size>();
        pin.hash = r.array<crypto::sha1_size>();
        proof.pin = pin;
    }
    else if (proof.security_flags == security_flag::authenticator)
    {
        proof.authenticator_code = std::string{r.string_u8(max_authenticator_code)};
    }
    if (!r.at_end())
        return cm::unexpected(ParseError::malformed);
    if (command != byte_of(Command::logon_proof))
        return cm::unexpected(ParseError::unexpected_command);
    return proof;
}

cm::expected<ReconnectProof, ParseError> parse_reconnect_proof(std::span<const std::uint8_t> frame)
{
    bytes::Reader r{frame};
    ReconnectProof proof;
    auto const command = r.u8();
    proof.client_random = r.array<random_block_size>();
    proof.proof = r.array<crypto::sha1_size>();
    proof.version_proof = r.array<crypto::sha1_size>();
    proof.key_count = r.u8();
    if (!r.at_end())
        return cm::unexpected(ParseError::malformed);
    if (command != byte_of(Command::reconnect_proof))
        return cm::unexpected(ParseError::unexpected_command);
    return proof;
}

cm::expected<void, ParseError> parse_realm_list_request(std::span<const std::uint8_t> frame)
{
    bytes::Reader r{frame};
    auto const command = r.u8();
    r.skip(4); // unused by every client
    if (!r.at_end())
        return cm::unexpected(ParseError::malformed);
    if (command != byte_of(Command::realm_list))
        return cm::unexpected(ParseError::unexpected_command);
    return {};
}

std::vector<std::uint8_t> encode_challenge_reply(ChallengeReply const& reply)
{
    bytes::Writer w{160};
    w.u8(byte_of(Command::logon_challenge));
    w.u8(0);
    w.u8(byte_of(AuthResult::success));
    w.bytes(reply.server_public_key);
    w.u8(1); // size of g
    w.u8(crypto::srp6::generator);
    w.u8(static_cast<std::uint8_t>(crypto::srp6::key_size)); // size of N
    w.bytes(crypto::srp6::prime());
    w.bytes(reply.salt);
    w.bytes(version_challenge);
    w.u8(reply.security_flags);
    if ((reply.security_flags & security_flag::pin) != 0)
    {
        w.u32(reply.pin_grid_seed);
        w.bytes(reply.pin_salt);
    }
    if ((reply.security_flags & security_flag::authenticator) != 0)
        w.u8(1); // the code is required
    return std::move(w).take();
}

std::vector<std::uint8_t> encode_challenge_failure(AuthResult result)
{
    return bytes_of({byte_of(Command::logon_challenge), 0, byte_of(result)});
}

std::vector<std::uint8_t> encode_proof_success(ClientFamily family, crypto::Sha1Digest const& server_proof)
{
    bytes::Writer w{32};
    w.u8(byte_of(Command::logon_proof));
    w.u8(byte_of(AuthResult::success));
    w.bytes(server_proof);
    if (family == ClientFamily::classic)
    {
        w.u32(0); // survey id: with any other value the client never leaves its login dialog
    }
    else
    {
        w.u32(account_flag_propass);
        w.u32(0); // survey id
        w.u16(0); // login flags
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> encode_proof_failure(std::uint16_t build, AuthResult result)
{
    if (result == AuthResult::unknown_account && build > last_short_failure_build)
        return bytes_of({byte_of(Command::logon_proof), byte_of(result), 0, 0});
    return bytes_of({byte_of(Command::logon_proof), byte_of(result)});
}

std::vector<std::uint8_t> encode_proof_version_invalid()
{
    return bytes_of({byte_of(Command::logon_proof), byte_of(AuthResult::version_invalid)});
}

std::vector<std::uint8_t> encode_build_rejected()
{
    return encode_challenge_failure(AuthResult::version_invalid);
}

std::vector<std::uint8_t> encode_reconnect_challenge(RandomBlock const& server_random)
{
    bytes::Writer w{34};
    w.u8(byte_of(Command::reconnect_challenge));
    w.u8(byte_of(AuthResult::success));
    w.bytes(server_random);
    w.bytes(version_challenge);
    return std::move(w).take();
}

std::vector<std::uint8_t> encode_reconnect_success(ClientFamily family)
{
    if (family == ClientFamily::classic)
        return bytes_of({byte_of(Command::reconnect_proof), byte_of(AuthResult::success)});
    return bytes_of({byte_of(Command::reconnect_proof), byte_of(AuthResult::success), 0, 0}); // login flags
}

std::vector<std::uint8_t> encode_reconnect_version_invalid()
{
    return bytes_of({byte_of(Command::reconnect_proof), byte_of(AuthResult::version_invalid)});
}

cm::expected<crypto::Sha1Digest, crypto::CryptoError> reconnect_proof_hash(std::string_view account,
    RandomBlock const& client_random, RandomBlock const& server_random, crypto::srp6::SessionKey const& session_key)
{
    return crypto::sha1({crypto::text_bytes(account), client_random, server_random, session_key});
}

cm::expected<crypto::Sha1Digest, crypto::CryptoError> version_proof_hash(
    std::span<const std::uint8_t> public_value, crypto::Sha1Digest const& fingerprint) noexcept
{
    return crypto::sha1({public_value, fingerprint});
}

cm::expected<crypto::Sha1Digest, crypto::CryptoError> pin_proof_hash(
    RandomBlock const& server_salt, RandomBlock const& client_salt, std::string_view positions) noexcept
{
    auto const inner = crypto::sha1({server_salt, crypto::text_bytes(positions)});
    if (!inner)
        return cm::unexpected(inner.error());
    return crypto::sha1({client_salt, *inner});
}

} // namespace cm::login
