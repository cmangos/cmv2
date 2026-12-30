// SPDX-License-Identifier: MIT
// Where the relay and the map come. The relay: it is told the realms and their ports, says which ones can be reached, and asks who its clients are
// (Sessions.h). Only their two keys are let in; the map's link is given to Worlds.h. On the control thread of the login service.
//
//   a session opens    checked here, told to the store (it answers a relay about the accounts it holds, and no other), then
//                      answered with the key of its login
//   the relay falls    its clients are gone with it: it comes back with none
//   we fall            the relay keeps its clients, and brings them back
#pragma once

#include "login/server/RulesTold.h"
#include "login/server/Sessions.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Placement.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace cm::login
{

struct RelayDoorOptions
{
    boost::asio::ip::tcp::endpoint listen;
    link::KeyPair key;       // the centre's
    link::Fingerprint relay;
    std::optional<link::Fingerprint> map; // nothing: there is none
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
};

class RelayDoor
{
public:
    struct Handlers
    {
        std::function<link::msg::RelayRealms()> realms; // as they are now
        std::function<RealmRules()> rules;
        std::function<void(std::set<std::uint8_t>)> on_doors; // the realms that can be reached; none once the relay is gone
        // Tells the store which sessions there are; done(true) once it knows.
        std::function<void(link::msg::SessionTable const&, std::function<void(bool)>)> tell_store;
        std::function<std::int64_t()> now;
        std::function<void(std::shared_ptr<link::Connection>)> on_map{};
        // A player of this session enters the world.
        std::function<void(Sessions::Held const&, std::uint32_t character, std::function<void(link::msg::WorldEntry const&)>)> enter{};
        std::function<void()> on_relay{}; // it is there: tell_relay reaches it
    };

    [[nodiscard]] static cm::expected<std::unique_ptr<RelayDoor>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, RelayDoorOptions const& options, Sessions& sessions, Handlers handlers);
    RelayDoor(RelayDoor const&) = delete;
    RelayDoor& operator=(RelayDoor const&) = delete;
    ~RelayDoor();

    // Now and then: the realms if they changed, what changed of the accounts that play, the sessions that must end.
    void look();
    // The store is there again: every session.
    void tell_store_all();
    void tell_relay(link::msg::ProcessDirectory const& directory);
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] std::map<std::uint8_t, std::string> const& why_not() const noexcept; // the doors that could not be opened
    [[nodiscard]] boost::asio::ip::tcp::endpoint endpoint() const;
    void stop();

private:
    struct Impl;
    explicit RelayDoor(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::login
