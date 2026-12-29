// SPDX-License-Identifier: MIT
// supervisor.db: the supervisor's own small database (no game data, ever). Always SQLite: a file beside it, whatever engine its
// services use.
//
//   setting            its settings: the directory of the centre, the ordered start and stop, those of cm::supervise (process.*,
//                      restart.*, memory.*), log.*
//   service_hold       the services an operator stopped (`cm service stop`): they stay stopped, across restarts, until
//                      `cm service start`
//   supervise_*        those of cm::supervise (DatabaseRecords.h): the children it runs (found again after a restart), the port of
//                      its supervision link
//   centre_reset       each new era of the store: a reset of the whole centre (its first start, a fall, an operator's restart of
//                      the store), or the halt after one fall too many (`cm service resume`)
//   service_database   where each service keeps its database, given in its launch block: a file, relative to the data directory
//                      or absolute, or the address of one on a server, password included. supervisor.db is private for that
//                      (cm/paths/Private.h)
//
// Once the centre runs, nothing is written on the supervisor's thread: a disk that blocks would hold it, and nothing would be
// supervised meanwhile. A thread of the database writes (store::Writer), in the order of the changes; what the supervisor needs again
// at once (its children, the profiles) is in memory. A service begins once it is written that it runs (Supervisor.h, "record").
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>
#include <cm/store/Writer.h>
#include <cm/supervise/Settings.h>
#include <cm/supervise/DatabaseRecords.h>

