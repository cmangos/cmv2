// SPDX-License-Identifier: MIT
// Where the login service comes: it brings its realms, it is told which ones can be used and how many characters each account has.
// Only its key is let in. On the control thread of the store service.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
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
    link::Fingerprint login;    // the only one let in
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
};

class LoginDoor
{
public:
    struct Handlers
    {
        std::function<void(link::msg::RealmPlace, std::function<void(link::msg::RealmPlaced)>)> on_place;
        std::function<void()> on_login; // it is there: tell it everything (tell_ready, tell_counts)
    };

    [[nodiscard]] static cm::expected<std::unique_ptr<LoginDoor>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, DoorOptions const& options, Handlers handlers);
    LoginDoor(LoginDoor const&) = delete;
    LoginDoor& operator=(LoginDoor const&) = delete;
    ~LoginDoor();

    // Nothing when it is not there: it is told all of it when it comes.
    void tell_ready(std::vector<std::uint8_t> const& realms);
    void tell_counts(link::msg::CharacterCounts const& counts);
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] std::optional<link::LinkStats> stats() const; // of the link, while there is one
    [[nodiscard]] boost::asio::ip::tcp::endpoint endpoint() const;
    void stop();

private:
    struct Impl;
    explicit LoginDoor(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::vault
