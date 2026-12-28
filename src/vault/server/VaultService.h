// SPDX-License-Identifier: MIT
// `cm store`: the service that keeps the players of every realm. Alone to open their databases; the others ask it.
//
//   `cm char ...`, `cm status` (its local socket)           later: the login service, the social service, the maps (the link)
//            |                                                                  |
//   control thread: which realm, which base (Bases.h). It never waits: neither for a disk, nor for a server.
//            |                                 |                                |
//      the common base                   a base of its own                another one
//      (writer, readers)                 (writer, readers)                (writer, readers)
#pragma once

#include "centre/Service.h"
#include "vault/server/Bases.h"
#include "vault/server/LoginDoor.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/supervise/Watchdog.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cm::vault
{

struct VaultLimits // how long a thread may stay silent before it is taken for stuck
{
    std::chrono::milliseconds control{60'000};
    // Of the common base only, nothing committed while jobs wait. The one of some realms, stuck, must not end the others.
    std::chrono::milliseconds writer{60'000};
};

struct VaultServiceOptions
{
    std::filesystem::path data_dir; // its socket is there
    store::Place database;          // the common one
    cm::log::Log* log = nullptr;
    supervise::Watchdog* watchdog = nullptr;
    std::string software = "cm";
    std::function<boost::json::object()> program_status; // what `status` says of the program (version, pid...)
    std::function<void(cm::log::Level)> on_log_level;    // the setting log.level: at the start, then at each change
    std::optional<DoorOptions> door; // where the login service comes; nothing: nobody does
    std::chrono::milliseconds base_retry{10'000};
    store::WriterOptions writer{};
    VaultLimits limits{};
};

class VaultService
{
public:
    // Everything before serving: the common database, the settings, the socket of its commands. The error says what is wrong.
    [[nodiscard]] static cm::expected<std::unique_ptr<VaultService>, std::string> open(VaultServiceOptions options);
    VaultService(VaultService const&) = delete;
    VaultService& operator=(VaultService const&) = delete;
    ~VaultService();

    // Serves until stop(): this thread is the control one. Everything asked is on disk when it returns.
    void run();
    void stop(); // from any thread

    // See Bases::place_realm. From any thread; `done` comes on the control one.
    void place_realm(std::int64_t realm, link::Expansion expansion, std::string place, std::function<void(cm::expected<void, std::string>)> done);

    [[nodiscard]] std::uint16_t door_port() const; // 0 without a door

private:
    struct Impl;
    explicit VaultService(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// The program: runs until it is told to stop. Its exit code.
[[nodiscard]] int run_store(centre::ServiceOptions const& options);

} // namespace cm::vault
