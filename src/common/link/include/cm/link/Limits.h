// SPDX-License-Identifier: MIT
// Field limits of the link's messages: a decoder rejects anything longer (or out of range), an encoder refuses to
// write it. Shared by every family of messages, and by the programs that check values before sending them.
#pragma once

#include <cstddef>
#include <cstdint>

namespace cm::link::limits
{

inline constexpr std::size_t name = 64;   // peer, profile, software, realm names; ban and unban authors
inline constexpr std::size_t host = 255;  // host names
inline constexpr std::size_t token = 128; // enrolment token, as text
inline constexpr std::size_t text = 1024; // free text: error and status messages
inline constexpr std::size_t profiles = 64;
inline constexpr std::size_t data = 16;
inline constexpr std::size_t maps = 1024;
inline constexpr std::size_t modules = 256;

// Acknowledgements (msg/Control.h).
inline constexpr std::size_t durable_acks = 4096; // entries of one DurableAck (one commit, one sender)

// Accounts and realms: the one definition, shared by the link and the login service (its local API, its database, the import).
// Account names and passwords: 16 bytes, what the login challenge carries and what the game clients let a player type.
inline constexpr std::size_t account_name = 16; // account names, and the patterns that search them
inline constexpr std::size_t password = 16;     // a password in clear (the link is TLS), never stored as such
inline constexpr std::size_t address = 64;         // an IP address as text (IPv6: 45), or a pattern of one
inline constexpr std::size_t email = 255;          // an email address, or a pattern of one
inline constexpr std::size_t reason = 255;         // the reason of a ban, a note or a kick
inline constexpr std::size_t setting_key = 128;    // a game setting's key (the keys of mangosd.conf)
inline constexpr std::size_t setting_value = 4096; // a game setting's value, as text
inline constexpr std::size_t settings = 4096;      // game settings of a realm
// The encoded size of a realm's game settings, all together (RealmSettings.game): the login service refuses to store more, so
// the realm's settings stay a reasonable message.
inline constexpr std::size_t settings_bytes = std::size_t{512} * 1024;

// Values with a range, the same everywhere (the login service's database and API, the link, the game side).
inline constexpr std::uint8_t max_security = 3; // account security: 0 player, 1 moderator, 2 game master, 3 admin
inline constexpr std::uint32_t min_realm_id = 1;
inline constexpr std::uint32_t max_realm_id = 255;
// Idempotency keys of keyed writes: a non-zero u64, unique per sender (IdempotencyKeys never gives 0).
inline constexpr std::uint64_t min_key = 1;
inline constexpr std::uint64_t max_key = 0xFFFFFFFFFFFFFFFFull;
// Character GUIDs: 32 bits, below 0x80000000, never 0.
inline constexpr std::uint32_t min_character = 1;
inline constexpr std::uint32_t max_character = 0x7FFFFFFF;

} // namespace cm::link::limits
