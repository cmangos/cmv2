// SPDX-License-Identifier: MIT
// The map: a world for each realm the login service names, each with its characters at the store (Keeper.h), and the relay that brings
// the clients to them (msg/World.h). It tells the social service who is where (msg/SocialMap.h). It has no address to set: it takes a free port, which the login service tells the relay.
//
//   the relay falls           its players are written and given back, at once
//   the store falls           they play on; when it is back, it holds none of them here any more: they are out, at their characters
//   the login service falls   nothing changes, but nobody comes in
//   the social service falls  nothing changes here; back, it is told again who is where
//   we fall                   what was played since the last save is lost, 30 seconds at most
//
// Everything is on one thread, which waits for nothing.
#pragma once

#include "map/Keeper.h"
#include "rules/Database.h"
#include "map/Tables.h"
#include "map/World.h"

#include <cm/admin/Dispatcher.h>

#include <boost/json/object.hpp>

#include <functional>
#include <memory>
#include <string>

namespace cm::map
{

struct MapOptions
{
    struct Service
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = 0;
    };
    Service login;
    Service social; // port 0: none, nobody talks from afar
    link::KeyPair key;        // the map's, for the login service
    link::KeyPair server_key; // the centre's: the relay knows the map by it
    link::Fingerprint relay;  // the only one let in
    KeeperOptions store;      // its centre_key is the login service's too
    std::string listen = "127.0.0.1";
    std::chrono::milliseconds turn{100};
    WorldRules rules{};
    std::function<void()> on_worlds{}; // the login service said which there are
};

class Map
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<Map>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, std::shared_ptr<Tables const> tables, MapOptions options);
    Map(Map const&) = delete;
    Map& operator=(Map const&) = delete;
    ~Map();

    void set_tables(std::shared_ptr<Tables const> tables);
    void set_rules(std::vector<rules::Change> changes); // for all its realms, at once
    [[nodiscard]] boost::json::object status() const;
    // player.list and player.kick (Players.h).
    [[nodiscard]] admin::Result players(admin::Args const& args) const;
    [[nodiscard]] admin::Result kick(admin::Args const& args);
    // Its players are written and given back; `done` once they are, or `within`.
    void stop(std::chrono::milliseconds within, std::function<void()> done);

private:
    struct Impl;
    explicit Map(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::map
