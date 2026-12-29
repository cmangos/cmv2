// SPDX-License-Identifier: MIT
// What a service of the centre (login, store, social) needs from its supervisor, in one object: its keys, the directory of the
// centre, its supervision link (states, watchdog, the stop order, the orders to its log), and the signals. The same role runs
// supervised (launched by the supervisor) or alone (by hand, tests).
//
//     auto opened = cm::supervise::ServiceRuntime::open({.kind = cm::link::ProcessKind::store, .data_dir = data_dir,
//         .supervised = supervised, .software = "cm 0.1.0", .log = &log, .outputs = {screen, file}});
//     if (!opened)
//         return log.error("cannot start: {}", opened.error()), 1;  // a bad block, a key that does not match...
//     auto& runtime = **opened;                 // it said `loading` to the supervisor already
//     auto app = App::start({.server_key = runtime.keys().server,                   // listen with it
//                            .login_key = runtime.keys().peer(ProcessKind::login), // pin it (role login)
//                            .port = runtime.own_port(),                           // supervised: the directory's
//                            .watchdog = &runtime.watchdog()});                    // each thread pets a watch
//     if (!app)
//     {
//         runtime.fail(cm::link::NotReadyCause::database, app.error());           // then exit: the supervisor restarts it
//         return 1;
//     }
//     runtime.ready();
//     auto const stop = runtime.wait();         // the supervisor's order, SIGTERM or SIGINT
//     app->stop(/*drain=*/true, stop.grace);    // within the grace it was given
//     return 0;                                 // the runtime says goodbye to the supervisor as it goes
//
// A program that keeps its own handling of the signals sets handle_signals = false (then calls request_stop()).
//
// Supervised: the launch block (LaunchInfo.h) is read from standard input to its end. Besides the usual lines, the supervisor
// writes the centre's own:
//     login_key, store_key, social_key, web_key, relay_key, map_key <fingerprint> the client key of each service
//     database <text>            where its database is: a file, absolute, or the address of one on a server (to_text)
//     log_dir <text>             the directory of its log file
// (the two texts encoded by encode_text, LaunchInfo.h: any path, any password; the block never reaches a command line). A line
// left out: its default.
// The service reads its two private keys from <data>/keys/ (CentreKeys.h: centre.key and its own), checks them against
// `centre_key` and its own `<kind>_key` line, and pins the two other services' keys from their lines. It listens where its own
// line of the directory (`login`, `store`, `social`) says: own_port(). It connects to the supervisor with its client key
// (SupervisedLink), reports `loading` at once, then what the program says, and `stopping` when the stop comes.
//
// Alone: no link, the default storage (<data>/<service>.db, <data>/logs). The keys come from <data>/keys/: its own two are made
// when missing, and the other services' client keys are read from their files when they are there (fingerprints only). The
// directory is the default one (127.0.0.1, ports 3725, 3726, 3727, the centre's key); own_port() is empty: the program's own
// setting applies.
//
// The runtime has one thread of its own (the link, the signals, the watchdog's checks): the program's threads may be stuck, the
// runtime still tells the supervisor. Every member function may be called from any thread.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>
#include <cm/store/Connection.h>
#include <cm/supervise/LaunchInfo.h>
#include <cm/supervise/SupervisedLink.h>
#include <cm/supervise/Supervisor.h>
#include <cm/supervise/Watchdog.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::supervise
{

// The lines the supervisor adds to the launch blocks of its services: the client keys of the three; and, in the login service's
// block while the centre is being reset after a fall of the store, the era of the reset: it then forgets every session and
// account lock at start (the leases of the maps stay).
namespace centre_lines
{
inline constexpr std::string_view login_key = "login_key";
inline constexpr std::string_view store_key = "store_key";
inline constexpr std::string_view social_key = "social_key";
inline constexpr std::string_view relay_key = "relay_key";
inline constexpr std::string_view web_key = "web_key";
inline constexpr std::string_view map_key = "map_key";
inline constexpr std::string_view reset = "centre_reset";
// Where the service keeps its database and its log: Storage.
inline constexpr std::string_view database = "database";
inline constexpr std::string_view log_dir = "log_dir";
} // namespace centre_lines

// The directory of the logs in the data directory, by default.
inline constexpr std::string_view default_log_dir = "logs";

// Where a service keeps its database and its log.
struct Storage
{
    store::Place database;
    std::filesystem::path log_dir;
};

// A place as one text, password included: "/srv/store.db", "mysql://user:password@host:3306/store".
[[nodiscard]] std::string to_text(store::Place const& place);
// The reverse, a relative path read from `data_dir`. An error when it looks like an address and is not a valid one, or is
// empty.
[[nodiscard]] cm::expected<store::Place, std::string> parse_place(std::string_view text, std::filesystem::path const& data_dir);

// The defaults: <data_dir>/<service>.db, <data_dir>/logs.
[[nodiscard]] Storage default_storage(link::ProcessKind kind, const std::filesystem::path& data_dir);
// "store.db" for store...
[[nodiscard]] std::string default_database_name(link::ProcessKind kind);
// The supervisor's lines for a block (paths made absolute from `data_dir`).
[[nodiscard]] std::vector<std::pair<std::string, std::string>> storage_lines(
    const Storage& storage, const std::filesystem::path& data_dir);
// The storage a block gives (a line left out: its default; a relative path read from `data_dir`).
[[nodiscard]] cm::expected<Storage, std::string> storage_of(
    const LaunchInfo& info, link::ProcessKind kind, const std::filesystem::path& data_dir);

// The exit codes a centre service ends with by itself, for its supervisor.
namespace exit_code
{
// The store: its disk refused writes for too long; a fall: the supervisor resets the centre.
inline constexpr int disk_refused = 74;
} // namespace exit_code

// "login_key" for login...; empty for a game kind.
[[nodiscard]] std::string_view key_line(link::ProcessKind kind) noexcept;

// The default directory of a centre run alone: 127.0.0.1:3725 (login), :3726 (store), :3727 (social).
inline constexpr std::uint16_t default_login_port = 3725;
inline constexpr std::uint16_t default_store_port = 3726;
inline constexpr std::uint16_t default_social_port = 3727;

class ServiceRuntime
{
public:
    struct Options
    {
        link::ProcessKind kind = link::ProcessKind::login; // login, store, social, web, relay or map
        std::filesystem::path data_dir;                    // <data>/keys/ is there
        bool supervised = false;                           // started with --supervised: the block is on stdin
        std::string software = "cm";                       // in Hello to the supervisor
        cm::log::Log* log = nullptr;                       // null: default_log()
        std::vector<cm::log::Output> outputs;              // of this log: those whose level the supervisor's orders change
        cm::log::Level log_level = cm::log::Level::info;   // their level without an order
        // SIGINT and SIGTERM end the service like a stop order (with signal_grace). False: the program has its own.
        bool handle_signals = true;
        std::chrono::milliseconds signal_grace{30'000};
        // How often the watchdog is checked (supervised).
        std::chrono::milliseconds watch_period{1'000};
        // Tests: the launch block itself (else standard input), the link's reconnection delays.
        std::optional<std::string> launch_block;
        SupervisedLink::Options link;
    };

    // Who asked the service to stop, and how long it has.
    struct Stop
    {
        enum class Source : std::uint8_t
        {
            supervisor, // the supervisor's order
            signal,     // SIGINT, SIGTERM (Windows: also a closed window)
            program,    // request_stop()
        };
        Source source = Source::program;
        link::StopMode mode = link::StopMode::graceful;
        std::chrono::milliseconds grace{0}; // stop cleanly within it: the supervisor kills after it
    };

    // The keys this service works with.
    struct Keys
    {
        link::KeyPair server; // centre.key: listen with it
        link::KeyPair client; // <kind>.key: connect with it (to the other services, to the supervisor)
        std::map<link::ProcessKind, link::Fingerprint> peers; // the other services' client keys that are known
        std::vector<std::string> notes; // what was made, for the program's log

        // The client key of another service, if known.
        [[nodiscard]] std::optional<link::Fingerprint> peer(link::ProcessKind kind) const;
    };

    // Reads the block (supervised), loads the keys, opens the link to the supervisor and reports `loading`; installs the
    // signal handlers. The error says what is wrong, for the program's log and exit.
    [[nodiscard]] static cm::expected<std::unique_ptr<ServiceRuntime>, std::string> open(Options options);

    ServiceRuntime(const ServiceRuntime&) = delete;
    ServiceRuntime& operator=(const ServiceRuntime&) = delete;
    // Goodbye to the supervisor (the end is not a failure only if a stop was asked), then its thread ends.
    ~ServiceRuntime();

    [[nodiscard]] bool supervised() const noexcept { return m_info.has_value(); }
    [[nodiscard]] link::ProcessKind kind() const noexcept { return m_options.kind; }
    [[nodiscard]] const Keys& keys() const noexcept { return m_keys; }
    // Where each service listens, and the centre's key.
    [[nodiscard]] const Directory& directory() const noexcept { return m_directory; }
    // Supervised: the port of this service's own line of the directory (it listens there). Alone, or web: nothing.
    [[nodiscard]] std::optional<std::uint16_t> own_port() const;
    // Where its database and its log are: the block's (supervised), else the defaults.
    [[nodiscard]] const Storage& storage() const noexcept { return m_storage; }
    // Supervised: the block (its process id, its profile, its extra lines).
    [[nodiscard]] const std::optional<LaunchInfo>& launch_info() const noexcept { return m_info; }

    // The program's working threads take their watches here (Watchdog.h); a stuck one is reported to the supervisor.
    [[nodiscard]] Watchdog& watchdog() noexcept { return *m_watchdog; }

    // The service's state, told to the supervisor (supervised) and kept for the program's status.
    void ready(std::string detail = {});
    void not_ready(link::NotReadyCause cause, std::string detail);
    // Could not start: `not_ready` with the cause; the program then exits (with a failure code).
    void fail(link::NotReadyCause cause, std::string detail);
    [[nodiscard]] link::ProcessState state() const;
    // Whether the supervision link is up (always false alone).
    [[nodiscard]] bool connected() const;
    // Its counters, and whether it is a local socket.
    [[nodiscard]] link::LinkStats link_stats() const;
    // How this service listens and reaches the others.
    [[nodiscard]] link::Transport transport() const;

    // Blocks until a stop is asked, then says `stopping` and returns it. At once if it was asked already.
    [[nodiscard]] Stop wait();
    // The stop, if one was asked (never blocks).
    [[nodiscard]] std::optional<Stop> stop_requested() const;
    // The configured level of its log changed (a setting).
    void set_log_level(cm::log::Level level);
    // The outputs of its log whose level the orders change, when they are known after open() only (its file is in storage()).
    void set_log_outputs(std::vector<cm::log::Output> outputs);
    // The program stops by itself (its own reasons): wait() returns.
    void request_stop(std::chrono::milliseconds grace = std::chrono::seconds{30});

private:
    explicit ServiceRuntime(Options options);
    [[nodiscard]] cm::expected<void, std::string> init();
    void on_stop(Stop stop);
    void set(link::ProcessState state, link::NotReadyCause cause, std::string detail);

    struct Impl;
    Options m_options;
    cm::log::Log& m_log;
    std::optional<LaunchInfo> m_info;
    Keys m_keys;
    Directory m_directory;
    Storage m_storage;
    std::shared_ptr<Watchdog> m_watchdog;
    std::unique_ptr<Impl> m_impl;
};

} // namespace cm::supervise
