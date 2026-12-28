// SPDX-License-Identifier: MIT
// The login protocol's packets: sizes, decoding of the client's packets, encoding of the server's.
//
// The protocol has no common framing: each command has its own layout, and the logon proof's length depends on the
// client family and on its security flags. The *_frame_size functions tell, from the first bytes received, how long
// the next packet is; the parse_* functions then decode exactly that many bytes, with a bounded reader that rejects
// both missing and trailing bytes.
//
// Client to server                                  Server to client
//   0x00 logon challenge   (header + body)            challenge: B, g, N, salt, version challenge, security flags
//   0x01 logon proof       A, M1, version proof...    proof: M2 and what follows it, or an error code
//   0x02 reconnect challenge (as 0x00)                16 random bytes, version challenge
//   0x03 reconnect proof   R1, R2, R3                 result
//   0x10 realm list        4 unused bytes             the realm list (see RealmList.h)
//
// What differs between the three clients (sizes in bytes, the command included):
//
//                                1.12.1 (5875)          2.4.3 (8606)            3.3.5a (12340)
//   protocol byte: logon         3                      8                       8
//                  reconnect     2                      8                       8
//   account name sent            the name               the name, or NAME#US    as 2.4.3
//   second factor asked          PIN: +20 (seed, salt)  authenticator: +1       as 2.4.3
//          in the challenge      any flag means PIN
//   second factor given          +36 (salt, hash)       +1 + code (0 to 16)     as 2.4.3
//          in the proof
//   proof accepted               26: M2, u32 survey     32: M2, u32 account     as 2.4.3
//                                                       flags, u32 survey, u16
//   proof refused, code 4        2                      4 (a u16 follows)       4
//   proof refused, other codes   2                      2                       2
//   reconnect accepted           2                      4 (a u16 follows)       4
//   reconnect refused            2                      2                       2
//   highest result code          0x0F                   0x10                    0x20
//   realm list                   u8 count, no lock,     u16 count, lock, id,    as 2.4.3, and the id comes
//                                no version             version on request      back when entering the world
//
// The same for the three: the logon challenge (34 + name) and its answer (3 when refused, 119 when accepted without
// second factor), the logon proof (75) and the reconnect proof (58) up to their second factor, the reconnect challenge's
// answer (34), the realm list request (5).
//
// A client takes what it needs and reads the rest as the next command: two bytes too many after a reconnect break the
// realm list that follows. An answer too short makes it wait for ever. Neither is reported.
#pragma once

#include "login/protocol/Builds.h"

