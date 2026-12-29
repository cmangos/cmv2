// SPDX-License-Identifier: MIT
// Where the others come to the store service, and what each may ask.
//
//   the login service   brings its realms, reserves and gives the characters, says which maps are gone; it is told which realms can
//                       be used and how many characters each account has; has an account's characters erased (Eraser.h)
//   a map               what it holds (Maps.h): the login service said its key, and the realm it serves (PeerRegistry)
//   the relay           the character screens of the sessions that are open (Screens.h); it holds no character and writes none
//   the social service  the friends and the ignored of the characters (Social.h), by one link for every realm; it is told who is gone
//
// Nobody else is let in. On the control thread of the store service.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/link/PeerAuthority.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cm::vault
{

struct DoorOptions
{
    boost::asio::ip::tcp::endpoint listen;
    link::KeyPair key;          // the centre's
    link::Fingerprint login;    // the login service's
    std::optional<link::Fingerprint> relay; // the centre's own
    std::optional<link::Fingerprint> social{}; // the social service's
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
};

class Door
{
public:
    template <class T>
    using Say = std::function<void(T)>;

    struct Handlers
    {
        std::function<void(link::msg::RealmPlace, Say<link::msg::RealmPlaced>)> on_place;
        std::function<void(link::msg::AccountErase const&, Say<link::msg::AccountErased>)> on_erase;
        std::function<void()> on_login; // it is there: tell it everything (tell_ready, tell_counts)
        std::function<link::msg::SessionTableApplied(link::msg::SessionTable const&)> on_sessions;
        std::function<void(std::shared_ptr<link::Connection>)> on_relay;
        std::function<void(std::shared_ptr<link::Connection>)> on_social;
        std::function<void(link::msg::LeaseReserve const&, Say<link::msg::Reserved>)> on_reserve;
        std::function<void(link::msg::LeaseGrant const&, std::optional<std::int64_t> realm_of_the_map, Say<link::msg::Granted>)> on_grant;
        std::function<void(link::msg::HolderOf const&, Say<std::optional<link::msg::Holder>>)> on_find;
        std::function<void(std::uint64_t process, Say<bool>)> on_dead;
        std::function<void(std::shared_ptr<link::Connection> const&, link::RegisteredProcess const&)> on_map;
    };

    [[nodiscard]] static cm::expected<std::unique_ptr<Door>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, DoorOptions const& options, Handlers handlers);
    Door(Door const&) = delete;
    Door& operator=(Door const&) = delete;
    ~Door();

    // Nothing when the login service is not there: it is told all of it when it comes.
    void tell_ready(std::vector<std::uint8_t> const& realms);
    void tell_counts(link::msg::CharacterCounts const& counts);
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] std::optional<link::LinkStats> stats() const; // of its link, while there is one
    [[nodiscard]] boost::asio::ip::tcp::endpoint endpoint() const;
    void stop();

private:
    struct Impl;
    explicit Door(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::vault
