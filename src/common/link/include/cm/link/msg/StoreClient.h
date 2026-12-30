// SPDX-License-Identifier: MIT
// Client data (0x1705, 0x1706, 0x170A, 0x170B), relay → the store: what
// a client family asks the server to keep for it, kept for the relay that speaks that client. The relay talks to
// the store directly (never through a map, so a character's handover between maps never holds a request), and only
// about the account of one of its own open sessions (the session table the login service pushes to the store; any other request
// gets the error reply `refused`). Its realm is the one the relay named when it asked for its characters (`unavailable` for a
// character until then). What is of an account is tagged with the session's client family: a
// relay of another family never sees it.
//
//   account data  numbered slots (0 to 31), each kept per account (for all the realms) or per character, as the client sent
//                 it (compressed, never read by the centre), with its decompressed size, the time and
//                 a digest the relay computed (the current families: the MD5 of the decompressed text, which their
//                 clients compare at login; wotlk compares the times). Which slot is per account or per character is
//                 the client family's (the current ones: 0, 2, 4 per account; 1, 3, 5, 6, 7 per character): the relay
//                 says it in every request. A write is the slot's new content, whole (or its erasure): no lock, no
//                 state between two requests, so a request lost (a cut, a handover, a relay's restart) blocks nothing;
//                 the relay sends one slot's writes one at a time.
//   tutorials     a bit field per account (for all the realms): bit n = the client family's tutorial n (byte n / 8, bit
//                 n mod 8, least significant first), trailing zero bytes trimmed. The relay holds it for its session
//                 and writes it whole after a change (seen, all seen, reset).
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::uint8_t max_client_data_slot = 31;       // a mask is 32 bits: bit n = slot n
inline constexpr std::uint32_t max_client_data_size = 65535;    // a slot's decompressed size (the clients' bound)
inline constexpr std::size_t max_client_data_bytes = std::size_t{66} * 1024; // its bytes as sent: compressed, at most a bit more
inline constexpr std::size_t max_client_data_digest = 32;       // the relay's digest (MD5 for the current families)
inline constexpr std::size_t max_tutorial_bytes = 8192;         // 65 536 tutorials

// One slot as kept: absent from a reply when the slot is empty.
struct ClientDataEntry
{
    std::uint8_t slot = 0;
    bool per_character = false;
    std::int64_t time = 0;         // Unix seconds, as the relay gave it
    std::uint32_t size = 0;        // decompressed, 1 to 65 535
    std::vector<std::uint8_t> digest;
    std::vector<std::uint8_t> data; // as the client sent it; empty when the request did not ask for the bytes

    static void fields(auto& self, auto& io)
    {
        io.u8(self.slot, max_client_data_slot);
        io.boolean(self.per_character);
        io.i64(self.time);
        io.u32(self.size, 1, max_client_data_size);
        io.blob(self.digest, max_client_data_digest);
        io.blob(self.data, max_client_data_bytes);
    }
    friend bool operator==(ClientDataEntry const&, ClientDataEntry const&) = default;
};

struct ClientDataReply
{
    std::vector<ClientDataEntry> entries; // the account's slots asked, then the character's, by slot

    static void fields(auto& self, auto& io) { io.list(self.entries, 2 * (max_client_data_slot + 1)); }
    friend bool operator==(ClientDataReply const&, ClientDataReply const&) = default;
};

// relay → the store (read): the slots asked, of the account and of one of its characters on the realm. The current
// families ask every slot without the bytes at login (their digests or times) and the bytes of one slot when the
// client asks it. Answered after the account's writes already answered (a read sees every write it follows).
struct ClientDataGet
{
    static constexpr Opcode opcode{0x1705};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = ClientDataReply;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = 0;       // 0: none (the character screen): character_slots is ignored
    std::uint32_t account_slots = 0;   // bit n: slot n, kept per account
    std::uint32_t character_slots = 0; // bit n: slot n, kept per character
    bool with_data = false;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, 0, limits::max_character);
        io.u32(self.account_slots);
        io.u32(self.character_slots);
        io.boolean(self.with_data);
    }
    friend bool operator==(ClientDataGet const&, ClientDataGet const&) = default;
};

enum class ClientDataResult : std::uint8_t
{
    ok,
    not_yours,   // the character is not a living character of the account on the relay's realm
    unavailable, // try later (with the same key): the store degraded or draining, or the same key in flight
};

struct ClientDataSetResult
{
    ClientDataResult result = ClientDataResult::unavailable;

    static void fields(auto& self, auto& io) { io.enumeration(self.result, ClientDataResult::unavailable); }
    friend bool operator==(ClientDataSetResult const&, ClientDataSetResult const&) = default;
};

// relay → the store (keyed durable write): a slot's new content, whole, or its erasure (size 0: the bytes and the
// digest are ignored). Answered after the commit.
struct ClientDataSet
{
    static constexpr Opcode opcode{0x1706};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = ClientDataSetResult;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = 0; // 0: the slot is kept per account; else per this character
    std::uint8_t slot = 0;
    std::int64_t time = 0;
    std::uint32_t size = 0; // decompressed; 0: erase
    std::vector<std::uint8_t> digest;
    std::vector<std::uint8_t> data;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, 0, limits::max_character);
        io.u8(self.slot, max_client_data_slot);
        io.i64(self.time);
        io.u32(self.size, 0, max_client_data_size);
        io.blob(self.digest, max_client_data_digest);
        io.blob(self.data, max_client_data_bytes);
    }
    friend bool operator==(ClientDataSet const&, ClientDataSet const&) = default;
};

struct TutorialsReply
{
    std::vector<std::uint8_t> bits; // empty: none seen (or never written)

    static void fields(auto& self, auto& io) { io.blob(self.bits, max_tutorial_bytes); }
    friend bool operator==(TutorialsReply const&, TutorialsReply const&) = default;
};

// relay → the store (read): the account's tutorials, for the session's client family.
struct TutorialsGet
{
    static constexpr Opcode opcode{0x170A};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = TutorialsReply;

    std::uint64_t session = 0;
    std::uint32_t account = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
    }
    friend bool operator==(TutorialsGet const&, TutorialsGet const&) = default;
};

// relay → the store (keyed durable write): the account's whole field (trailing zero bytes trimmed by the store; empty:
// reset). Answered after the commit.
struct TutorialsSet
{
    static constexpr Opcode opcode{0x170B};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = ClientDataSetResult;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::vector<std::uint8_t> bits;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u32(self.account);
        io.blob(self.bits, max_tutorial_bytes);
    }
    friend bool operator==(TutorialsSet const&, TutorialsSet const&) = default;
};

// The family, for Registry.h.
using StoreClientFamily = TypeList<ClientDataEntry, ClientDataReply, ClientDataGet, ClientDataSetResult, ClientDataSet,
                                   TutorialsReply, TutorialsGet, TutorialsSet>;

} // namespace msg

} // namespace cm::link