#include <boost/asio/any_io_executor.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::centre
{

namespace setting
{

using store::SettingDef;
using store::SettingType;

inline constexpr SettingDef directory_host{.key = "directory.host",
    .type = SettingType::text,
    .default_value = "127.0.0.1",
    .description = "Host the centre's services reach each other at (in their launch blocks)"};
inline constexpr SettingDef login_port{.key = "directory.login_port",
    .type = SettingType::integer,
    .default_value = "3725",
    .description = "Port the login service listens on (relays, maps, nodes, the centre)",
    .min = 1,
    .max = 65535};
inline constexpr SettingDef store_port{.key = "directory.store_port",
    .type = SettingType::integer,
    .default_value = "3726",
    .description = "Port the store listens on (maps, relays, the centre)",
    .min = 1,
    .max = 65535};
inline constexpr SettingDef social_port{.key = "directory.social_port",
    .type = SettingType::integer,
    .default_value = "3727",
    .description = "Port the social service listens on (relays, maps, the centre)",
    .min = 1,
    .max = 65535};
inline constexpr SettingDef start_wait{.key = "service.start_wait_s",
    .type = SettingType::integer,
    .default_value = "60",
    .description = "At start, how long a service may take to be ready before the next one is started",
    .min = 0,
    .max = 3600};
inline constexpr SettingDef stop_grace{.key = "service.stop_grace_s",
    .type = SettingType::integer,
    .default_value = "40",
    .description = "Ordered stop: how long a service has to drain (30 s) and end before it is killed",
    .min = 1,
    .max = 3600};

inline constexpr std::array<std::string_view, 2> transports{"automatic", "network"};
inline constexpr SettingDef transport{.key = "link.transport",
    .type = SettingType::text,
    .default_value = "automatic",
    .description = "How the programs of the server reach each other. automatic: a local socket on the same machine, the encrypted "
                   "network otherwise; network: always the encrypted network. At the next start of cm",
    .choices = transports};
inline constexpr std::array<std::string_view, 6> log_levels{"error", "warning", "info", "basic", "detail", "debug"};
inline constexpr SettingDef log_level{.key = "log.level",
    .type = SettingType::text,
    .default_value = "info",
    .description = "Least important lines written: error, warning, info, basic, detail or debug",
    .choices = log_levels};
inline constexpr SettingDef log_dir{.key = "log.dir",
    .type = SettingType::text,
    .default_value = "logs",
    .description = "Directory of the centre's logs (the supervisor's and its services'), relative to the data directory; "
                   "read at each start"};

// Its own, then cm::supervise's, then the log's: every key supervisor.db may hold.
[[nodiscard]] std::span<const SettingDef> all();

} // namespace setting

// A reset of the centre: a new era of the store, and why.
struct CentreReset
{
    std::uint64_t era = 0; // 1, 2...: never reused
    std::int64_t at = 0;   // Unix seconds
    std::string cause;
    bool fall = false;                      // the store fell (a crash, a freeze, its disk): counted by the guard
    bool halted = false;                    // one fall too many: everything stopped, waiting for an administrator
    std::optional<std::int64_t> done_at;    // the centre started again (its ordered start done)
    std::optional<std::int64_t> resumed_at; // halted, then resumed by an administrator
};

class CentreDb;

// What cm::supervise keeps, in memory and written later by the thread of the database.
class ChildrenWrittenLater final : public supervise::ChildStore
{
public:
    explicit ChildrenWrittenLater(CentreDb& db) noexcept : m_db(db) {}
    [[nodiscard]] cm::expected<void, std::string> load(store::Database& from);

    supervise::StoreResult<std::vector<supervise::Profile>> profiles() override { return m_now.profiles(); }
    supervise::StoreResult<std::optional<supervise::Profile>> profile(std::string_view name) override { return m_now.profile(name); }
    supervise::StoreResult<void> put_profile(const supervise::Profile& profile) override;
    supervise::StoreResult<bool> remove_profile(std::string_view name) override;
    supervise::StoreResult<std::vector<supervise::ChildRecord>> children() override { return m_now.children(); }
    supervise::StoreResult<void> put_child(const supervise::ChildRecord& child) override;
    supervise::StoreResult<void> put_child_then(const supervise::ChildRecord& child, std::function<void()> kept) override;
    supervise::StoreResult<void> remove_child(std::uint64_t id) override;
    supervise::StoreResult<std::optional<std::uint16_t>> listen_port() override { return m_now.listen_port(); }
    supervise::StoreResult<void> set_listen_port(std::uint16_t port) override;

private:
    supervise::StoreResult<void> write(std::function<supervise::StoreResult<void>(supervise::ChildStore&)> change, std::function<void()> then = {});

    CentreDb& m_db;
    supervise::MemoryChildStore m_now;
};

class CentreDb
{
public:
    using Written = cm::expected<void, store::Error>;
    // Runs on the thread of the database, more than once when the disk refused it: it keeps nothing from one run to the next.
    using Change = std::function<Written(store::Database&)>;

    CentreDb(const CentreDb&) = delete;
    CentreDb& operator=(const CentreDb&) = delete;
    ~CentreDb(); // stop_writer()

    static constexpr std::string_view file_name = "supervisor.db";
    static constexpr std::uint32_t application_id = 0x434D5355; // "CMSU"

    // Opens <data_dir>/supervisor.db (made if missing, private), migrates it, loads the settings.
    [[nodiscard]] static cm::expected<std::unique_ptr<CentreDb>, std::string> open(
        const std::filesystem::path& data_dir, std::string_view binary_version);

    [[nodiscard]] static store::Schema schema();

    // The database of a service ("login", "store", "social", "web"), read without the supervisor, for the commands that work on it
    // while it is stopped. Nothing when there is no supervisor.db yet: the default place, then. Never made nor migrated here.
    [[nodiscard]] static cm::expected<std::optional<store::Place>, std::string> stored_place(
        const std::filesystem::path& data_dir, std::string_view service);

    [[nodiscard]] store::Database& db() noexcept { return m_db; }
    [[nodiscard]] store::Settings& settings() noexcept { return *m_settings; } // NOLINT(bugprone-unchecked-optional-access): open() loads them
    [[nodiscard]] supervise::ChildStore& children() noexcept { return m_children; }

    // From now on, note() and ask() are written by a thread of their own; before (and in a program without a loop), at once.
    // `executor`: that of the supervisor, where the answers of ask() come. Both must outlive the writer.
    [[nodiscard]] cm::expected<void, std::string> start_writer(const boost::asio::any_io_executor& executor, cm::log::Log& log);
    void stop_writer(); // what waits is written first
    // Nobody waits for it: written as soon as the disk takes it. An error is logged ("cannot record <what>"); it is only returned when
    // it is written at once. `then`: once it is over, on `executor`.
    Written note(std::string what, Change change, std::function<void()> then = {});
    // Someone waits: `done` once it is durable, or why it is not. Refused at once while the disk takes nothing.
    void ask(Change change, std::function<void(Written)> done);

    // cm::supervise's settings, from the stored values.
    [[nodiscard]] cm::expected<supervise::Settings, std::string> supervision() const;

    // The services held stopped by an operator ("login", "store", "social", "web").
    [[nodiscard]] cm::expected<std::set<std::string, std::less<>>, std::string> holds();
    [[nodiscard]] static Change hold(std::vector<std::string> services, bool held);

    // Where a service keeps its database, as supervise::parse_place reads it; a new place, from its next start.
    [[nodiscard]] cm::expected<std::string, std::string> database_of(std::string_view service);
    [[nodiscard]] static Change place_database(std::string service, std::string place);

    // The resets of the centre: the latest ones, oldest first; a new one; its ordered start done; its halt resumed.
    [[nodiscard]] cm::expected<std::vector<CentreReset>, std::string> resets(std::size_t latest);
    [[nodiscard]] static Change add_reset(CentreReset reset);
    [[nodiscard]] static Change reset_done(std::uint64_t era, std::int64_t at);
    [[nodiscard]] static Change reset_resumed(std::uint64_t era, std::int64_t at);

private:
    explicit CentreDb(store::Database db) : m_db(std::move(db)), m_children(*this) {}

    store::Database m_db; // once the writer runs: to read
    std::optional<store::Settings> m_settings;
    ChildrenWrittenLater m_children;
    std::filesystem::path m_file;
    boost::asio::any_io_executor m_executor;
    cm::log::Log* m_log = nullptr;
    std::unique_ptr<store::Writer> m_writer;
};

[[nodiscard]] std::int64_t unix_now();

} // namespace cm::centre
