// SPDX-License-Identifier: MIT
// `cm login`: the login service.
//
//      the clients (port 3724)                                   `cm account ...`, `cm status` (its local socket)
//            |                                                                  |      the relay (the link): its sessions
//   network thread: the logins, the realm list.               control thread: the commands, the housekeeping.
//   Reads memory only, never waits for the disk               Never waits either: their work is posted
//            |                                                                  |
//            +-------------> writer thread, readers: the database <-------------+
//                            memory follows what is durable (Memory.h, Disk.h)
#pragma once

#include "centre/Service.h"
#include "login/server/Disk.h"
#include "login/server/RelayDoor.h"
#include "login/server/StoreLink.h"
#include "login/server/Trash.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/supervise/Watchdog.h>

#include <boost/asio/ip/tcp.hpp>
#include <boost/json/object.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <string>

namespace cm::login
{

// How long each thread may stay silent before it is taken for stuck.
struct WatchLimits
{
    std::chrono::milliseconds network{10'000};
    std::chrono::milliseconds control{60'000};
    // Nothing committed while jobs wait. One that waits for the disk to come back is not stuck; a slow disk stays far below.
    std::chrono::milliseconds writer{60'000};
};

struct LoginServiceOptions
{
    std::filesystem::path data_dir; // its socket is there
    store::Place database;
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::string_view software = "cm";
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    std::function<void(cm::log::Level)> on_log_level;    // the setting log.level: at the start, then at each change
    // On the thread of run(): empty once the game clients can come, else why their port cannot be opened. It is tried again every
    // port_retry, and as soon as a command changes it: a port already taken must not end the one who would change it.
    std::function<void(std::string const& why_not)> on_listening;
    std::chrono::milliseconds port_retry{5'000};
    std::optional<StoreLinkOptions> store; // where the characters are; nothing: there is none to ask
    std::optional<RelayDoorOptions> relay; // where the relay comes; nothing: there is none to wait for
    bool first_realms = false; // a new server gets one realm for each version of the game, once the store is there
    TrashTimes trash{};
    DiskOptions disk{};
    WatchLimits limits{};
    std::chrono::milliseconds beat{1'000}; // how often it looks at who is where: the players of each realm, its worlds, the trash
};

class LoginService
{
public:
    // Everything before serving: the database, the settings, memory, the socket of its commands. The error says what is wrong.
    [[nodiscard]] static cm::expected<std::unique_ptr<LoginService>, std::string> open(LoginServiceOptions options);
    LoginService(LoginService const&) = delete;
    LoginService& operator=(LoginService const&) = delete;
    ~LoginService();

    // Serves until stop(): this thread is the control one. Everything decided is on disk when it returns.
    void run();
    void stop(); // from any thread

    // Where the game clients are awaited, when their port could be opened at once.
    [[nodiscard]] boost::asio::ip::tcp::endpoint endpoint() const;
    [[nodiscard]] std::uint16_t relay_port() const; // 0 without a door for it
    [[nodiscard]] Disk& disk() noexcept;

private:
    struct Impl;
    explicit LoginService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_login(centre::ServiceOptions const& options);

} // namespace cm::login
