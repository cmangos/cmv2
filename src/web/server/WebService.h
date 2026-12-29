// SPDX-License-Identifier: MIT
// `cm web`: the administration page of the server. It shows the server as it lives (Watch only ever sends `status`), and gives the
// few orders of Orders.h, for who is logged in: every account of the page may give them all.
//
//   browser --HTTP, WebSocket--> network thread --local sockets--> supervisor, login, store, social, web
//                                 |          |
//                      passwords, files     database (its writer's thread)
//
// Who gets in, in this order:
//   - while an account has the password it was made with, this machine only, whatever web.address says;
//   - under one of our names (Access.h, is_our_host), and for a request that does something, or a WebSocket, from our own page;
//   - with an account of the page (its own, nothing to do with those of the players), a password, then a session (Sessions.h);
//     with the password the account was made with, that session changes the password, and does nothing else.
//
// HTTP: GET / and the files of the page; GET /api/session; POST /api/login, /api/logout, /api/password, /api/order,
// /api/logs (the last lines of every service, LogTail.h), /api/game (what the client says of the game, GameData.h), GET /game/... (its
// pictures, for who is logged in: they are not ours to give); GET /ws, the
// WebSocket that is sent the map of the server (ServerMap.h) every two seconds. Nothing else is there.
#pragma once

#include "centre/Service.h"
#include "web/server/HttpServer.h"

#include <cm/admin/Commands.h>
#include <cm/bytes/Expected.h>
#include <cm/crypto/Scrypt.h>
#include <cm/log/Log.h>
#include <cm/store/Connection.h>
#include <cm/store/Writer.h>
#include <cm/supervise/Watchdog.h>

#include <boost/asio/ip/tcp.hpp>
#include <boost/json/object.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace cm::web
{

// web.account.*, then the generic ones.
[[nodiscard]] std::span<const admin::CommandSpec> web_commands() noexcept;

struct WebServiceOptions
{
    std::filesystem::path data_dir; // the sockets of every service are there
    store::Place database;
    std::filesystem::path program_dir; // what web.pages is read from
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::string software = "cm";
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    std::function<void(cm::log::Level)> on_log_level;    // the setting log.level: at the start, then at each change
    std::function<void(std::string const& why_not)> on_listening; // its port, at each change; empty: it listens
    HttpLimits limits;
    crypto::ScryptCost cost; // of the passwords made from now on
    std::chrono::milliseconds port_retry{5000};
    std::chrono::milliseconds pages_check{5000};
    std::chrono::milliseconds watch_period{2000};
    std::chrono::milliseconds watch_patience{1000};
    std::chrono::milliseconds order_patience{30000}; // as the command line
    std::chrono::milliseconds refused_said_every{10000}; // the passwords refused without a look: one line of the log at most
    std::chrono::milliseconds logs_retry{2000};
    std::chrono::milliseconds logs_detail_for{15000};
    // Whether both ends of a connection are on this machine; empty: is_this_machine. The tests have one machine only.
    std::function<bool(boost::asio::ip::address const& peer, boost::asio::ip::address const& own)> is_here;
    std::function<std::int64_t()> clock; // of the sessions, Unix seconds; empty: that of the system
    store::WriterOptions writer{};
};

class WebService
{
public:
    // Everything before serving: its database, the first account, the socket of its commands. The error says what is wrong.
    [[nodiscard]] static cm::expected<std::unique_ptr<WebService>, std::string> open(WebServiceOptions options);
    WebService(WebService const&) = delete;
    WebService& operator=(WebService const&) = delete;
    ~WebService();

    // Serves until stop(): this thread is the network one.
    void run();
    void stop(); // from any thread

private:
    struct Impl;
    explicit WebService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_web(centre::ServiceOptions const& options);

} // namespace cm::web
