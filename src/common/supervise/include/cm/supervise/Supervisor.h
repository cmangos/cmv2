// SPDX-License-Identifier: MIT
// Launching and watching processes that outlive their supervisor.
//
// Two users, one library:
//   - the supervisor, at the centre, supervises its services (the store, the login service, the social service): it restarts them itself
//     (Restart::on_failure), with growing delays, and gives up after too many failures. Its role on the local link is
//     `supervisor`; its children are started as `<binary> store --data <dir> --supervised`.
//   - a node, on a game machine, supervises relays and maps: it never restarts them on its own (Restart::never): it
//     reports the end (ProcessStatus crashed or stopped: a confirmed death) and waits for the login service's order. Its role
//     is `node`; its children are started as `<binary> map --data <dir> --node`.
//
//     DatabaseChildStore records{db};                  // tables: supervise_tables() in the program's migrations
//     SupervisorOptions options;
//     options.settings = *make_settings(stored, "the supervisor");
//     options.role = link::PeerRole::supervisor;
//     options.directory = {login, store, social, centre_key};
//     auto supervisor = Supervisor::create(io.get_executor(), records, *KeyPair::generate(), options,
//                                          [](const link::msg::ProcessStatus& status) { ... });
//     supervisor->start();                             // listens on loopback, re-adopts what still runs
//     supervisor->start_child({.id = 1, .profile = "store", .restart = Restart::on_failure});  // idempotent
//     ...
//     supervisor->detach();                            // at exit: the children keep running
//
// What it does, per child:
//   launch      from an allowed profile only (Records.h, Profiles.h), of a kind its role may start, without a shell,
//               in a session of its own, every descriptor closed but stdio; the launch block on its stdin (identity:
//               a one-time token for this supervisor's loopback link, valid process.connect_timeout_ms; directory;
//               the lines of prepare_launch); its stdout and stderr the supervisor's, or a file of its own
//               (output_file). State `launching`.
//   enrolment   the child connects with its own key and the token: the key is pinned to it (ChildAuthority), recorded
//               and reported (ProcessStatus.keys). Then the child reports its states, passed on with pid and memory.
//   record      a store may write later (ChildStore::put_child_then): a launched process waits for its block until it is written that
//               it runs, and that it is ready is not said before its key is written. So one that runs, or that is said to be
//               ready, is found again by the next supervisor, never started twice. `longest_record` at most: beyond, a disk that
//               takes nothing does not keep a service down
//   freeze      no life sign (any frame) for process.freeze_timeout_ms, or not connected within
//               process.connect_timeout_ms of its launch, or not back within process.freeze_timeout_ms after losing
//               its link, or `not_ready` with cause `stuck` (its watchdog) → frozen: stopped (graceful, then
//               killed) and reported; then handled like any failure.
//               These delays run while the supervisor watches (WatchClock.h): the time its own thread was held is not a
//               silence of theirs. A process that lost it meanwhile has the time of an attempt under way, and of the
//               pause after it, on top of the freeze timeout.
//   stop        ordered (stop_child, stop_all): ProcessStop on its link with the grace that is left (at least 1 ms),
//               killed after the grace; never restarted, even across a restart of the supervisor.
//   failure     an end that was not ordered: Restart::never → reported `crashed` and forgotten; Restart::on_failure →
//               restarted after restart.delay_min_ms, doubling up to restart.delay_max_ms; restart.max_failures within
//               restart.window_s → given up (reported, forgotten).
//   memory      sampled every memory.sample_ms; reported at each change of at least 16 MB and 5 %, and once more
//               when it settles after a status sent while it moved (MemoryTracker); an alarm above memory.alert_mb
//               (reported once, and once more when back under).
//   detach      the supervisor stops: links closed with Goodbye(restart), processes left running, records kept.
//   re-adopt    at start, every record whose process still runs (same pid and start-time tag) has its keys pinned
//               again and waits for its child to reconnect; one that ended meanwhile is a failure.
//   port        its children find it again after a restart by the port of their launch block: it is kept in the
//               store, chosen at the first start outside the system's ephemeral ports (process.listen_port = 0), so
//               that no outgoing connection can hold it meanwhile. Taken all the same at a restart (another program
//               bound it): with no child to re-adopt, another one is chosen and kept; with children, the supervisor
//               waits for it, retrying every second without blocking (launches refused `unavailable`, no child frozen
//               for being away), for process.freeze_timeout_ms; then it moves to a new port and the children that
//               could not come back are frozen (killed: the supervisor restarts its services, whose new block names the new
//               port; a node reports them crashed). With a port file (SupervisorOptions::port_file, named in every
//               launch block), the children follow instead: the supervisor writes each port it listens on there, and
//               after a move its children have process.freeze_timeout_ms again, plus a handshake's time (an attempt
//               in flight to the old port), to come back to the new port. A port
//               set in process.listen_port is never replaced: a supervisor with nothing to re-adopt does not start on
//               it while it is taken, and one with children waits.
//
// Every change of a child is reported through the status handler. Not thread safe: one thread runs the executor, and
// every call is made from it.
#pragma once

