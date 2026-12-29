// SPDX-License-Identifier: MIT
// The link of the login service to the store service, which keeps the characters: kept open, opened again when it falls. On the
// control thread of the login service.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/link/Reconnector.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace cm::login
{

struct StoreLinkOptions
{
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;
    link::KeyPair key;             // the login service's own
    link::Fingerprint centre_key;  // the store's, as every service of the centre
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
};

class StoreLink
{
public:
    struct Handlers
    {
        std::function<void()> on_connected; // tell it the realms
        std::function<void()> on_lost;
        std::function<void(link::msg::RealmsReady const&)> on_ready;
        std::function<void(link::msg::CharacterCounts const&)> on_counts;
    };

    [[nodiscard]] static cm::expected<std::unique_ptr<StoreLink>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, StoreLinkOptions const& options, Handlers handlers);
    StoreLink(StoreLink const&) = delete;
    StoreLink& operator=(StoreLink const&) = delete;
    ~StoreLink();

    // Asks for the place of a realm; `done` once: nothing when it has it, else why not, for people.
    void place(link::msg::RealmPlace const& wanted, std::function<void(cm::expected<void, std::string>)> done);
    // Which game sessions there are; done(true) once it knows.
    void sessions(link::msg::SessionTable const& table, std::function<void(bool)> done);
    // Erases the characters of an account on every realm; `done` once: how many, or why not all of them yet, for people.
    void erase(std::uint32_t account, std::function<void(cm::expected<std::uint32_t, std::string>)> done);
    // For what else is asked of it (Worlds.h); nothing while it is not there.
    [[nodiscard]] std::shared_ptr<link::Connection> connection() const;
    [[nodiscard]] bool connected() const;
    [[nodiscard]] std::optional<link::LinkStats> stats() const; // while it is connected
    void stop();

private:
    struct Impl;
    explicit StoreLink(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::login
