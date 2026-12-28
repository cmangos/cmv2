// SPDX-License-Identifier: MIT
// Family 0x00xx: link control and acknowledgements, on every link.
//
// Hello, Heartbeat, Goodbye and Error belong to the library: Connection sends them and handles them, the application
// never sees them. DurableAck, WriteRefused and CommandAck are ordinary messages that the application (or the
// library's outboxes, later) sends and handles.
#pragma once

#include <cm/link/Durable.h>
#include <cm/link/Error.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Version.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cm::link
{

// Who a peer is, decided by the server from the key it pinned. Closed list.
enum class PeerRole : std::uint8_t
{
    supervisor, // the supervisor, to its services
    login,      // the login service
    store,      // the store
    social,     // the social service
    node,       // the node, on a game machine
    relay,      // a relay (the game side)
    map,        // a map process (the game side)
    web,        // the administration page
};

enum class GoodbyeReason : std::uint8_t
{
    shutdown, // the sender stops
    restart,  // the sender restarts: reconnect soon
    revoked,  // the receiver's key was revoked: do not reconnect
    replaced, // another connection with the same key took over
    drain,    // the sender is about to stop or upgrade: send nothing new, empty your outbox; the link stays open
};

// Why a numbered durable write was refused.
enum class WriteRefusal : std::uint8_t
{
    stale_epoch, // an older epoch: definitive, the map drops the character without saving it
    gap,         // seq > last applied + 1: send a full state (not definitive)
    not_holder,  // this process does not hold the character: definitive
    invalid,     // invalid content: definitive, the character is quarantined
};

// What the reply of a keyed write in the entities' sequences (DurableOutbox::request: an economy action, a handover)
// says about its seqs. Each reply type the outbox carries gives its own, as a function
// found by ADL next to the type:
//     OutboxVerdict outbox_verdict(const Reply&);
// Only `took` acknowledges it. After `gap`, `dropped` or `refused`, nothing of the action was applied: it leaves the
// outbox unacknowledged, and its entities go on as after a refused write (a full state, or dropped for good).
struct OutboxVerdict
{
    enum class Kind : std::uint8_t
    {
        took,    // it took its seq in each sequence: applied, or refused for a precondition (its result stored)
        gap,     // `entity`'s seq does not follow `last_applied`: as WriteRefused{gap}
        dropped, // definitive for `entity` (`reason`: stale_epoch, not_holder, invalid): as WriteRefused{reason}
        refused, // refused before its numbering (a handover to a wrong destination): its seqs are not taken
        retry,   // not served (`unavailable`): the same message again, as after a temporary error
    };

    Kind kind = Kind::took;
    Entity entity = 0;                       // gap, dropped: the entity it is about; 0: the request's only entity
    Seq last_applied = 0;                    // gap
    WriteRefusal reason = WriteRefusal::gap; // dropped
    std::string detail;                      // dropped

    [[nodiscard]] static OutboxVerdict took() { return {}; }
    [[nodiscard]] static OutboxVerdict gap(Entity entity, Seq last_applied)
    {
        return {Kind::gap, entity, last_applied, WriteRefusal::gap, {}};
    }
    [[nodiscard]] static OutboxVerdict dropped(Entity entity, WriteRefusal reason, std::string detail = {})
    {
        return {Kind::dropped, entity, 0, reason, std::move(detail)};
    }
    [[nodiscard]] static OutboxVerdict refused() { return {Kind::refused, 0, 0, WriteRefusal::gap, {}}; }
    [[nodiscard]] static OutboxVerdict retry() { return {Kind::retry, 0, 0, WriteRefusal::gap, {}}; }
};

// The generic outcome of a command.
enum class CommandResult : std::uint8_t
{
    done,       // applied (or already applied: commands are idempotent)
    stale,      // aimed at an epoch (or a process) the receiver no longer holds
    not_loaded, // aimed at a character the receiver never loaded
    refused,    // the receiver will not apply it: see code and detail
};

namespace msg
{

// The start of Hello and of Welcome, the same in every version of the protocol, forever: a side reads it before
// anything else, so a peer of another version is refused with both versions and both programs named.
struct Greeting
{
    std::uint16_t version = 0; // the sender's protocol_version
    std::string software;      // the sender's program and release, e.g. "the node 0.1.0 (a1b2c3d)"

    static void fields(auto& self, auto& io)
    {
        io.u16(self.version);
        io.string(self.software, limits::name);
    }
    bool operator==(const Greeting&) const = default;
};

struct Welcome
{
    std::uint16_t version = protocol_version; // frozen (Greeting)
    std::string software;                     // frozen (Greeting)
    std::uint32_t heartbeat_ms = 0;           // the interval both sides use from now on
    PeerRole server_role = PeerRole::login;
    std::string server_name;
    std::uint64_t client_id = 0;           // the id the server knows the client by
    PeerRole client_role = PeerRole::node; // the role the server knows the client as

    static void fields(auto& self, auto& io)
    {
        io.u16(self.version);
        io.string(self.software, limits::name);
        io.u32(self.heartbeat_ms);
        io.enumeration(self.server_role, PeerRole::web);
        io.string(self.server_name, limits::name);
        io.u64(self.client_id);
        io.enumeration(self.client_role, PeerRole::web);
    }
    bool operator==(const Welcome&) const = default;
};

// The first message of every link, from the client. On a first contact (the key presented in TLS is unknown), the
// token proves the invitation: the server burns it and pins that TLS key under `name` (the key itself is not
// repeated: TLS already proved its possession). Once the key is pinned, token and name are left empty (a token sent
// by a known key is ignored and stays unused).
struct Hello
{
    static constexpr Opcode opcode = Opcode::hello;
    static constexpr MessageClass message_class = MessageClass::control;
    using Reply = Welcome;

    std::uint16_t version = protocol_version; // frozen (Greeting)
    std::string software;                     // frozen (Greeting)
    std::string token;
    std::string name;

    static void fields(auto& self, auto& io)
    {
        io.u16(self.version);
        io.string(self.software, limits::name);
        io.string(self.token, limits::token);
        io.string(self.name, limits::name);
    }
    bool operator==(const Hello&) const = default;
};

// Both ways, every heartbeat interval. From the echo, each side measures the round trip and the clock offset:
//   round trip = (now - when we sent echo_time) - echo_delay, on our monotonic clock;
//   offset     = send_time + round trip / 2 - our clock now (the peer's clock minus ours).
struct Heartbeat
{
    static constexpr Opcode opcode = Opcode::heartbeat;
    static constexpr MessageClass message_class = MessageClass::control;

    std::uint64_t send_time = 0;  // the sender's clock (Unix time, µs) when it sent this heartbeat
    std::uint64_t echo_time = 0;  // the last send_time received from the peer; 0 before the first one
    std::uint32_t echo_delay = 0; // µs between receiving that heartbeat and sending this one

    static void fields(auto& self, auto& io)
    {
        io.u64(self.send_time);
        io.u64(self.echo_time);
        io.u32(self.echo_delay);
    }
    bool operator==(const Heartbeat&) const = default;
};

struct Goodbye
{
    static constexpr Opcode opcode = Opcode::goodbye;
    static constexpr MessageClass message_class = MessageClass::control;

    GoodbyeReason reason = GoodbyeReason::shutdown;
    std::string message;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.reason, GoodbyeReason::drain);
        io.string(self.message, limits::text);
    }
    bool operator==(const Goodbye&) const = default;
};

