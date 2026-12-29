// SPDX-License-Identifier: MIT
// Family 0x0Dxx: playing. The map is one process that has a world for each realm; to the store, each world is a map process of its
// own, with its own key, made at each start.
//
//   the login service → map   WorldRealms (state): the realms there are
//   map → the login service   WorldsHosted (state): its port, and which worlds can be entered. The store is told their keys
//                             (PeerRegistry), the relay their port (ProcessDirectory)
//   relay → map               WorldEnter → WorldEntered: a character that was given to this world (WorldEntry), for a client;
//                             ClientPacket; WorldLeave: its client is gone, or must go; WorldAccount: what changed of its account;
//                             WorldRenamed: a character that is not in the world has another name
//   map → relay               ServerPacket: one packet of the game, for one client or several; WorldLeft: a player is out, its
//                             character written
//
// The packets are the client's own, of its version: the relay reads none of them, and the centre sees none. When the link between
// the relay and the map falls, every player is out: the map writes them, the relay brings their clients back to their characters.
#pragma once

#include <cm/link/Expansion.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Session.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_game_packet = std::size_t{1} << 20U; // the body of a packet of the game

struct WorldRealm
{
    std::uint8_t realm = 1;
    Expansion expansion = Expansion::wotlk;
    std::string name;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.enumeration(self.expansion, last_expansion);
        io.string(self.name, limits::name);
    }
    friend bool operator==(WorldRealm const&, WorldRealm const&) = default;
};

struct WorldRealms
{
    static constexpr Opcode opcode{0x0D01};
    static constexpr MessageClass message_class = MessageClass::state;

    std::vector<WorldRealm> realms;

    static void fields(auto& self, auto& io) { io.list(self.realms, limits::max_realm_id); }
    friend bool operator==(WorldRealms const&, WorldRealms const&) = default;
};

struct HostedWorld
{
    std::uint8_t realm = 1;
    std::array<std::uint8_t, 32> key{}; // the fingerprint of the one it connects to the store with
    bool ready = false;                 // the store welcomed it
    std::uint32_t players = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.array(self.key);
        io.boolean(self.ready);
        io.u32(self.players);
    }
    friend bool operator==(HostedWorld const&, HostedWorld const&) = default;
};

struct WorldsHosted
{
    static constexpr Opcode opcode{0x0D02};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint16_t port = 1; // the relays come there
    std::vector<HostedWorld> worlds;

    static void fields(auto& self, auto& io)
    {
        io.u16(self.port, std::uint16_t{1}, std::uint16_t{0xFFFF});
        io.list(self.worlds, limits::max_realm_id);
    }
    friend bool operator==(WorldsHosted const&, WorldsHosted const&) = default;
};

enum class WorldEnterResult : std::uint8_t
{
    ok,          // in the world: its packets follow
    not_given,   // the character is not this world's any more: ask the login service again
    unavailable, // not now: its database cannot be read, the map stops
};

struct WorldEntered
{
    WorldEnterResult result = WorldEnterResult::unavailable;

    static void fields(auto& self, auto& io) { io.enumeration(self.result, WorldEnterResult::unavailable); }
    friend bool operator==(WorldEntered const&, WorldEntered const&) = default;
};

struct WorldEnter
{
    static constexpr Opcode opcode{0x0D10};
    static constexpr MessageClass message_class = MessageClass::durable_keyed; // its key: the session and the epoch
    using Reply = WorldEntered;

    std::uint64_t session = 1;
    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 1;
    AccountFact account;
    std::string account_name; // for those who look at the players

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch, limits::min_key, limits::max_key);
        io.object(self.account);
        io.string(self.account_name, limits::account_name);
    }
    friend bool operator==(WorldEnter const&, WorldEnter const&) = default;
};

struct WorldLeave
{
    static constexpr Opcode opcode{0x0D11};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 1;

    static void fields(auto& self, auto& io) { io.u64(self.session, limits::min_key, limits::max_key); }
    friend bool operator==(WorldLeave const&, WorldLeave const&) = default;
};

// Relay → map (state): the account of who comes in, or plays, changed: it is silenced, or speaks again.
struct WorldAccount
{
    static constexpr Opcode opcode{0x0D15};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint64_t session = 1;
    AccountFact account;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.object(self.account);
    }
    friend bool operator==(WorldAccount const&, WorldAccount const&) = default;
};

// Relay → map (state): this character was renamed, before the clients in the world are told to forget its name and ask for it again.
struct WorldRenamed
{
    static constexpr Opcode opcode{0x0D16};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
    }
    friend bool operator==(WorldRenamed const&, WorldRenamed const&) = default;
};

struct ClientPacket
{
    static constexpr Opcode opcode{0x0D12};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 1;
    std::uint16_t number = 0; // as the client's version has it
    std::vector<std::uint8_t> body;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u16(self.number);
        io.blob(self.body, max_game_packet);
    }
    friend bool operator==(ClientPacket const&, ClientPacket const&) = default;
};

struct ServerPacket
{
    static constexpr Opcode opcode{0x0D13};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions; // all of one version
    std::uint16_t number = 0;
    std::vector<std::uint8_t> body;

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_relay_sessions);
        io.u16(self.number);
        io.blob(self.body, max_game_packet);
    }
    friend bool operator==(ServerPacket const&, ServerPacket const&) = default;
};

enum class WorldLeftReason : std::uint8_t
{
    logout,   // its player asked for it, and was told
    returned, // called elsewhere, or by an administrator
    lost,     // the store does not know it as this world's any more: what was not written is lost
    stopping, // the map stops
    kicked,   // by an administrator: its client is cut, and logs in again
};

struct WorldLeft
{
    static constexpr Opcode opcode{0x0D14};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 1;
    WorldLeftReason reason = WorldLeftReason::logout;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.enumeration(self.reason, WorldLeftReason::kicked);
    }
    friend bool operator==(WorldLeft const&, WorldLeft const&) = default;
};

using WorldFamily = TypeList<WorldRealm, WorldRealms, HostedWorld, WorldsHosted, WorldEntered, WorldEnter, WorldLeave, ClientPacket,
                             ServerPacket, WorldLeft, WorldAccount, WorldRenamed>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::WorldLeftReason reason) noexcept
{
    switch (reason)
    {
    case msg::WorldLeftReason::logout: return "logged out";
    case msg::WorldLeftReason::returned: return "called elsewhere";
    case msg::WorldLeftReason::lost: return "not held here any more";
    case msg::WorldLeftReason::stopping: return "the map stops";
    case msg::WorldLeftReason::kicked: return "disconnected by an administrator";
    }
    return "unknown";
}

} // namespace cm::link
