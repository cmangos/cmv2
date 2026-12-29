// SPDX-License-Identifier: MIT
#include <cm/supervise/Supervisor.h>

#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/PortFile.h>
#include <cm/supervise/Process.h>
#include <cm/supervise/SupervisedLink.h>

#include <boost/asio/ip/address.hpp>
#include <boost/asio/post.hpp>

#include <algorithm>
#include <format>
#include <random>
#include <system_error>
#include <utility>

namespace cm::supervise
{

namespace asio = boost::asio;
using link::ProcessState;
using std::chrono::milliseconds;
using Level = cm::log::Level;

namespace
{

constexpr std::string_view loopback = "127.0.0.1";

std::string clip(const std::string& text)
{
    return link::sanitize_text(text, link::limits::text);
}

std::string describe_exit(std::optional<int> exit_code, bool killed)
{
    if (!exit_code)
        return "ended (exit status unknown: a re-adopted process)";
    if (*exit_code >= 0)
        return std::format("exited with code {}", *exit_code);
    if (killed)
        return "killed by its supervisor";
    if (*exit_code < -255) // a code of Windows
        return std::format("crashed with code 0x{:08X}", static_cast<std::uint32_t>(*exit_code));
    return std::format("killed by signal {}", -*exit_code);
}

// Where a supervisor picks its port when none is set or kept: outside the ports the system hands out by itself (to
// outgoing connections, to a listen on port 0), so that no other program holds it by chance while the supervisor
// restarts. From 10000 up (below: the well-known services), drawn at random so that two supervisors of a machine
// rarely try the same one; `count` of them at most.
std::vector<std::uint16_t> port_candidates(platform::PortRange range, std::size_t count)
{
    std::vector<std::pair<std::uint32_t, std::uint32_t>> spans;
    auto add = [&](std::uint32_t first, std::uint32_t last) {
        if (first <= last)
            spans.emplace_back(first, last);
    };
    add(10'000, range.first > 0 ? range.first - 1U : 0U);
    add(std::max<std::uint32_t>(10'000, range.last + 1U), 65'535);
    if (spans.empty())
        add(1'024, range.first > 0 ? range.first - 1U : 0U);
    std::uint32_t total = 0;
    for (auto const& [first, last] : spans)
        total += last - first + 1;
    std::vector<std::uint16_t> out;
    if (total == 0)
        return out;
    std::mt19937 random{std::random_device{}()};
    std::uniform_int_distribution<std::uint32_t> pick{0, total - 1};
    for (std::size_t i = 0; i < count; ++i)
    {
        auto at = pick(random);
        for (auto const& [first, last] : spans)
        {
            if (at <= last - first)
            {
                out.push_back(static_cast<std::uint16_t>(first + at));
                break;
            }
            at -= last - first + 1;
        }
    }
    return out;
}

OrderError refusal(link::ProcessOrderCode code, std::string detail)
{
    return OrderError{link::CommandResult::refused, code, std::move(detail)};
}

std::string child_name(const ChildRecord& record)
{
    if (record.realm != 0)
        return std::format("{} {} ({} for realm {})", link::to_string(record.kind), record.id, record.profile,
                           record.realm);
    return std::format("{} {} ({})", link::to_string(record.kind), record.id, record.profile);
}

} // namespace

bool MemoryTracker::sample(std::uint64_t mb) noexcept
{
    m_moved = mb != m_sampled;
    m_sampled = mb;
    // 16 MB and 5 % away from what was last reported: a status every few samples at most while a process loads.
    auto const delta = mb > m_reported ? mb - m_reported : m_reported - mb;
    if (delta >= 16 && delta * 20 >= m_reported)
        return true;
    // The last status went out while the size moved, and it has stopped elsewhere: the size it settled at.
    if (m_settling && !m_moved && mb != m_reported)
        return true;
    if (!m_moved)
        m_settling = false;
    return false;
}

void MemoryTracker::reported(std::uint64_t mb) noexcept
{
    m_settling = m_moved || mb != m_sampled;
    m_reported = mb;
}

cm::log::Log& default_log() noexcept
{
    static cm::log::Log log;
    [[maybe_unused]] static auto const screen = log.add_screen({});
    return log;
}

link::msg::CommandAck acknowledge(std::uint64_t command_id, const cm::expected<std::uint32_t, OrderError>& outcome)
{
    if (outcome)
        return link::msg::CommandAck{command_id, link::CommandResult::done, 0, *outcome, {}};
    return link::msg::CommandAck{command_id, outcome.error().result, static_cast<std::uint16_t>(outcome.error().code),
                                 0, link::sanitize_text(outcome.error().detail, link::limits::text)};
}

link::msg::CommandAck acknowledge(std::uint64_t command_id, const cm::expected<void, OrderError>& outcome)
{
    if (outcome)
        return link::msg::CommandAck{command_id, link::CommandResult::done, 0, 0, {}};
    return link::msg::CommandAck{command_id, outcome.error().result, static_cast<std::uint16_t>(outcome.error().code),
                                 0, link::sanitize_text(outcome.error().detail, link::limits::text)};
}

std::shared_ptr<Supervisor> Supervisor::create(const asio::any_io_executor& executor, ChildStore& store,
                                               link::KeyPair key, SupervisorOptions options, StatusHandler on_status)
{
    return std::shared_ptr<Supervisor>(
        new Supervisor(executor, store, std::move(key), std::move(options), std::move(on_status)));
}

Supervisor::Supervisor(const asio::any_io_executor& executor, ChildStore& store, link::KeyPair key,
                       SupervisorOptions options, StatusHandler on_status)
    : m_executor(executor), m_store(store), m_key(std::move(key)), m_options(std::move(options)),
      m_log(m_options.log != nullptr ? *m_options.log : default_log()), m_on_status(std::move(on_status)),
      m_watch(std::make_shared<WatchClock>(3 * m_options.tick + milliseconds{50})),
      // A launched process has its token as long as it has to connect.
      m_authority(std::make_shared<ChildAuthority>(m_log, [watch = m_watch] { return watch->now(); })), m_timer(executor)
{
    if (m_options.launch_flag.empty())
        m_options.launch_flag = m_options.role == link::PeerRole::supervisor ? "--supervised" : "--node";
    if (!m_options.ephemeral_ports)
        m_options.ephemeral_ports = platform::ephemeral_ports();
}

Supervisor::~Supervisor()
{
    if (m_listener)
        m_listener->stop();
}

bool Supervisor::may_start(link::ProcessKind kind) const noexcept
{
    return m_options.role == link::PeerRole::supervisor ? link::is_centre_kind(kind) : link::is_game_kind(kind);
}

// ---- Start, re-adoption ----

cm::expected<void, std::string> Supervisor::start()
{
    if (m_started)
        return cm::unexpected(std::string{"already started"});
    auto tls = link::make_tls_context(m_key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    m_tls = std::move(*tls);
    auto const kept = m_store.listen_port();
    if (!kept)
        return cm::unexpected("store: " + kept.error().message);

    auto const& settings = m_options.settings;
    m_server.transport = m_options.transport;
    m_server.name = m_options.name;
    m_server.role = m_options.role;
    m_server.software = m_options.software;
    m_server.timing.heartbeat_interval = settings.heartbeat;
    // A child silent for freeze_timeout is frozen: tick() sees it through last_received() and sends the stop order
    // while the link is still up. The link itself gives up two heartbeats later.
    auto const beats = (settings.freeze_timeout + settings.heartbeat - milliseconds{1}) / settings.heartbeat;
    m_server.timing.missed_heartbeats = static_cast<std::uint32_t>(std::max<std::int64_t>(2, beats) + 2);
    m_server.admission.per_second = 0; // loopback, our own children only: no admission limit

    // The port: the one set, else the one kept, else a new one (see the top of Supervisor.h).
    auto const fixed = settings.listen_port;
    auto const wanted = fixed != 0 ? fixed : kept->value_or(0);
    auto const now = Clock::now();
    if (wanted != 0)
    {
        auto listened = listen_on(wanted);
        if (listened)
            m_listener = std::move(*listened);
        else if (has_running_children())
        {
            // Its children know this port only: wait for it (retry_listen), without blocking the thread.
            m_wanted_port = wanted;
            if (fixed == 0)
                m_port_deadline = now + settings.freeze_timeout;
            m_next_listen = now + milliseconds{1'000};
            m_next_port_log = now + settings.freeze_timeout / 3;
            m_log.error("supervision link: {} (another program holds it); the running processes know this port "
                        "only: retrying every second{}",
                        listened.error().message,
                        fixed == 0 ? std::format(", a new port in {} ms", settings.freeze_timeout.count())
                                   : std::string{" (process.listen_port)"});
        }
        else if (fixed != 0)
            return cm::unexpected(listened.error().message + " (process.listen_port)");
        else
            m_log.warning("supervision link: {} (another program holds it); nothing runs that needs it: a new port "
                          "is chosen", listened.error().message);
    }
    auto const ephemeral = m_options.ephemeral_ports.value_or(platform::PortRange{});
    if (m_listener && fixed == 0 && ephemeral.contains(port()) && !port_candidates(ephemeral, 1).empty() && !has_running_children())
    {
        // Kept before the port was chosen outside the ephemeral ones: moved while no process needs it.
        m_log.info("supervision link: port {} is among the system's ephemeral ports: a new one is chosen", port());
        m_listener->stop();
        m_listener.reset();
    }
    if (!m_listener && m_wanted_port == 0)
        if (auto chosen = choose_port(); !chosen)
            return cm::unexpected(chosen.error());
    if (m_listener && port() != kept->value_or(0))
        if (auto saved = m_store.set_listen_port(port()); !saved)
            return cm::unexpected("store: " + saved.error().message);
    m_started = true;
    if (m_listener)
    {
        m_log.info("supervision link listening on {}:{}", loopback, port());
        publish_port();
    }
    restore();
    m_next_sample = Clock::now();
    arm();
    return {};
}

cm::expected<std::shared_ptr<link::Listener>, link::Error> Supervisor::listen_on(std::uint16_t port)
{
    std::weak_ptr<Supervisor> weak = weak_from_this();
    asio::ip::tcp::endpoint const endpoint{asio::ip::make_address(loopback), port};
    return link::Listener::listen(m_executor, m_tls, endpoint, m_authority, m_server,
                                  [weak](std::shared_ptr<link::Connection> connection) {
                                      if (auto self = weak.lock())
                                          self->on_accept(std::move(connection));
                                      else
                                          connection->close();
                                  });
}

cm::expected<void, std::string> Supervisor::choose_port()
{
    auto const range = m_options.ephemeral_ports.value_or(platform::PortRange{});
    for (auto const candidate : port_candidates(range, 64))
        if (auto listened = listen_on(candidate))
        {
            m_listener = std::move(*listened);
            return {};
        }
    // Nothing free outside the ephemeral ports (or none there): the system's choice, with a warning.
    auto listened = listen_on(0);
    if (!listened)
        return cm::unexpected(listened.error().message);
    m_listener = std::move(*listened);
    m_log.warning("supervision link: no free port outside the system's ephemeral ports ({}-{}): port {} may be "
                  "taken by another program while this supervisor restarts (set process.listen_port)",
                  range.first, range.last, port());
    return {};
}

bool Supervisor::has_running_children()
{
    auto const records = m_store.children();
    if (!records)
        return true; // unknown: as if there were (waiting for a port is the careful choice)
    return std::ranges::any_of(*records, [](const ChildRecord& record) {
        return record.pid != 0 &&
               platform::check_process(record.pid, record.process_tag).liveness == platform::Liveness::running;
    });
}

void Supervisor::retry_listen(Clock::time_point now)
{
    if (m_listener || m_wanted_port == 0 || now < m_next_listen)
        return;
    m_next_listen = now + milliseconds{1'000};
    auto const& settings = m_options.settings;
    if (auto listened = listen_on(m_wanted_port))
    {
        m_listener = std::move(*listened);
        m_wanted_port = 0;
        m_port_deadline.reset();
        m_log.info("supervision link listening on {}:{} (the port is free again)", loopback, port());
        publish_port();
        // The processes waiting for it come back from now on: their time to do so starts now.
        for (auto& [id, child] : m_children)
            if (child.alive && !child.link && child.silence_deadline)
                child.silence_deadline = watch_time() + settings.freeze_timeout;
        return;
    }
    if (m_port_deadline && now >= *m_port_deadline)
    {
        auto const old = m_wanted_port;
        m_wanted_port = 0;
        if (auto chosen = choose_port(); !chosen)
        {
            m_wanted_port = old;
            m_port_deadline = now + settings.freeze_timeout;
            m_log.error("supervision link: cannot listen on a new port either: {}", chosen.error());
            return;
        }
        m_port_deadline.reset();
        if (auto saved = m_store.set_listen_port(port()); !saved)
            m_log.error("store: cannot keep port {}: {}", port(), saved.error().message);
        publish_port();
        auto const follow = !m_options.port_file.empty();
        // An attempt in flight to the old port (to the program that holds it) may last a whole handshake before the
        // process reads the port file again.
        auto const window = settings.freeze_timeout + m_server.timing.handshake_timeout;
        if (follow)
            m_log.error("supervision link: port {} still taken after {} ms: listening on {}:{} from now on, written "
                        "in {}; the processes have {} ms to follow it",
                        old, settings.freeze_timeout.count(), loopback, port(), cm::paths::to_utf8(m_options.port_file),
                        window.count());
        else
            m_log.error("supervision link: port {} still taken after {} ms: listening on {}:{} from now on; the "
                        "processes that knew the old port cannot come back and are stopped",
                        old, settings.freeze_timeout.count(), loopback, port());
        for (auto& [id, child] : m_children)
            if (child.alive && !child.link && child.stop == StopKind::none)
                // Following the port file: their time to come back starts now. Else frozen in this tick: stopped
                // (killed), then handled as a failure.
                child.silence_deadline = follow ? watch_time() + window : watch_time();
        return;
    }
    if (now >= m_next_port_log)
    {
        m_next_port_log = now + settings.freeze_timeout / 3;
        m_log.error("supervision link: port {} still taken; retrying every second", m_wanted_port);
    }
}

void Supervisor::publish_port()
{
    if (m_options.port_file.empty() || !m_listener)
        return;
    if (auto written = write_port_file(m_options.port_file, port()); !written)
        m_log.error("supervision link: the port file: {}", written.error());
}

void Supervisor::restore()
{
    auto records = m_store.children();
    if (!records)
    {
        m_log.error("store: cannot read the processes to re-adopt: {}", records.error().message);
        return;
    }
    auto const now = watch_time();
    for (auto const& record : *records)
    {
        auto const id = record.id;
        Child fresh;
        fresh.record = record;
        auto& child = m_children.insert_or_assign(id, std::move(fresh)).first->second;
        if (record.pid == 0 && record.stop_ordered)
        {
            remove(id);
            continue;
        }
        if (record.pid == 0)
        {
            // It was waiting to be restarted when the supervisor went.
            fail(id, "was not running when its supervisor went");
            continue;
        }
        auto const check = platform::check_process(record.pid, record.process_tag);
        if (check.liveness != platform::Liveness::running)
        {
            child.record.pid = 0;
            child.record.keys.clear();
            if (record.stop_ordered)
            {
                // Its end was ordered: it is not brought back.
                child.state = ProcessState::stopped;
                child.detail = "ended as ordered, while its supervisor was away";
                m_log.info("{}: {}", child_name(record), child.detail);
                report(child);
                remove(id);
                continue;
            }
            fail(id, "ended while its supervisor was away (" + describe_exit(check.exit_code, false) + ")");
            continue;
        }
        child.alive = true;
        for (auto const& key : record.keys)
            m_authority->pin(key.key, id, key.kind);
        if (record.stop_ordered)
        {
            // Its stop was ordered before the supervisor went: it ends now (by message if it reconnects, else killed).
            child.stop = StopKind::ordered;
            child.state = ProcessState::stopping;
            child.detail = "re-adopted while stopping";
            child.kill_at = now + m_options.settings.stop_grace;
            report(child);
            continue;
        }
        child.state = ProcessState::launching;
        child.detail = "re-adopted: waiting for it to reconnect";
        child.silence_deadline = now + m_options.settings.freeze_timeout;
        m_log.info("{}: pid {} still runs, re-adopting it", child_name(record), record.pid);
        report(child);
    }
}

// ---- Orders ----

cm::expected<std::uint32_t, OrderError> Supervisor::start_child(const ChildSpec& spec)
{
    using Code = link::ProcessOrderCode;
    if (!m_started || m_detached || m_stopping_all)
        return cm::unexpected(refusal(Code::unavailable, "the supervisor is stopping"));
    if (spec.id == 0)
        return cm::unexpected(refusal(Code::conflict, "process id 0 is not valid"));
    if (!m_listener)
        return cm::unexpected(refusal(Code::unavailable,
                                      std::format("the supervision link waits for its port {}, held by another "
                                                  "program: try again later", m_wanted_port)));
    if (spec.restart == Restart::never && std::ranges::find(m_ended, spec.id) != m_ended.end())
        return cm::unexpected(OrderError{link::CommandResult::stale, Code::ended,
                                         std::format("process {} ended here: a process id is never reused", spec.id)});
    if (auto const it = m_children.find(spec.id); it != m_children.end())
    {
        auto const& child = it->second;
        if (child.record.profile == spec.profile && child.record.realm == spec.realm && child.stop == StopKind::none)
            return child.alive ? child.record.pid : 0; // already there: the order is repeated after a reconnection
        return cm::unexpected(refusal(Code::conflict, std::format("{} already exists here{}", child_name(child.record),
                                                                  child.stop != StopKind::none ? ", stopping" : "")));
    }
    if (m_children.size() >= link::limits::processes)
        return cm::unexpected(refusal(Code::unavailable, "too many processes here"));
    auto const found = m_store.profile(spec.profile);
    if (!found)
        return cm::unexpected(refusal(Code::launch_failed, "store: " + found.error().message));
    auto const& profile = *found;
    if (!profile)
        return cm::unexpected(refusal(Code::not_allowed, "profile \"" + spec.profile + "\" is not allowed here"));
    auto const kind = profile->kind;
    if (!may_start(kind))
        return cm::unexpected(refusal(Code::not_allowed, std::format("profile \"{}\" starts a {}: not for a {}",
                                                                     spec.profile, link::to_string(kind),
                                                                     link::to_string(m_options.role))));
    bool const one_realm = m_options.role != link::PeerRole::supervisor;
    if (one_realm != (spec.realm != 0) || spec.realm > link::limits::max_realm_id)
        return cm::unexpected(refusal(Code::conflict, one_realm
                                                          ? "a game process serves one realm (1 to 255)"
                                                          : "a centre service has no realm"));

    Child fresh;
    fresh.record.id = spec.id;
    fresh.record.kind = kind;
    fresh.record.profile = spec.profile;
    fresh.record.realm = spec.realm;
    fresh.record.restart = spec.restart;
    auto& child = m_children.insert_or_assign(spec.id, std::move(fresh)).first->second;
    auto launched = launch(child);
    if (!launched)
    {
        m_log.error("{}: {}", child_name(child.record), launched.error());
        child.state = ProcessState::crashed;
        child.detail = clip("cannot launch: " + launched.error());
        report(child);
        remove(spec.id);
        return cm::unexpected(refusal(Code::launch_failed, launched.error()));
    }
    report(child);
    return child.record.pid;
}

cm::expected<void, OrderError> Supervisor::stop_child(std::uint64_t id, link::StopMode mode, milliseconds grace)
{
    auto const it = m_children.find(id);
    if (it == m_children.end())
        return cm::unexpected(OrderError{link::CommandResult::stale, link::ProcessOrderCode::unknown_process,
                                         std::format("no process {} here", id)});
    if (mode == link::StopMode::kill)
    {
        begin_stop(id, StopKind::ordered, milliseconds{0}, "stop ordered (kill)");
        if (auto const again = m_children.find(id); again != m_children.end() && again->second.alive)
        {
            platform::kill_process(again->second.record.pid);
            again->second.killed = true;
            again->second.kill_at.reset();
        }
        return {};
    }
    begin_stop(id, StopKind::ordered, grace.count() > 0 ? grace : m_options.settings.stop_grace, "stop ordered");
    return {};
}

void Supervisor::stop_all(std::function<void()> on_done)
{
    m_stopping_all = true;
    m_on_idle = std::move(on_done);
    std::vector<std::uint64_t> ids;
    ids.reserve(m_children.size());
    for (auto const& [id, child] : m_children)
        ids.push_back(id);
    for (auto const id : ids)
        begin_stop(id, StopKind::ordered, m_options.settings.stop_grace, "every process is stopped");
    if (m_children.empty() && m_on_idle)
        asio::post(m_executor, std::exchange(m_on_idle, nullptr));
}

void Supervisor::detach()
{
    if (m_detached)
        return;
    m_detached = true;
    m_timer.cancel();
    if (m_listener)
        m_listener->stop();
    for (auto& [id, child] : m_children)
        if (child.link)
            child.link->goodbye(link::GoodbyeReason::restart, "supervisor restarting");
    if (!m_children.empty())
        m_log.info("{} process(es) left running, to be re-adopted at the next start", m_children.size());
    m_children.clear();
}

void Supervisor::set_directory(Directory directory)
{
    m_options.directory = std::move(directory);
}

// ---- Launch ----

cm::expected<void, std::string> Supervisor::launch(Child& child)
{
    auto const id = child.record.id;
    auto const found = m_store.profile(child.record.profile);
    if (!found)
        return cm::unexpected("store: " + found.error().message);
    auto const& profile = *found;
    if (!profile)
        return cm::unexpected("profile \"" + child.record.profile + "\" is no longer allowed here");
    auto const& allowed = *profile;
    if (allowed.kind != child.record.kind)
        return cm::unexpected("profile \"" + child.record.profile + "\" now starts another kind of process");
    std::error_code error;
    if (!platform::is_program(allowed.binary))
        return cm::unexpected(cm::paths::to_utf8(allowed.binary) + " is not a program");
    if (!std::filesystem::is_directory(allowed.data_dir, error))
        return cm::unexpected(cm::paths::to_utf8(allowed.data_dir) + " is not a directory");

    if (!m_listener)
        return cm::unexpected(std::string{"the supervision link is not listening (its port is held by another program)"});
    auto const& settings = m_options.settings;
    auto token = m_authority->invite(id, child.record.kind, settings.connect_timeout);
    if (!token)
        return cm::unexpected("token: " + token.error().message);
    LaunchInfo info;
    info.process_id = id;
    info.realm = child.record.realm;
    info.profile = child.record.profile;
    link::Invitation invitation;
    invitation.host = std::string{loopback};
    invitation.port = port();
    invitation.token = std::move(*token);
    invitation.server_key = m_key.fingerprint();
    info.identities.push_back({child.record.kind, std::move(invitation)});
    info.login = m_options.directory.login;
    info.store = m_options.directory.store;
    info.social = m_options.directory.social;
    info.centre_key = m_options.directory.centre_key;
    if (!m_options.port_file.empty())
        info.extra.emplace_back(std::string{port_file_key}, encode_text(cm::paths::to_utf8(m_options.port_file)));
    if (m_options.transport != link::Transport::automatic)
        info.extra.emplace_back(std::string{transport_key}, std::string{link::to_string(m_options.transport)});
    if (m_options.prepare_launch)
        if (auto prepared = m_options.prepare_launch(child.record, info); !prepared)
        {
            m_authority->forget(id);
            return cm::unexpected("launch block: " + prepared.error());
        }
    auto text = info.to_string();
    if (!text)
    {
        m_authority->forget(id);
        return cm::unexpected("launch block: " + text.error());
    }

    LaunchSpec spec;
    spec.program = allowed.binary;
    spec.arguments = {std::string{link::to_string(child.record.kind)}, "--data", cm::paths::to_utf8(allowed.data_dir), m_options.launch_flag};
    spec.working_dir = allowed.data_dir;
    spec.input = std::move(*text);
    spec.hold_input = true;
    if (m_options.output_file)
        spec.output = m_options.output_file(child.record);
    auto const launched = cm::supervise::launch(spec);
    if (!launched)
    {
        m_authority->forget(id);
        return cm::unexpected(launched.error());
    }

    auto const now = watch_time();
    child.record.pid = launched->pid;
    child.record.process_tag = launched->tag;
    child.record.keys.clear();
    child.record.stop_ordered = false;
    child.alive = true;
    child.killed = false;
    child.stop = StopKind::none;
    child.state = ProcessState::launching;
    child.cause = link::NotReadyCause::none;
    child.detail = "launched";
    child.exit_code = 0;
    child.memory_mb = 0;
    child.memory.reset();
    child.memory_alarm = false;
    child.connect_deadline = now + settings.connect_timeout;
    child.silence_deadline.reset();
    child.kill_at.reset();
    child.restart_at.reset();
    child.input = launched->input;
    child.told.reset();
    save_first(child);
    m_log.info("{}: launched {}, pid {}", child_name(child.record), cm::paths::to_utf8(allowed.binary), launched->pid);
    return {};
}

// ---- The local link ----

// NOLINTNEXTLINE(performance-unnecessary-value-param): kept beyond the call
void Supervisor::on_accept(std::shared_ptr<link::Connection> connection)
{
    auto const id = connection->peer().id;
    auto const kind = link::process_kind(connection->peer().role);
    auto const it = m_children.find(id);
    if (m_detached || !kind || it == m_children.end() || !it->second.alive)
    {
        connection->close();
        return;
    }
    auto& child = it->second;
    auto const key = connection->peer().key;
    auto entry = std::ranges::find(child.record.keys, *kind, &ChildKey::kind);
    if (entry == child.record.keys.end() || entry->key != key)
    {
        if (entry == child.record.keys.end())
            child.record.keys.push_back({*kind, key});
        else
            entry->key = key;
        save_first(child);
    }
    if (*kind != child.record.kind)
    {
        // Another identity of the process: its key is known now; the supervision link is the first identity's.
        m_log.info("{}: {} identity enrolled, key {}", child_name(child.record), link::to_string(*kind),
                   key.to_string());
        connection->close();
        report(child);
        return;
    }
    if (child.link && child.link != connection)
        child.link->close(); // a stale link: its close is ignored below (not the current one)
    child.link = connection;
    child.heard = {};
    child.connect_deadline.reset();
    child.silence_deadline.reset();

    std::weak_ptr<Supervisor> weak = weak_from_this();
    connection->on<link::msg::ProcessStatus>([weak, id](link::msg::ProcessStatus const& status) {
        if (auto self = weak.lock())
            self->on_child_status(id, status);
    });
    connection->on<link::msg::CommandAck>([weak, id](link::msg::CommandAck ack) {
        if (auto self = weak.lock(); self && ack.result != link::CommandResult::done)
            self->m_log.warning("process {}: command {} not done: {}", id, ack.command_id, ack.detail);
    });
    auto const* raw = connection.get();
    connection->on_close([weak, id, raw](const link::Error& error) {
        if (auto self = weak.lock())
            self->on_link_closed(id, raw, error);
    });

    if (m_options.on_link)
        m_options.on_link(id, connection.get());
    m_log.info("{}: connected, key {}", child_name(child.record), key.to_string());
    if (child.stop != StopKind::none)
    {
        auto const left = child.kill_at ? std::chrono::duration_cast<milliseconds>(*child.kill_at - watch_time())
                                        : m_options.settings.stop_grace;
        send_stop(child, std::max(left, milliseconds{0}));
    }
    else if (child.state == ProcessState::launching)
    {
        child.state = ProcessState::loading;
        child.detail = "connected to its supervisor";
    }
    report(child);
}

void Supervisor::on_child_status(std::uint64_t id, const link::msg::ProcessStatus& status)
{
    auto const it = m_children.find(id);
    if (it == m_children.end() || !it->second.alive || it->second.stop != StopKind::none)
        return;
    switch (status.state)
    {
    case ProcessState::loading:
    case ProcessState::ready:
    case ProcessState::not_ready:
    case ProcessState::stopping: break;
    default: return; // launching, stopped, crashed: the supervisor's to say
    }
    auto& child = it->second;
    // Only that it is ready waits: why it cannot start is told at once, it may end before the disk takes anything.
    child.told.reset();
    if (child.save != 0 && status.state == ProcessState::ready)
    {
        child.told = status;
        return;
    }
    child.state = status.state;
    child.cause = status.state == ProcessState::not_ready ? status.cause : link::NotReadyCause::none;
    child.detail = clip(status.detail);
    m_log.info("{}: {}{}{}", child_name(child.record), link::to_string(status.state),
               child.detail.empty() ? "" : ": ", child.detail);
    if (child.cause == link::NotReadyCause::stuck)
    {
        // Its watchdog saw a working thread stop: frozen, like a silent process.
        begin_stop(id, StopKind::frozen, m_options.settings.stop_grace, "frozen: " + child.detail);
        return;
    }
    report(child);
}

void Supervisor::on_link_closed(std::uint64_t id, const link::Connection* connection, const link::Error& error)
{
    auto const it = m_children.find(id);
    if (it == m_children.end() || it->second.link.get() != connection)
        return;
    auto& child = it->second;
    child.link.reset();
    if (m_options.on_link)
        m_options.on_link(id, nullptr);
    if (!child.alive || child.stop != StopKind::none || m_detached)
        return;
    if (error.code == link::Errc::timeout)
    {
        begin_stop(id, StopKind::frozen, m_options.settings.stop_grace,
                   std::format("frozen: silent for {} ms", m_options.settings.freeze_timeout.count()));
        return;
    }
    child.silence_deadline = watch_time() + m_options.settings.freeze_timeout;
    // It left because nobody answered: it may wait for an answer to an attempt made meanwhile, then pause before the next one.
    if (auto const held = m_watch->held_until(); held && Clock::now() - *held < m_options.settings.freeze_timeout)
        *child.silence_deadline += m_server.timing.handshake_timeout + SupervisedLink::Options{}.max_delay;
    child.detail = clip("lost its link to its supervisor (" + error.message + "): waiting for it to reconnect");
    m_log.warning("{}: {}", child_name(child.record), child.detail);
    report(child);
}

// ---- Stops, exits, restarts ----

// NOLINTNEXTLINE(performance-unnecessary-value-param): kept beyond the call
void Supervisor::begin_stop(std::uint64_t id, StopKind kind, milliseconds grace, std::string detail)
{
    auto const it = m_children.find(id);
    if (it == m_children.end())
        return;
    auto& child = it->second;
    if (child.stop == StopKind::ordered && kind == StopKind::frozen)
        return; // an ordered stop stays one
    auto const already = child.stop != StopKind::none && child.kill_at;
    child.stop = kind;
    child.detail = clip(detail);
    if (kind == StopKind::ordered && !child.record.stop_ordered)
    {
        child.record.stop_ordered = true;
        save(child);
    }
    child.restart_at.reset();
    child.connect_deadline.reset();
    child.silence_deadline.reset();
    child.input.reset(); // it did not begin: it ends
    if (!child.alive)
    {
        // Nothing runs (it was waiting to be restarted): stopped at once.
        child.state = ProcessState::stopped;
        m_log.info("{}: stopped ({})", child_name(child.record), child.detail);
        report(child);
        remove(id);
        return;
    }
    child.state = ProcessState::stopping;
    // A second order shortens the grace, never extends it.
    auto const deadline = watch_time() + grace;
    if (!already || deadline < *child.kill_at)
        child.kill_at = deadline;
    auto const left = std::chrono::duration_cast<milliseconds>(*child.kill_at - watch_time());
    m_log.info("{}: stopping, {} ms of grace ({})", child_name(child.record), left.count(), child.detail);
    if (child.link)
        send_stop(child, std::max(left, milliseconds{0}));
    report(child);
}

void Supervisor::send_stop(Child& child, milliseconds grace)
{
    link::msg::ProcessStop order;
    order.command_id = m_next_command++;
    order.process_id = child.record.id;
    order.mode = link::StopMode::graceful;
    // The time left, at least 1 ms: 0 would mean "the receiver's default".
    order.grace_ms = static_cast<std::uint32_t>(std::clamp<std::int64_t>(grace.count(), 1, UINT32_MAX));
    (void)child.link->notify(order);
}

void Supervisor::on_exit(std::uint64_t id, std::optional<int> exit_code)
{
    auto const it = m_children.find(id);
    if (it == m_children.end())
        return;
    auto& child = it->second;
    child.alive = false;
    child.exit_code = exit_code.value_or(0);
    auto const what = describe_exit(exit_code, child.killed);
    if (child.link)
    {
        child.link->close();
        child.link.reset();
        if (m_options.on_link)
            m_options.on_link(id, nullptr);
    }
    m_authority->forget(id); // its keys die with it
    child.save = 0;
    child.record_deadline.reset();
    child.input.reset();
    child.told.reset();
    child.record.pid = 0;
    child.record.process_tag = 0;
    child.record.keys.clear();
    child.kill_at.reset();
    child.connect_deadline.reset();
    child.silence_deadline.reset();
    child.memory_mb = 0;
    child.memory.reset();
    child.memory_alarm = false;

    if (child.stop == StopKind::ordered)
    {
        child.state = ProcessState::stopped;
        child.detail = what;
        m_log.info("{}: stopped, {}", child_name(child.record), what);
        report(child);
        remove(id);
        return;
    }
    fail(id, child.stop == StopKind::frozen ? child.detail + "; " + what : what);
}

void Supervisor::fail(std::uint64_t id, const std::string& reason)
{
    auto const it = m_children.find(id);
    if (it == m_children.end())
        return;
    auto& child = it->second;
    auto const& settings = m_options.settings;
    auto const now = Clock::now();
    child.state = ProcessState::crashed;
    child.cause = link::NotReadyCause::none;
    child.stop = StopKind::none;
    if (child.record.restart == Restart::never)
    {
        // A confirmed death: reported, and forgotten. Whoever ordered it decides what comes next.
        child.detail = clip(reason);
        m_log.warning("{}: {}", child_name(child.record), child.detail);
        report(child);
        remove(id);
        return;
    }
    child.failures.push_back(now);
    while (!child.failures.empty() && child.failures.front() + settings.restart_window < now)
        child.failures.pop_front();
    auto const count = static_cast<std::uint32_t>(child.failures.size());
    if (count >= settings.restart_max_failures)
    {
        child.detail = clip(std::format("{}; gave up after {} failures within {} s", reason, count,
                                        settings.restart_window.count()));
        m_log.error("{}: {}", child_name(child.record), child.detail);
        report(child);
        remove(id);
        return;
    }
    auto const delay = backoff(settings.restart_delay_min, settings.restart_delay_max, count - 1);
    child.restart_at = now + delay;
    child.detail = clip(std::format("{}; restart in {} ms (failure {} of {})", reason, delay.count(), count,
                                    settings.restart_max_failures));
    m_log.warning("{}: {}", child_name(child.record), child.detail);
    save(child);
    report(child);
}

void Supervisor::remove(std::uint64_t id)
{
    if (auto const it = m_children.find(id); it != m_children.end() && it->second.record.restart == Restart::never)
    {
        m_ended.push_back(id);
        if (m_ended.size() > 4096)
            m_ended.pop_front();
    }
    m_children.erase(id);
    m_authority->forget(id);
    if (auto removed = m_store.remove_child(id); !removed)
        m_log.error("store: cannot forget process {}: {}", id, removed.error().message);
    if (m_stopping_all && m_children.empty() && m_on_idle)
        asio::post(m_executor, std::exchange(m_on_idle, nullptr));
}

void Supervisor::save(const Child& child)
{
    if (auto saved = m_store.put_child(child.record); !saved)
        m_log.error("store: cannot save process {}: {}", child.record.id, saved.error().message);
}

void Supervisor::save_first(Child& child)
{
    auto const id = child.record.id;
    auto const number = ++m_saves;
    child.save = number;
    child.record_deadline = Clock::now() + longest_record;
    std::weak_ptr<Supervisor> weak = weak_from_this();
    if (auto saved = m_store.put_child_then(child.record, [weak, id, number] {
            if (auto self = weak.lock(); self && !self->m_detached)
                self->recorded(id, number);
        });
        !saved)
        m_log.error("store: cannot save process {}: {}", id, saved.error().message);
}

void Supervisor::recorded(std::uint64_t id, std::uint64_t save)
{
    auto const it = m_children.find(id);
    if (it == m_children.end() || it->second.save != save)
        return; // a later one is awaited, or it has ended
    auto& child = it->second;
    child.save = 0;
    child.record_deadline.reset();
    if (auto const input = std::exchange(child.input, nullptr))
        if (auto const given = input->give(); !given)
            m_log.error("{}: it does not read its launch block: {}", child_name(child.record), given.error()); // never connected: killed
    if (auto const told = std::exchange(child.told, std::nullopt))
        on_child_status(id, *told);
}

// ---- Watching ----

void Supervisor::arm()
{
    if (m_detached)
        return;
    m_timer.expires_after(m_options.tick);
    std::weak_ptr<Supervisor> weak = weak_from_this();
    m_timer.async_wait([weak](const boost::system::error_code& error) {
        if (error)
            return;
        if (auto self = weak.lock(); self && !self->m_detached)
        {
            self->tick();
            self->arm();
        }
    });
}

void Supervisor::tick()
{
    auto const now = Clock::now();
    auto const seen = watch_time();
    auto const& settings = m_options.settings;
    retry_listen(now);
    std::vector<std::uint64_t> ids;
    ids.reserve(m_children.size());
    for (auto const& [id, child] : m_children)
        ids.push_back(id);

    for (auto const id : ids)
    {
        auto const it = m_children.find(id);
        if (it == m_children.end())
            continue;
        auto& child = it->second;
        if (!child.alive)
        {
            if (child.restart_at && now >= *child.restart_at && m_listener)
            {
                child.restart_at.reset();
                if (auto launched = launch(child); !launched)
                    fail(id, "cannot launch: " + launched.error());
                else
                    report(child);
            }
            continue;
        }
        auto const check = platform::check_process(child.record.pid, child.record.process_tag);
        if (check.liveness != platform::Liveness::running)
        {
            on_exit(id, check.exit_code);
            continue;
        }
        if (child.record_deadline && now >= *child.record_deadline)
        {
            m_log.warning("{}: the disk has not taken for {} s that it runs: it goes on all the same", child_name(child.record), longest_record.count());
            recorded(id, child.save);
            continue;
        }
        if (child.kill_at && seen >= *child.kill_at)
        {
            m_log.warning("{}: no clean stop within the grace, killing pid {}", child_name(child.record),
                          child.record.pid);
            platform::kill_process(child.record.pid);
            child.killed = true;
            child.kill_at.reset();
            continue;
        }
        if (child.stop == StopKind::none && child.link && silence_of(child, seen) > settings.freeze_timeout)
        {
            // Silent but still linked: the stop order can reach it (a process that is only slow stops cleanly).
            begin_stop(id, StopKind::frozen, settings.stop_grace,
                       std::format("frozen: silent for {} ms", settings.freeze_timeout.count()));
            continue;
        }
        if (child.stop != StopKind::none || child.link)
            continue;
        if (!m_listener)
            continue; // the supervisor waits for its port: being away is not the child's fault
        if (child.connect_deadline && seen >= *child.connect_deadline)
            begin_stop(id, StopKind::frozen, settings.stop_grace,
                       std::format("frozen: not connected {} ms after its launch", settings.connect_timeout.count()));
        else if (child.silence_deadline && seen >= *child.silence_deadline)
            begin_stop(id, StopKind::frozen, settings.stop_grace,
                       std::format("frozen: not back on its link within {} ms", settings.freeze_timeout.count()));
    }
    if (now >= m_next_sample)
    {
        m_next_sample = now + settings.memory_sample;
        sample_memory();
    }
}

Supervisor::Clock::duration Supervisor::silence_of(Child& child, Clock::time_point seen) const
{
    if (auto const heard = child.link->last_received(); heard != child.heard)
    {
        child.heard = heard;
        child.silent_since = seen - std::min<Clock::duration>(Clock::now() - heard, m_options.tick);
    }
    return seen - child.silent_since;
}

void Supervisor::sample_memory()
{
    auto const threshold = m_options.settings.memory_alert_mb;
    for (auto& [id, child] : m_children)
    {
        if (!child.alive)
            continue;
        auto const used = platform::memory_use(child.record.pid);
        if (!used)
        {
            m_log.debug("{}: memory not sampled (pid {} unreadable)", child_name(child.record), child.record.pid);
            continue;
        }
        child.memory_mb = platform::to_mb(*used);
        auto const worth = child.memory.sample(child.memory_mb);
        m_log.debug("{}: {} MB (last reported {} MB)", child_name(child.record), child.memory_mb,
                    child.memory.last_reported());
        if (threshold != 0 && child.memory_mb > threshold && !child.memory_alarm)
        {
            child.memory_alarm = true;
            child.detail = std::format("memory alarm: {} MB, above memory.alert_mb = {}", child.memory_mb,
                                       threshold);
            m_log.warning("{}: {}", child_name(child.record), child.detail);
            report(child);
        }
        else if (child.memory_alarm && (threshold == 0 || child.memory_mb <= threshold))
        {
            child.memory_alarm = false;
            child.detail = std::format("memory back to {} MB, under memory.alert_mb = {}", child.memory_mb, threshold);
            m_log.info("{}: {}", child_name(child.record), child.detail);
            report(child);
        }
        else if (worth)
        {
            // Without this, the size a process had at its last change of state (ready, right after loading) would
            // be shown for ever.
            report(child);
        }
    }
}

// ---- Views ----

void Supervisor::report(Child& child)
{
    // Its size now, not at the last sample: a process says it is ready right after loading, often before any sample.
    if (child.alive)
        if (auto const used = platform::memory_use(child.record.pid))
            child.memory_mb = platform::to_mb(*used);
    child.memory.reported(child.memory_mb);
    m_log.debug("{}: status {}, {} MB, sent", child_name(child.record), link::to_string(child.state), child.memory_mb);
    if (m_on_status)
        m_on_status(status_of(child));
}

link::msg::ProcessStatus Supervisor::status_of(const Child& child) const
{
    link::msg::ProcessStatus status;
    status.process_id = child.record.id;
    status.state = child.state;
    status.cause = child.state == ProcessState::not_ready ? child.cause : link::NotReadyCause::none;
    status.pid = child.alive ? child.record.pid : 0;
    status.exit_code = child.exit_code;
    status.memory_mb = child.memory_mb;
    status.memory_alarm = child.memory_alarm;
    for (auto const& key : child.record.keys)
        if (status.keys.size() < link::limits::identities)
            status.keys.push_back({key.kind, key.key.digest()});
    status.detail = clip(child.detail);
    return status;
}

std::vector<link::msg::RunningProcess> Supervisor::running() const
{
    std::vector<link::msg::RunningProcess> running;
    for (auto const& [id, child] : m_children)
    {
        if (!child.alive || child.record.realm == 0 || running.size() >= link::limits::processes)
            continue;
        link::msg::RunningProcess process{id, child.record.profile, child.record.realm, child.record.pid, {}};
        for (auto const& key : child.record.keys)
            if (process.keys.size() < link::limits::identities)
                process.keys.push_back({key.kind, key.key.digest()});
        running.push_back(std::move(process));
    }
    return running;
}

std::vector<link::msg::ProcessStatus> Supervisor::statuses() const
{
    std::vector<link::msg::ProcessStatus> all;
    all.reserve(m_children.size());
    for (auto const& [id, child] : m_children)
        all.push_back(status_of(child));
    return all;
}

std::optional<link::msg::ProcessStatus> Supervisor::status(std::uint64_t id) const
{
    auto const it = m_children.find(id);
    if (it == m_children.end())
        return std::nullopt;
    return status_of(it->second);
}

std::uint16_t Supervisor::port() const noexcept
{
    return m_listener ? m_listener->local_endpoint().port() : 0;
}

} // namespace cm::supervise
