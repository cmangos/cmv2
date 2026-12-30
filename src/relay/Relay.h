// SPDX-License-Identifier: MIT
// The door of the game: the clients, once they chose a realm. It speaks each client's version of the game, and the messages of
// the centre, which knows none. It keeps no account and no character, and writes nothing.
//
//   the ports     those the realms have, as the login service says them. Realms of different versions may share one: a client says
//                 its version in its first packet. Two of the same version may not: the second is said to be out of reach
//   a session     the client proves that it logged in, the login service says whether it may play there and gives the key that
//                 encrypts what follows
//   the screen    the characters are listed, made, deleted, renamed by the store. What the client asks is always answered: its
//                 windows wait for ever
//   the lock      from the moment a character's deletion or new name is asked until the store's answer is known, nothing else is
//                 done of it: it neither enters the world nor changes again, and the client sees no name before it is written. An
//                 answer that does not come is told as a failure, and the lock stays until the list says what became of it.
//                 The lock is the session's: without either, nothing is left of it
//   the world     its character given to the map by the login service, the client's packets go there and come back, read by the map
//                 alone; but what it says from afar and asks of the others: the social service's (Social.h). Whatever ends it, the client is back at its characters: a logout, the map or the store that falls
//
// It faces the Internet: clients at once in all, from one address and before their proof, the size of what they send, their
// silence, what waits for them: all of it bounded. Everything is on one thread, which waits for nothing.
#pragma once

#include "relay/Creation.h"
#include "relay/PacketLog.h"
#include "relay/Social.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/json/object.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::relay
{

struct RelayTimes
{
    std::chrono::milliseconds proof{10'000};   // a client that proves nothing
    std::chrono::milliseconds held{2'000};     // the same, once there are too many from its address
    // From its proof to the answer, at least. A client begins to wait for it at its next image only: one that comes before is
    // lost, and its player stays on "Connected" (seen with the three clients, on the same machine or a fast network).
    std::chrono::milliseconds answer{200};
    std::chrono::milliseconds opening{15'000}; // its session, asked again until then
    std::chrono::milliseconds screen{20'000};  // a list, a creation...: longer than the centre takes to start again
    std::chrono::milliseconds request{8'000};  // one question to a service
    std::chrono::milliseconds again{200};      // before the next one
    std::chrono::milliseconds settings{3'000}; // what the store keeps for its client (ClientData.h): then it goes in without
    std::chrono::milliseconds ticket{5'000};   // between two texts of a player to the game masters
    std::chrono::milliseconds silent{120'000}; // its client pings every 30 s
    std::chrono::milliseconds idle{900'000};   // at its characters, doing nothing
    std::chrono::milliseconds port{5'000};     // a port that could not be opened, tried again
    std::chrono::milliseconds sweep{1'000};
};

struct RelayOptions
{
    struct Service
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = 0;
    };
    Service login;
    Service store;
    Service social; // port 0: none, nobody talks from afar
    link::KeyPair key;            // the relay's
    link::Fingerprint centre_key; // of the services
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
    // Empty: every port of the realms is open. Else which are not, and why.
    std::function<void(std::string const& why_not)> on_ports;
    RelayTimes times{};
    std::filesystem::path packets{}; // where PacketLog.h writes, when asked
    bool exempt_loopback = true; // this machine skips the limits per address, as at the login
};

// Clients at once before their proof, in all and from one address (an IPv6 /64). Beyond, the oldest makes room for the new one, of
// the address that has the most of them: a client proves itself in less than a second, one that only holds a place never does. Those
// that came from one address a moment ago (RelayTimes::held) do not push each other out: many players may come at once behind it,
// and how many it may have, and how fast, is limited already (game.max_per_address, game.per_address_per_minute).
inline constexpr std::size_t max_unproven = 1000;
inline constexpr std::size_t max_unproven_per_address = 20;
inline constexpr std::size_t max_creations = 20;    // characters an account makes in a row; then one a minute
inline constexpr std::size_t max_packets = 500;     // of a client in a second
inline constexpr std::size_t max_waiting = 262'144; // bytes for a client that does not read
inline constexpr std::size_t max_waiting_in_world = 1'048'576; // a crowd comes at once

class Relay
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<Relay>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, RelayOptions options);
    Relay(Relay const&) = delete;
    Relay& operator=(Relay const&) = delete;
    ~Relay();

    // Without it, no character is created.
    void set_creation(std::shared_ptr<Creation const> creation);
    // Without them, no channel of the game has a name when a player goes to another zone.
    void set_channels(std::shared_ptr<ChannelNames const> names);
    // Without them, a word of a /who is looked for in no name of a zone.
    void set_zones(std::shared_ptr<AllZoneNames const> zones);
    [[nodiscard]] boost::json::object status() const;
    [[nodiscard]] PacketLog& packets() noexcept;
    [[nodiscard]] std::size_t clients() const noexcept;
    void stop();

private:
    struct Impl;
    explicit Relay(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::relay
