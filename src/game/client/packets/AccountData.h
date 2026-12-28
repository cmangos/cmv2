// SPDX-License-Identifier: MIT
// The client's own data kept by the server:
//
//   the account data       8 slots, each a file of the client (its text): 0 the settings, 2 the key bindings, 4 the
//                          macros of the account; 1, 3, 5 the same of the character, 6 its windows' places, 7 its chat
//   SMSG_ACCOUNT_DATA_TIMES     16 bytes a slot: the MD5 of the text kept, zeros when none is. For each slot the client
//                               keeps its file, sends it (it changed here, or nothing is kept) or asks for the one kept
//   CMSG_REQUEST_ACCOUNT_DATA   u32 slot: the slot waits (never read nor saved) until its SMSG_UPDATE_ACCOUNT_DATA
//   CMSG_UPDATE_ACCOUNT_DATA    u32 slot, u32 size of the text, its zlib stream; a size of 0: an empty file
//   SMSG_UPDATE_ACCOUNT_DATA    the same; a size of 0: the client keeps its file, and its slot waits no more
//   CMSG_TUTORIAL_FLAG          u32 tutorial seen; CMSG_TUTORIAL_CLEAR (every one seen), CMSG_TUTORIAL_RESET (none):
//                               empty; SMSG_TUTORIAL_FLAGS: World.h
//
// Those of 1.12.1 and 2.4.3 are the same; 3.3.5a's have times instead of digests:
//
//   CMSG_READY_FOR_ACCOUNT_DATA_TIMES   empty, at the character screen: asks for the account's times
//   SMSG_ACCOUNT_DATA_TIMES     u32 now, u8 1, u32 slots (a bit each), for each in order u32 its time (0: none kept).
//                               The account's (0x15) at the character screen and again before the entry, then the
//                               character's (0xAA: the slot 6 is never told, its client keeps it to itself)
//   CMSG_UPDATE_ACCOUNT_DATA    u32 slot, u32 time, u32 size, its zlib stream; answered by
//   SMSG_UPDATE_ACCOUNT_DATA_COMPLETE   u32 slot, u32 0
//   SMSG_UPDATE_ACCOUNT_DATA    u64 GUID (the character's in the world, else 0), then as the client's
//
// The tutorials are the same in the three versions.
//
// For who sends them:
//   - SMSG_ACCOUNT_DATA_TIMES is owed to 1.12.1 and 2.4.3 at each entry: without it, neither settings nor channels.
//   - What is kept but cannot be read now (the storage is down) is never answered as empty: 3.3.5a's client drops an answer
//     whose time is not newer than its own, and its slot waits for the whole session. Try again, and answer late.
//   - The size told is the text's true size: 1.12.1 and 2.4.3 unpack it on their stack, by that size.
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t account_data_slots = 8;
inline constexpr std::uint32_t account_slots_mask = 0x15;   // bit n: slot n, kept per account
inline constexpr std::uint32_t character_slots_mask = 0xEA; // bit n: slot n, kept per character
inline constexpr std::uint32_t max_account_data = 65535;    // a text's bytes (ours: the client has no bound)
inline constexpr std::size_t tutorial_bytes = 32;           // 256 tutorials

using AccountDataDigest = std::array<std::uint8_t, 16>;       // zeros: nothing kept
using AccountDataDigests = std::array<AccountDataDigest, account_data_slots>;

// SMSG_UPDATE_ACCOUNT_DATA and CMSG_UPDATE_ACCOUNT_DATA. `data`: the text's zlib stream, as the client sent it.
struct AccountData
{
    std::uint8_t slot = 0;
    std::uint32_t size = 0;
    std::vector<std::uint8_t> data;
    std::uint32_t time = 0;  // 3.3.5a: when it changed, Unix seconds
    std::uint64_t owner = 0; // 3.3.5a, SMSG alone: the character in the world, or 0

    bool operator==(AccountData const&) const = default;
};

// Before 3.3.5a (an error in it).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times(
    AccountDataDigests const& digests);
[[nodiscard]] cm::expected<AccountDataDigests, std::string> read_account_data_times(std::span<const std::uint8_t> body);

// The character's slots 3.3.5a's client is told the times of.
inline constexpr std::uint32_t character_slots_told = 0xAA;
struct AccountDataTimes
{
    std::uint32_t now = 0;   // Unix seconds
    std::uint32_t slots = 0; // bit n: the time of the slot n is told
    std::array<std::uint32_t, account_data_slots> times{};

    bool operator==(AccountDataTimes const&) const = default;
};
// 3.3.5a's (an error before it).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times(
    AccountDataTimes const& times);
[[nodiscard]] cm::expected<AccountDataTimes, std::string> read_account_data_slot_times(
    std::span<const std::uint8_t> body);

// What a client sends (CMSG_UPDATE_ACCOUNT_DATA) and what it is given (SMSG_UPDATE_ACCOUNT_DATA): the same bytes before
// 3.3.5a.
[[nodiscard]] cm::expected<AccountData, std::string> read_account_data(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_account_data(AccountData const& data);
// The other end of each (a test's client).
[[nodiscard]] cm::expected<AccountData, std::string> read_account_data_given(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_sent(AccountData const& data);
// SMSG_UPDATE_ACCOUNT_DATA_COMPLETE (3.3.5a): the slot is taken.
[[nodiscard]] std::vector<std::uint8_t> write_account_data_complete(std::uint8_t slot);
// The digest of its text, inflated (at most max_account_data bytes, exactly its size): an error when it is not so.
[[nodiscard]] cm::expected<AccountDataDigest, std::string> digest_of(AccountData const& data);
// A text as a client sends it (a test's client).
[[nodiscard]] cm::expected<AccountData, std::string> pack_account_data(std::uint8_t slot, std::string_view text);

[[nodiscard]] cm::expected<std::uint8_t, std::string> read_request_account_data(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_request_account_data(std::uint8_t slot); // a test's client

// The tutorial seen, below 8 × tutorial_bytes.
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_tutorial_flag(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_tutorial_flag(std::uint32_t tutorial); // a test's client

} // namespace cm::client