// The payload of an error reply, and the fatal-error notification.
struct Error
{
    static constexpr Opcode opcode = Opcode::error;
    static constexpr MessageClass message_class = MessageClass::control;

    Errc code = Errc::none; // a wire code (below 0x0100): a sender maps its local codes to `internal`
    std::string message;
    std::uint32_t retry_after_ms = 0; // with `unavailable`: when to try again; 0 = the requester's own delay

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.code, last_wire_code);
        io.string(self.message, limits::text);
        io.u32(self.retry_after_ms);
    }
    bool operator==(const Error&) const = default;
};

// A numbered durable write is committed: every write of `character` under `epoch` up to `seq`.
struct DurableAckEntry
{
    std::uint32_t character = limits::min_character; // the character's GUID
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0; // the last seq applied, cumulative

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
    }
    bool operator==(const DurableAckEntry&) const = default;
};

// the store → map, after each commit: one per commit and per sender, listing what the commit made durable. Only this
// frees the sender's outbox.
struct DurableAck
{
    static constexpr Opcode opcode = Opcode::durable_ack;
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::vector<DurableAckEntry> entries;

    static void fields(auto& self, auto& io) { io.list(self.entries, limits::durable_acks); }
    bool operator==(const DurableAck&) const = default;
};

// the store → map: a numbered durable write is refused. All reasons but `gap` are definitive.
struct WriteRefused
{
    static constexpr Opcode opcode = Opcode::write_refused;
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;          // the epoch of the refused write
    std::uint32_t seq = 0;            // the seq of the refused write
    WriteRefusal reason = WriteRefusal::gap;
    std::uint32_t last_applied = 0;   // with `gap`: the last seq applied (the full state continues after it)
    std::string detail;               // for the logs (what is invalid), sanitised by the sender

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.enumeration(self.reason, WriteRefusal::invalid);
        io.u32(self.last_applied);
        io.string(self.detail, limits::text);
    }
    bool operator==(const WriteRefused&) const = default;
};

// The receiver of a command → its sender: the command `command_id` is acknowledged.
struct CommandAck
{
    static constexpr Opcode opcode = Opcode::command_ack;
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    CommandResult result = CommandResult::done;
    std::uint16_t code = 0;  // the command's own result code, defined with the command; 0 = none
    std::uint64_t value = 0; // a value the command defines (the pid of a started process...); 0 = none
    std::string detail;      // for the logs, sanitised by the sender

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.enumeration(self.result, CommandResult::refused);
        io.u16(self.code);
        io.u64(self.value);
        io.string(self.detail, limits::text);
    }
    bool operator==(const CommandAck&) const = default;
};

// The family, for Registry.h.
using ControlFamily = TypeList<Greeting, Hello, Welcome, Heartbeat, Goodbye, Error, DurableAckEntry, DurableAck,
                               WriteRefused, CommandAck>;

} // namespace msg

[[nodiscard]] std::string_view to_string(PeerRole role) noexcept;
[[nodiscard]] std::string_view to_string(GoodbyeReason reason) noexcept;

} // namespace cm::link
