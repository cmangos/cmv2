// SPDX-License-Identifier: MIT
// Where the relay comes: it is told the realms and their ports, says which ones can be reached, and asks who its clients are
// (Sessions.h). Only its key is let in. On the control thread of the login service.
//
//   a session opens    checked here, told to the store (it answers a relay about the accounts it holds, and no other), then
//                      answered with the key of its login
//   the relay falls    its clients are gone with it: it comes back with none
//   we fall            the relay keeps its clients, and brings them back
#pragma once

#include "login/server/Sessions.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace cm::login
{

struct RelayDoorOptions
{
    boost::asio::ip::tcp::endpoint listen;
    link::KeyPair key;       // the centre's
    link::Fingerprint relay; // the only one let in
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
};

class RelayDoor
{
public:
    struct Handlers
    {
        std::function<link::msg::RelayRealms()> realms; // as they are now
        std::function<void(std::set<std::uint8_t>)> on_doors; // the realms that can be reached; none once the relay is gone
        // Tells the store which sessions there are; done(true) once it knows.
        std::function<void(link::msg::SessionTable const&, std::function<void(bool)>)> tell_store;
        std::function<std::int64_t()> now;
    };

    [[nodiscard]] static cm::expected<std::unique_ptr<RelayDoor>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, RelayDoorOptions const& options, Sessions& sessions, Handlers handlers);
    RelayDoor(RelayDoor const&) = delete;
    RelayDoor& operator=(RelayDoor const&) = delete;
    ~RelayDoor();

    // Now and then: the realms if they changed, the sessions that must end.
    void look();
    // The store is there again: every session.
    void tell_store_all();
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
