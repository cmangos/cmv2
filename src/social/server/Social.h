// SPDX-License-Identifier: MIT
// The social service: who is in the world, and what they say to each other from afar, for every realm.
//
//   the relay   tells who plays through it, brings what they ask, and shows them what comes back (msg/Social.h, msg/SocialPeople.h)
//   the map     tells where each player is and what it is (msg/SocialMap.h)
//   the store   keeps the friends and the ignored (msg/SocialContacts.h), the groups and the guilds (msg/SocialStore.h): we go to it
//
// Whoever falls, the others go on, and tell everything again when they are back:
//   we fall        nobody is put out of the world. The relay tells its players "please wait", then brings them back to their channels
//   the map falls  the relay says that they are out
//   the store      the lists that are held go on; none is changed until it is back
//
// Everything is on one thread, which waits for nothing.
#pragma once

#include "gamedata/Dungeons.h"
#include "social/core/Distributor.h"
#include "social/core/Realm.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/Keys.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/json/object.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace cm::social
{

struct SocialOptions
{
    boost::asio::ip::tcp::endpoint listen;
    link::KeyPair server_key; // the centre's: the others know us by it
    link::Fingerprint relay;  // the only ones let in
    link::Fingerprint map;
    struct Store
    {
        std::string host = "127.0.0.1";
        std::uint16_t port = 0; // 0: none, nobody has friends
        link::KeyPair key;      // ours, for it
        link::Fingerprint centre_key;
    };
    Store store;
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
    RealmLimits limits;
    DistributorLimits distribution;
};

class Social
{
public:
    [[nodiscard]] static cm::expected<std::unique_ptr<Social>, std::string> open(boost::asio::io_context& io, cm::log::Log& log, SocialOptions options);
    Social(Social const&) = delete;
    Social& operator=(Social const&) = delete;
    ~Social();

    [[nodiscard]] boost::json::object status() const;
    // The dungeons of 3.3.5a, for its finder; nothing: the data of the client are not there.
    void set_dungeons(std::shared_ptr<gamedata::Dungeons const> dungeons);
    void stop();

private:
    struct Impl;
    explicit Social(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::social