#include <cm/bytes/Expected.h>
#include <cm/crypto/Sha1.h>
#include <cm/crypto/Srp6.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::login
{

enum class Command : std::uint8_t
{
    logon_challenge = 0x00,
    logon_proof = 0x01,
    reconnect_challenge = 0x02,
    reconnect_proof = 0x03,
    realm_list = 0x10,
};

// Result codes, with the message the client shows.
enum class AuthResult : std::uint8_t
{
    success = 0x00,
    banned = 0x03,          // "This account has been closed and is no longer available"
    unknown_account = 0x04, // "The information you have entered is not valid" (also sent for a wrong password)
    // Never sent: 0x05 (incorrect password), the same message as 0x04, and 0x0A (a patch follows), after which a client that
    // has sent its proof waits for ever. A code above the client's highest one is shown as "Disconnected".
    db_busy = 0x08,         // "Could not log in at this time. Please try again later."
    version_invalid = 0x09, // "Unable to validate game version"
    suspended = 0x0C,       // "This account has been temporarily suspended"
    no_access = 0x0D,       // "Unable to connect"
};

namespace security_flag
{
inline constexpr std::uint8_t pin = 0x01;           // 1.12: PIN typed on a grid
inline constexpr std::uint8_t matrix = 0x02;        // never used
inline constexpr std::uint8_t authenticator = 0x04; // 2.4.3 and later: code typed as text (they also know the PIN)
} // namespace security_flag

inline constexpr std::size_t max_account_name = 16;
inline constexpr std::size_t max_sent_account_name = max_account_name + 3; // with its region: "#US", "#EU", "#KR", "#CN"
inline constexpr std::size_t challenge_header_size = 4;     // command, protocol version, u16 body size
inline constexpr std::size_t challenge_fixed_body_size = 30; // body bytes before the account name
inline constexpr std::size_t logon_proof_size = 75;         // command up to the security flags
inline constexpr std::size_t pin_data_size = 36;            // client salt (16) + hash (20)
inline constexpr std::size_t max_authenticator_code = 16;
inline constexpr std::size_t reconnect_proof_size = 58;
inline constexpr std::size_t realm_list_request_size = 5;
inline constexpr std::size_t random_block_size = 16; // reconnect randoms, PIN salts

using RandomBlock = std::array<std::uint8_t, random_block_size>;

enum class ParseError : std::uint8_t
{
    malformed,          // can never become a valid packet
    unexpected_command, // a valid command, but not the one expected here
};

// --- Client packets -------------------------------------------------------------------------------------------

// Logon challenge and reconnect challenge share this layout.
struct ChallengeRequest
{
    Command command = Command::logon_challenge;
    std::uint8_t protocol_version = 0;
    std::string game; // "WoW"
    std::uint8_t major = 0;
    std::uint8_t minor = 0;
    std::uint8_t bugfix = 0;
    std::uint16_t build = 0;
    std::string platform; // "x86", "PPC"
    std::string os;       // "Win", "OSX"
    std::string locale;   // "enUS"
    std::uint32_t timezone_bias = 0;
    std::uint32_t client_ip = 0;
    // As sent (the client upper-cases it), no control character. The reconnect and the entry in the world prove this one.
    std::string account;
    // The account's name, 1 to 16 bytes, which the password proves: `account` without what follows '#'. The clients from
    // 2.4.3 on can add their region there (a setting of the client, off by default); 1.12 has no such setting, and proves
    // the whole name. So no account's name may contain '#' (nor '@': 3.3.5a would speak another protocol).
    std::string identity;
};

struct PinData
{
    RandomBlock client_salt{};
    crypto::Sha1Digest hash{};
};

struct LogonProof
{
    crypto::srp6::PublicKey client_public_key{}; // A
    crypto::Sha1Digest client_proof{};           // M1
    crypto::Sha1Digest version_proof{};          // SHA1(A | client fingerprint)
    std::uint8_t key_count = 0;
    std::uint8_t security_flags = 0;
    std::optional<PinData> pin;                    // classic, with security_flag::pin
    std::optional<std::string> authenticator_code; // modern, with security_flag::authenticator
};

struct ReconnectProof
{
    RandomBlock client_random{};       // R1
    crypto::Sha1Digest proof{};         // R2 = SHA1(account | R1 | server random | K)
    crypto::Sha1Digest version_proof{}; // R3
    std::uint8_t key_count = 0;
};

// The size of the packet at the start of `data`, or 0 while more bytes are needed.
[[nodiscard]] cm::expected<std::size_t, ParseError> challenge_frame_size(std::span<const std::uint8_t> data) noexcept;
[[nodiscard]] cm::expected<std::size_t, ParseError> logon_proof_frame_size(
    std::span<const std::uint8_t> data, ClientFamily family) noexcept;

[[nodiscard]] cm::expected<ChallengeRequest, ParseError> parse_challenge(std::span<const std::uint8_t> frame);
[[nodiscard]] cm::expected<LogonProof, ParseError> parse_logon_proof(
    std::span<const std::uint8_t> frame, ClientFamily family);
[[nodiscard]] cm::expected<ReconnectProof, ParseError> parse_reconnect_proof(std::span<const std::uint8_t> frame);
[[nodiscard]] cm::expected<void, ParseError> parse_realm_list_request(std::span<const std::uint8_t> frame);

// --- Server packets -------------------------------------------------------------------------------------------

struct ChallengeReply
{
    crypto::srp6::PublicKey server_public_key{}; // B
    crypto::srp6::Salt salt{};
    std::uint8_t security_flags = 0;
    std::uint32_t pin_grid_seed = 0; // with security_flag::pin; 0 keeps the digits in order on the grid
    RandomBlock pin_salt{};          // with security_flag::pin
};

[[nodiscard]] std::vector<std::uint8_t> encode_challenge_reply(ChallengeReply const& reply);
[[nodiscard]] std::vector<std::uint8_t> encode_challenge_failure(AuthResult result);

[[nodiscard]] std::vector<std::uint8_t> encode_proof_success(ClientFamily family, crypto::Sha1Digest const& server_proof);
// A failed proof (wrong password, wrong second factor, server error). The clients after 1.12.2 read two more bytes, after
// the code unknown_account only.
[[nodiscard]] std::vector<std::uint8_t> encode_proof_failure(std::uint16_t build, AuthResult result);
// The strict version check failed.
[[nodiscard]] std::vector<std::uint8_t> encode_proof_version_invalid();
// The build is not accepted: answered to the proof with the challenge's command, which every client also takes there.
[[nodiscard]] std::vector<std::uint8_t> encode_build_rejected();

// To be written at once: the clients begin to read it when half of it is there, and disconnect if the rest is not. There
// is no failure to encode: they drop the connection on any result but success, without a message.
[[nodiscard]] std::vector<std::uint8_t> encode_reconnect_challenge(RandomBlock const& server_random);
[[nodiscard]] std::vector<std::uint8_t> encode_reconnect_success(ClientFamily family);
[[nodiscard]] std::vector<std::uint8_t> encode_reconnect_version_invalid();

// --- Hashes of the protocol, besides SRP6 ---------------------------------------------------------------------

// R2 = SHA1(account | R1 | server random | K), every part at its fixed width.
[[nodiscard]] cm::expected<crypto::Sha1Digest, crypto::CryptoError> reconnect_proof_hash(std::string_view account,
    RandomBlock const& client_random, RandomBlock const& server_random, crypto::srp6::SessionKey const& session_key);

// The version proof: SHA1(public value | fingerprint). The public value is A for a logon, R1 for a reconnect.
[[nodiscard]] cm::expected<crypto::Sha1Digest, crypto::CryptoError> version_proof_hash(
    std::span<const std::uint8_t> public_value, crypto::Sha1Digest const& fingerprint) noexcept;

// The PIN proof of 1.12: SHA1(client salt | SHA1(server salt | positions)), where `positions` are the ASCII digits
// of the grid buttons pressed. With grid seed 0 the buttons are in order, so the positions are the PIN's digits.
[[nodiscard]] cm::expected<crypto::Sha1Digest, crypto::CryptoError> pin_proof_hash(
    RandomBlock const& server_salt, RandomBlock const& client_salt, std::string_view positions) noexcept;

} // namespace cm::login