#include <cm/link/Connection.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>
#include <cm/supervise/ChildAuthority.h>
#include <cm/supervise/LaunchInfo.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Process.h>
#include <cm/supervise/Records.h>
#include <cm/supervise/Settings.h>
#include <cm/supervise/WatchClock.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cm::supervise
{

// Where a supervisor logs when the program gives none: the screen.
[[nodiscard]] cm::log::Log& default_log() noexcept;

// Where the centre's services listen, and the centre's server key: written in every launch block.
struct Directory
{
    Address login;
    Address store;
    Address social;
    link::Fingerprint centre_key;

    bool operator==(const Directory&) const = default;
};

// When a child's memory is worth a new status (the supervisor's samples; public for its tests). A status goes out at
// each change of at least 16 MB and 5 % from the size last reported; and once more when the size settles after a
// status sent while it moved: a size sampled in the middle of a growth (a map loading) is not left standing when the
// growth ends less than 16 MB further.
class MemoryTracker
{
public:
    // A periodic sample: true when a status is worth sending.
    [[nodiscard]] bool sample(std::uint64_t mb) noexcept;
    // A status went out with this size.
    void reported(std::uint64_t mb) noexcept;
    void reset() noexcept { *this = MemoryTracker{}; }

    [[nodiscard]] std::uint64_t last_reported() const noexcept { return m_reported; }

private:
    std::uint64_t m_reported = 0; // in the last status sent
    std::uint64_t m_sampled = 0;  // the last sample
    bool m_moved = false;         // the last sample differed from the one before
    bool m_settling = false;      // the last status was sent while the size moved
};

// What an order asks: a child of an allowed profile, by id.
struct ChildSpec
{
    std::uint64_t id = 0;     // not 0: a process id (the login service's), a service id (the supervisor's)
    std::string profile;      // allowed on this machine (ChildStore::profile)
    std::uint32_t realm = 0;  // a game process's realm (1-255); 0 for a centre service
    Restart restart = Restart::never;
};

// Why an order was not carried out: the CommandAck it is answered with (acknowledge()).
struct OrderError
{
    link::CommandResult result = link::CommandResult::refused;
    link::ProcessOrderCode code = link::ProcessOrderCode::none;
    std::string detail;
};

// The acknowledgement of a ProcessStart (done: value = the pid, 0 while it waits to be restarted) or a ProcessStop.
[[nodiscard]] link::msg::CommandAck acknowledge(std::uint64_t command_id,
                                                const cm::expected<std::uint32_t, OrderError>& outcome);
[[nodiscard]] link::msg::CommandAck acknowledge(std::uint64_t command_id, const cm::expected<void, OrderError>& outcome);

struct SupervisorOptions
{
    Settings settings;
    std::chrono::milliseconds tick{100}; // how often processes and deadlines are checked
    // node: starts game processes (map, relay); supervisor: the centre's services (login, store, social).
    link::PeerRole role = link::PeerRole::node;
    std::string name = "supervisor";   // in Welcome, to the children
    std::string software = "cm"; // in Welcome
    std::string launch_flag;          // after `--data <dir>`; empty: --node for a node, --supervised for the supervisor
    link::Transport transport = link::Transport::automatic; // network: said to the children too, in their block
    Directory directory;              // written in every launch block (set_directory() changes it)
    // Where the port of the local link is written at each listen, and named in every launch block (PortFile.h): the
    // children follow a supervisor that moved. Empty: none (they know the port of their block only). 
    std::filesystem::path port_file;
    // Called before each launch (restarts included): may add lines to the block (LaunchInfo::extra). An error stops
    // the launch (a failure).
    std::function<cm::expected<void, std::string>(const ChildRecord& child, LaunchInfo& block)> prepare_launch;
    // Called before each launch: the file the child's standard output and error go to (LaunchSpec::output: appended,
    // owner only; its directory must exist). None, or an empty path: the supervisor's own output.
    std::function<std::filesystem::path(const ChildRecord& child)> output_file;
    cm::log::Log* log = nullptr; // null: default_log()
    // The ports it should not take for itself; nothing: those of this machine (platform::ephemeral_ports).
    std::optional<platform::PortRange> ephemeral_ports;
    // A child's supervision link opened (on its strand, before any other frame: the place to add handlers, such as
    // the supervisor's LogLines), or closed (`link` null). Each link is told once open, once closed.
    std::function<void(std::uint64_t id, link::Connection* link)> on_link;
};

class Supervisor : public std::enable_shared_from_this<Supervisor>
{
public:
    using Clock = std::chrono::steady_clock;
    using StatusHandler = std::function<void(const link::msg::ProcessStatus&)>;
    static constexpr std::chrono::seconds longest_record{5};

    // `store` must outlive the supervisor. `key`: the key of its local link (the children pin it from their block).
    [[nodiscard]] static std::shared_ptr<Supervisor> create(const boost::asio::any_io_executor& executor,
                                                            ChildStore& store, link::KeyPair key,
                                                            SupervisorOptions options, StatusHandler on_status);

    Supervisor(const Supervisor&) = delete;
    Supervisor& operator=(const Supervisor&) = delete;
    ~Supervisor();

    // Opens the local link on loopback (on the port kept in the store, or a new one, then kept), re-adopts the
    // children of the store, starts watching.
    [[nodiscard]] cm::expected<void, std::string> start();

    // Starts a child. Idempotent: the same id with the same profile and realm (not being stopped) answers its pid (0
    // while it waits to be restarted). Refused: not_allowed (no such profile, or a kind this role does not start),
    // conflict (the id is here with another profile or realm, or is being stopped), unavailable (stopping, full),
    // launch_failed. `stale` (ended): a child that is never restarted ended here under this id, since this supervisor
    // started (its order came late: a process id is never reused).
    [[nodiscard]] cm::expected<std::uint32_t, OrderError> start_child(const ChildSpec& spec);
    // Stops a child: graceful within `grace` (0: process.stop_grace_ms), or kill at once. Unknown id: `stale`.
    [[nodiscard]] cm::expected<void, OrderError> stop_child(std::uint64_t id, link::StopMode mode,
                                                            std::chrono::milliseconds grace = {});
    // A request to a child on its link (the supervisor's log level orders: LogLevelSet, LogLevelQuery); `on_reply` gets the
    // reply, or the error: `closed` when the child has no link now (not connected yet, or ended), `timeout`.
    template <link::Request T>
    void request(std::uint64_t id, const T& message, link::Connection::ReplyHandler<T> on_reply,
                 std::chrono::milliseconds timeout = std::chrono::seconds{3})
    {
        auto const it = m_children.find(id);
        if (it == m_children.end() || !it->second.link)
            return on_reply(cm::unexpected(link::Error{link::Errc::closed, "not linked to its supervisor now"}));
        it->second.link->request(message, std::move(on_reply), timeout);
    }
    // Stops every child (ordered, process.stop_grace_ms); `on_done` once none is left. Orders are refused from then.
    void stop_all(std::function<void()> on_done);
    // The supervisor stops: the children keep running; their records stay for the next start.
    void detach();
    // Where the centre's services are, for the launch blocks written from now on.
    void set_directory(Directory directory);

    // A node's NodeHello: its running game processes.
    [[nodiscard]] std::vector<link::msg::RunningProcess> running() const;
    // Every child's status, as last reported.
    [[nodiscard]] std::vector<link::msg::ProcessStatus> statuses() const;
    [[nodiscard]] std::optional<link::msg::ProcessStatus> status(std::uint64_t id) const;
    // The time its processes are given, on its own clock (WatchClock.h): for the delays of who gives the orders.
    [[nodiscard]] Clock::time_point watch_time() { return m_watch->now(); }
    // The port of its supervision link; 0 while it waits for its port (see the top).
    [[nodiscard]] std::uint16_t port() const noexcept;
    [[nodiscard]] bool listening() const noexcept { return m_listener != nullptr; }
    [[nodiscard]] const link::Fingerprint& fingerprint() const noexcept { return m_key.fingerprint(); }

private:
    enum class StopKind : std::uint8_t
    {
        none,
        ordered, // by an order (or stop_all): never restarted
        frozen,  // by the supervisor: a failure
    };

    struct Child
    {
        ChildRecord record; // what the store keeps
        link::ProcessState state = link::ProcessState::launching;
        link::NotReadyCause cause = link::NotReadyCause::none;
        std::string detail;
        std::int32_t exit_code = 0;
        std::uint64_t memory_mb = 0;
        MemoryTracker memory; // when memory_mb is worth a status
        bool memory_alarm = false;
        bool alive = false;  // a process runs (record.pid)
        bool killed = false; // the supervisor killed it
        StopKind stop = StopKind::none;
        std::shared_ptr<link::Connection> link;
        Clock::time_point heard;        // what the link says it last received, when it was last looked at...
        Clock::time_point silent_since; // ...and since when that is so (watch_time, as the three below)
        std::uint64_t save = 0;                           // the record that is awaited (see the top); 0: none
        std::optional<Clock::time_point> record_deadline; // not awaited longer
        std::shared_ptr<HeldInput> input;                 // given then
        std::optional<link::msg::ProcessStatus> told;     // that it is ready, said meanwhile
        std::optional<Clock::time_point> connect_deadline; // launched, never connected yet
        std::optional<Clock::time_point> silence_deadline; // lost its link: must be back by then
        std::optional<Clock::time_point> kill_at;          // stopping: the end of the grace
        std::optional<Clock::time_point> restart_at;       // failed: relaunched then
        std::deque<Clock::time_point> failures;            // within the restart window
    };

    Supervisor(const boost::asio::any_io_executor& executor, ChildStore& store, link::KeyPair key,
               SupervisorOptions options, StatusHandler on_status);

    [[nodiscard]] bool may_start(link::ProcessKind kind) const noexcept;
    [[nodiscard]] cm::expected<std::shared_ptr<link::Listener>, link::Error> listen_on(std::uint16_t port);
    [[nodiscard]] cm::expected<void, std::string> choose_port();
    [[nodiscard]] bool has_running_children();
    void retry_listen(Clock::time_point now);
    // The port listened on, into the port file (when there is one).
    void publish_port();
    void restore();
    [[nodiscard]] cm::expected<void, std::string> launch(Child& child);
    void on_accept(std::shared_ptr<link::Connection> connection);
    void on_child_status(std::uint64_t id, const link::msg::ProcessStatus& status);
    void on_link_closed(std::uint64_t id, const link::Connection* connection, const link::Error& error);
    void begin_stop(std::uint64_t id, StopKind kind, std::chrono::milliseconds grace, std::string detail);
    void send_stop(Child& child, std::chrono::milliseconds grace);
    void on_exit(std::uint64_t id, std::optional<int> exit_code);
    void fail(std::uint64_t id, const std::string& reason);
    void remove(std::uint64_t id);
    void save(const Child& child);
    void save_first(Child& child); // what the process does next waits for it
    void recorded(std::uint64_t id, std::uint64_t save);
    void report(Child& child);
    [[nodiscard]] Clock::duration silence_of(Child& child, Clock::time_point seen) const;
    [[nodiscard]] link::msg::ProcessStatus status_of(const Child& child) const;
    void arm();
    void tick();
    void sample_memory();

    boost::asio::any_io_executor m_executor;
    ChildStore& m_store;
    link::KeyPair m_key;
    SupervisorOptions m_options;
    cm::log::Log& m_log;
    StatusHandler m_on_status;
    std::shared_ptr<WatchClock> m_watch;
    std::shared_ptr<ChildAuthority> m_authority;
    std::shared_ptr<link::Listener> m_listener;
    link::TlsContext m_tls;
    link::ServerOptions m_server;
    // Waiting for its port (taken at start while children were to be re-adopted): retried every second; in auto mode
    // (process.listen_port = 0), replaced at m_port_deadline.
    std::uint16_t m_wanted_port = 0;
    std::optional<Clock::time_point> m_port_deadline;
    Clock::time_point m_next_listen;
    Clock::time_point m_next_port_log;
    boost::asio::steady_timer m_timer;
    std::map<std::uint64_t, Child> m_children;
    std::deque<std::uint64_t> m_ended; // ids of children never restarted that ended, the latest 4096
    Clock::time_point m_next_sample;
    std::uint64_t m_next_command = 1;
    std::uint64_t m_saves = 0;
    std::function<void()> m_on_idle;
    bool m_started = false;
    bool m_detached = false;
    bool m_stopping_all = false;
};

} // namespace cm::supervise
