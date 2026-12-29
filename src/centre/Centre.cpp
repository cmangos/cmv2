// SPDX-License-Identifier: MIT
#include "Centre.h"

#include <cm/paths/Paths.h>
#include <cm/supervise/CentreKeys.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/PortFile.h>
#include <cm/supervise/Profiles.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/post.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace cm::centre
{

namespace asio = boost::asio;
namespace json = boost::json;
using link::ProcessKind;
using link::ProcessState;
using namespace std::chrono_literals;

namespace
{

constexpr auto tick = 250ms;
// After the grace, cm::supervise kills: a little longer to see the end before the next service is told.
constexpr auto kill_margin = 5s;

constexpr std::array<ProcessKind, 6> stop_order{ProcessKind::relay, ProcessKind::map, ProcessKind::social, ProcessKind::login, ProcessKind::store, ProcessKind::web};
// In start_order, the first one the store does not take with it.
constexpr std::size_t first_beside_the_game = 3;
static_assert(!is_reset_with_the_store(start_order[first_beside_the_game]) && is_reset_with_the_store(start_order[first_beside_the_game - 1]));

std::string_view name_of(ProcessKind kind) noexcept
{
    return link::to_string(kind);
}

// The relay writes nothing, the map only through the store.
bool has_a_database(ProcessKind kind) noexcept
{
    return kind != ProcessKind::relay && kind != ProcessKind::map;
}

std::int64_t to_unix(std::chrono::system_clock::time_point at)
{
    return std::chrono::duration_cast<std::chrono::seconds>(at.time_since_epoch()).count();
}

} // namespace

admin::Service service_of(ProcessKind kind) noexcept
{
    switch (kind)
    {
    case ProcessKind::login: return admin::Service::login;
    case ProcessKind::store: return admin::Service::store;
    case ProcessKind::social: return admin::Service::social;
    case ProcessKind::web: return admin::Service::web;
    case ProcessKind::relay: return admin::Service::relay;
    case ProcessKind::map: return admin::Service::map;
    }
    return admin::Service::supervisor;
}

Centre::Centre(const asio::any_io_executor& executor, CentreDb& db, CentreOptions options)
    : m_executor(executor), m_db(db), m_options(std::move(options)),
      m_log(m_options.log != nullptr ? *m_options.log : supervise::default_log()),
      m_log_orders(supervise::LogOrders::create(executor, m_log, m_options.outputs, m_options.log_level)), m_timer(executor)
{
    for (auto const kind : start_order)
        m_services[index_of(kind)].kind = kind;
}

cm::expected<std::shared_ptr<Centre>, std::string> Centre::create(const asio::any_io_executor& executor,
                                                                   CentreDb& db, CentreOptions options)
{
    std::shared_ptr<Centre> centre{new Centre(executor, db, std::move(options))};
    auto supervision = db.supervision();
    if (!supervision)
        return cm::unexpected(supervision.error());
    centre->m_supervision = *supervision;
    auto const& settings = db.settings();
    centre->m_start_wait = std::chrono::seconds{settings.integer(setting::start_wait)};
    centre->m_stop_grace = std::chrono::seconds{settings.integer(setting::stop_grace)};
    if (auto loaded = centre->load_keys(); !loaded)
        return cm::unexpected(loaded.error());
    auto const host = settings.text(setting::directory_host);
    auto const port = [&](const store::SettingDef& def) {
        return supervise::Address{host, static_cast<std::uint16_t>(settings.integer(def))};
    };
    centre->m_directory.login = port(setting::login_port);
    centre->m_directory.store = port(setting::store_port);
    centre->m_directory.social = port(setting::social_port);
    if (!supervise::parse_address(supervise::to_string(centre->m_directory.login)))
        return cm::unexpected(std::format("setting directory.host: '{}' is not a host name or address", host));
    auto const holds = db.holds();
    if (!holds)
        return cm::unexpected("supervisor.db: " + holds.error());
    for (auto& service : centre->m_services)
        service.held = holds->contains(name_of(service.kind));
    if (auto loaded = centre->load_falls(); !loaded)
        return cm::unexpected("supervisor.db: " + loaded.error());
    return centre;
}

cm::expected<void, std::string> Centre::load_falls()
{
    auto const resets = m_db.resets(history_size);
    if (!resets)
        return cm::unexpected(resets.error());
    if (resets->empty())
        return {};
    for (auto const& reset : *resets)
        m_guard_from = std::max(m_guard_from, reset.resumed_at.value_or(0));
    auto const& last = resets->back();
    m_era = last.era;
    m_last = Fall{last.era, last.at, last.cause, last.fall};
    if (last.halted && !last.resumed_at)
        m_halted = true;
    else if (!last.done_at)
        m_redo = last.era; // the supervisor ended in the middle of a reset: it is begun again
    for (auto const& reset : *resets)
        if (reset.fall)
            m_falls.push_back(Fall{reset.era, reset.at, reset.cause, true});
    prune_falls(unix_now());
    return {};
}

cm::expected<void, std::string> Centre::load_keys()
{
    auto const& dir = m_options.data_dir;
    if (auto made = supervise::make_keys_dir(dir); !made)
        return cm::unexpected(made.error());
    auto load = [&](supervise::CentreKey which) -> cm::expected<link::KeyPair, std::string> {
        auto const file = supervise::key_path(dir, which);
        auto key = supervise::load_key(file, true);
        if (!key)
            return cm::unexpected(key.error());
        if (key->created)
            m_log.info("key made: {} ({})", cm::paths::to_utf8(file), key->key.fingerprint().to_string());
        return std::move(key->key);
    };
    auto centre = load(supervise::CentreKey::centre);
    if (!centre)
        return cm::unexpected(centre.error());
    m_directory.centre_key = centre->fingerprint();
    auto own = load(supervise::CentreKey::supervisor);
    if (!own)
        return cm::unexpected(own.error());
    m_own_key = std::move(*own);
    for (auto const kind : start_order)
    {
        auto const which = supervise::client_key_of(kind);
        if (!which)
            continue; // not one of the centre: there is none here
        auto key = load(*which);
        if (!key)
            return cm::unexpected(key.error());
        m_client_keys[index_of(kind)] = key->fingerprint();
    }
    return {};
}

cm::expected<void, std::string> Centre::set_profiles()
{
    // At each start: the program may have moved since the last one.
    for (auto const& service : m_services)
    {
        auto const profile = supervise::make_profile(name_of(service.kind), service.kind, m_options.program, m_options.data_dir);
        if (!profile)
            return cm::unexpected(profile.error());
        if (auto const saved = m_db.children().put_profile(*profile); !saved)
            return cm::unexpected("supervisor.db: " + saved.error().message);
    }
    return {};
}

cm::expected<void, std::string> Centre::start()
{
    if (auto const set = set_profiles(); !set)
        return set;
    supervise::SupervisorOptions options;
    options.settings = m_supervision;
    options.role = link::PeerRole::supervisor;
    options.name = "supervisor";
    options.software = m_options.software;
    options.directory = m_directory;
    options.transport = link::parse_transport(m_db.settings().text(setting::transport)).value_or(link::Transport::automatic);
    // Its services follow it if it has to move to another port.
    options.port_file = m_options.data_dir / supervise::default_port_file;
    // What a service writes outside its log (a crash, a start that fails early): beside the logs.
    options.output_file = [dir = log_dir()](const supervise::ChildRecord& child) {
        return dir / (std::string{name_of(child.kind)} + ".out");
    };
    options.log = &m_log;
    std::weak_ptr<Centre> weak = weak_from_this();
    options.on_link = [weak](std::uint64_t id, link::Connection* link) {
        if (auto self = weak.lock())
            self->on_service_link(id, link);
    };
    // The supervisor's own lines, from its log (no link): followed like the others.
    m_followers.linked(0, "supervisor", [weak](const link::msg::LogFollow& order, supervise::LogFollowers::Answer const& answer) {
        auto const self = weak.lock();
        if (!self)
            return answer(cm::unexpected(std::string{"the supervisor is stopping"}));
        if (!order.follow)
        {
            self->m_log_orders->unfollow();
            return answer(self->m_log_orders->state());
        }
        auto const level = supervise::log_level(order.level).value_or(cm::log::Level::info);
        answer(self->m_log_orders->follow(level, [weak](link::msg::LogLines&& lines) {
            auto const centre = weak.lock();
            if (!centre)
                return supervise::Sent::gone;
            centre->m_followers.lines(0, lines); // on this executor: the orders' batches are sent from it
            return supervise::Sent::ok;
        }));
    });
    options.prepare_launch = [weak](const supervise::ChildRecord& child, supervise::LaunchInfo& block) {
        if (auto self = weak.lock())
            return self->prepare_launch(child, block);
        return cm::expected<void, std::string>{cm::unexpected(std::string{"the supervisor is stopping"})};
    };
    m_supervisor = supervise::Supervisor::create(m_executor, m_db.children(), m_own_key, std::move(options),
                                                 [weak](const link::msg::ProcessStatus& status) {
                                                     if (auto self = weak.lock())
                                                         self->on_status(status);
                                                 });
    if (auto started = m_supervisor->start(); !started)
        return cm::unexpected("supervision link: " + started.error());
    // Held, and still there or to be started again: the last supervisor went between the two parts of the order.
    for (auto const& held : m_services)
        if (held.held && running(held.kind))
            static_cast<void>(m_supervisor->stop_child(service_id(held.kind), link::StopMode::graceful, m_stop_grace));
    if (m_halted)
    {
        m_start_next = first_beside_the_game;
        m_log.error("the centre is halted: the store fell {} times within {} s (era {}); every service but the map, the relay and the web page stays "
                    "stopped until `cm service resume`",
                    max_store_falls, store_fall_window.count(), m_era);
    }
    else
        for (auto const& service : m_services)
            if (service.held)
                m_log.info("{} is held stopped (cm service start {})", name_of(service.kind),
                           name_of(service.kind));
    arm(tick);
    if (m_halted)
        return {};
    if (m_redo && running(ProcessKind::store) && running(ProcessKind::login) && running(ProcessKind::social))
    {
        // Every service runs again (re-adopted): the reset had come that far, or the store was never stopped.
        note("the end of the reset", CentreDb::reset_done(*m_redo, unix_now()));
        m_redo.reset();
        m_login_reset.reset();
        advance_start();
    }
    else if (m_redo)
    {
        m_log.warning("the reset of era {} was not finished: it is begun again", *m_redo);
        begin_reset(*m_redo);
    }
    else if (!running(ProcessKind::store) && !service(ProcessKind::store).held)
        new_era("the store starts"); // a new era: the login service and the social service, if they run, stop first
    else
        advance_start();
    return {};
}

cm::expected<void, std::string> Centre::prepare_launch(const supervise::ChildRecord& child,
                                                       supervise::LaunchInfo& block)
{
    if (!link::is_centre_kind(child.kind))
        return cm::unexpected(std::string{"not a service of the centre"});
    // The centre's own lines: the client keys of its services.
    for (auto const kind : start_order)
        block.extra.emplace_back(std::string{supervise::key_line(kind)}, m_client_keys[index_of(kind)].to_string());
    if (child.kind == ProcessKind::login && m_login_reset)
        block.extra.emplace_back(std::string{supervise::centre_lines::reset}, std::to_string(*m_login_reset));
    auto const storage = has_a_database(child.kind) ? storage_of_service(child.kind)
                                                    : cm::expected<supervise::Storage, std::string>{supervise::Storage{.database = {}, .log_dir = log_dir()}};
    if (!storage)
        return cm::unexpected(storage.error());
    for (auto& line : supervise::storage_lines(*storage, m_options.data_dir))
        if (has_a_database(child.kind) || line.first == supervise::centre_lines::log_dir)
            block.extra.push_back(std::move(line));
    return {};
}

std::filesystem::path Centre::log_dir() const
{
    return (m_options.data_dir / cm::paths::from_utf8(m_db.settings().text(setting::log_dir))).lexically_normal();
}

cm::expected<supervise::Storage, std::string> Centre::storage_of_service(ProcessKind kind) const
{
    auto const stored = m_db.database_of(name_of(kind));
    if (!stored)
        return cm::unexpected("supervisor.db: " + stored.error());
    auto place = supervise::parse_place(*stored, m_options.data_dir);
    if (!place)
        return cm::unexpected(std::format("supervisor.db: the database of the {} service: {}", name_of(kind), place.error()));
    return supervise::Storage{.database = std::move(*place), .log_dir = log_dir()};
}

Centre::Service& Centre::service(ProcessKind kind)
{
    return m_services[index_of(kind)];
}

const Centre::Service& Centre::service(ProcessKind kind) const
{
    return m_services[index_of(kind)];
}

bool Centre::running(ProcessKind kind) const
{
    return m_supervisor && m_supervisor->status(service_id(kind)).has_value();
}

void Centre::on_status(const link::msg::ProcessStatus& status)
{
    if (status.process_id == 0 || status.process_id > m_services.size())
        return;
    auto& s = m_services[status.process_id - 1];
    auto const kind = s.kind;
    auto const changed = !s.last || s.last->state != status.state;
    if (changed)
        s.since = std::chrono::system_clock::now();
    if (status.state == ProcessState::crashed)
        ++s.failures;
    if (changed && (status.state == ProcessState::launching || status.state == ProcessState::stopped ||
                    status.state == ProcessState::crashed))
    {
        // A start right after an end is a restart (cm::supervise's after a failure, or `service restart`).
        if (status.state == ProcessState::launching && !s.history.empty() &&
            s.history.back().state != ProcessState::launching)
            ++s.restarts;
        s.history.push_back({s.since, status.state, status.state == ProcessState::launching ? status.pid
                                                    : s.last                                  ? s.last->pid
                                                                                              : 0,
                             status.exit_code, status.detail});
        while (s.history.size() > history_size)
            s.history.pop_front();
    }
    s.last = status;
    std::weak_ptr<Centre> weak = weak_from_this();
    // A fall of the store (a crash, or a freeze that ended in one) resets the whole centre.
    if (changed && kind == ProcessKind::store && status.state == ProcessState::crashed && !s.held && !m_shutdown &&
        !m_detached)
        asio::post(m_executor, [weak, cause = status.exit_code == supervise::exit_code::disk_refused
                                                  ? std::format("its disk refused writes too long (exit code {}): {}",
                                                                supervise::exit_code::disk_refused, status.detail)
                                                  : status.detail] {
            if (auto self = weak.lock())
                self->store_fell(cause);
        });
    // The login service forgot its sessions (its block's reset line): its next starts are plain ones.
    if (kind == ProcessKind::login && status.state == ProcessState::ready && m_login_reset)
    {
        m_log.debug("the login service is ready after the reset of era {}: its sessions and account locks are forgotten",
                   *m_login_reset);
        m_login_reset.reset();
    }
    // cm::supervise forgets a child after it reports its end: look once it is done.
    asio::post(m_executor, [weak, kind] {
        if (auto self = weak.lock())
            self->after_status(kind);
    });
}

void Centre::after_status(ProcessKind kind)
{
    if (m_detached)
        return;
    auto& s = service(kind);
    if (!running(kind) && s.last)
    {
        if (s.last->state == ProcessState::crashed && !s.held && !m_shutdown && !s.given_up &&
            kind != ProcessKind::store)
        {
            s.given_up = true;
            m_log.error("{}: given up after too many failures; `cm service start {}` tries again", name_of(kind),
                        name_of(kind));
        }
        else if (s.last->state == ProcessState::stopped && s.restart_after && !m_shutdown)
        {
            s.restart_after = false;
            if (auto launched = launch(s); !launched)
                m_log.error("{}: cannot start it again: {}", name_of(kind), launched.error());
        }
    }
    advance_start();
    advance_reset();
    advance_shutdown();
    tell_manager();
}

cm::expected<std::uint32_t, std::string> Centre::launch(Service& s)
{
    supervise::ChildSpec spec;
    spec.id = service_id(s.kind);
    spec.profile = std::string{name_of(s.kind)};
    spec.restart = supervise::Restart::on_failure;
    auto const started = m_supervisor->start_child(spec);
    if (!started)
    {
        s.refusal = started.error().detail;
        return cm::unexpected(s.refusal);
    }
    s.refusal.clear();
    s.given_up = false;
    return *started;
}

bool Centre::settled(const Service& s) const
{
    if (s.held || !running(s.kind))
        return true;
    auto const status = m_supervisor->status(service_id(s.kind));
    if (!status)
        return true;
    switch (status->state)
    {
    case ProcessState::ready:
    case ProcessState::not_ready:
    case ProcessState::crashed:
    case ProcessState::stopped: return true;
    default: return false;
    }
}

std::chrono::steady_clock::time_point Centre::watch_time() const
{
    return m_supervisor ? m_supervisor->watch_time() : std::chrono::steady_clock::now();
}

void Centre::advance_start()
{
    if (m_detached || m_shutdown)
        return;
    auto const now = watch_time();
    while (m_start_next < start_order.size())
    {
        auto& s = service(start_order[m_start_next]);
        if (!m_start_deadline)
        {
            if (!s.held && !running(s.kind) && !m_supervisor->listening())
                return; // it waits for its port (cm::supervise): started once it listens
            if (!s.held && !running(s.kind))
            {
                if (auto launched = launch(s); !launched)
                {
                    m_log.error("{}: cannot start: {}", name_of(s.kind), launched.error());
                    ++m_start_next;
                    continue;
                }
            }
            m_start_deadline = now + m_start_wait;
        }
        if (!settled(s) && now < *m_start_deadline)
            return;
        if (!settled(s))
            m_log.warning("{} not ready after {} s: starting the next service", name_of(s.kind),
                          m_start_wait.count());
        ++m_start_next;
        m_start_deadline.reset();
        if (m_start_next == start_order.size())
            m_log.debug("start sequence done");
    }
}

json::object Centre::shutdown(std::function<void()> done)
{
    json::object reply{{"pid", static_cast<std::int64_t>(supervise::platform::own_pid())},
                       {"grace_s", static_cast<std::int64_t>(m_stop_grace.count())},
                       {"deadline_s", static_cast<std::int64_t>(
                                          (m_stop_grace + kill_margin).count() * std::ssize(stop_order) + 10)}};
    json::array order;
    for (auto const kind : stop_order)
        order.emplace_back(name_of(kind));
    reply["order"] = std::move(order);
    if (m_shutdown)
    {
        reply["already"] = true;
        return reply;
    }
    m_shutdown = Shutdown{};
    m_shutdown->done = std::move(done);
    m_reset.reset(); // a reset in progress ends here
    m_start_next = start_order.size(); // nothing more is started
    m_log.info("ordered stop: relay, map, social, login, store, web, each with {} s to drain and end; then the supervisor",
               m_stop_grace.count());
    if (m_options.notify != nullptr)
        m_options.notify->stopping("stopping the services: relay, map, social, login, store, web");
    std::weak_ptr<Centre> weak = weak_from_this();
    asio::post(m_executor, [weak] {
        if (auto self = weak.lock())
            self->advance_shutdown();
    });
    return reply;
}

void Centre::advance_shutdown()
{
    if (!m_shutdown || m_detached)
        return;
    auto& shutdown = *m_shutdown;
    auto const now = watch_time();
    while (shutdown.next < stop_order.size())
    {
        auto const kind = stop_order[shutdown.next];
        auto& s = service(kind);
        s.restart_after = false;
        if (!shutdown.deadline)
        {
            if (running(kind))
            {
                auto const stopped = m_supervisor->stop_child(service_id(kind), link::StopMode::graceful,
                                                               m_stop_grace);
                if (!stopped)
                    m_log.warning("{}: {}", name_of(kind), stopped.error().detail);
            }
            shutdown.deadline = now + m_stop_grace + kill_margin;
        }
        if (running(kind) && now < *shutdown.deadline)
            return;
        if (running(kind))
            m_log.error("{} still there {} s after its stop order: going on", name_of(kind),
                        (m_stop_grace + kill_margin).count());
        ++shutdown.next;
        shutdown.deadline.reset();
    }
    auto const took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - shutdown.started);
    m_log.info("every service stopped in {} ms: the supervisor ends", took.count());
    auto done = std::exchange(shutdown.done, nullptr);
    detach();
    if (done)
        asio::post(m_executor, std::move(done));
}

void Centre::hurry()
{
    if (!m_supervisor || m_detached)
        return;
    m_log.warning("no time left for an ordered stop: every service is told to stop now");
    for (auto const kind : stop_order)
        if (running(kind))
            (void)m_supervisor->stop_child(service_id(kind), link::StopMode::graceful, m_stop_grace);
}

void Centre::detach()
{
    if (m_detached)
        return;
    m_detached = true;
    m_log_orders->stop();
    m_timer.cancel();
    if (m_supervisor)
        m_supervisor->detach();
}

void Centre::arm(std::chrono::milliseconds delay)
{
    if (m_detached)
        return;
    m_timer.expires_after(delay);
    std::weak_ptr<Centre> weak = weak_from_this();
    m_timer.async_wait([weak](const boost::system::error_code& error) {
        if (error)
            return;
        if (auto self = weak.lock(); self && !self->m_detached)
        {
            self->advance_start();
            self->advance_reset();
            self->advance_shutdown();
            self->arm(tick);
        }
    });
}

void Centre::tell_manager() const
{
    if (m_options.notify == nullptr || !m_options.notify->active() || m_shutdown)
        return;
    std::string text = m_halted  ? std::string{"HALTED (the store fell too often: cm service resume): "}
                       : m_reset ? std::format("resetting (era {}): ", m_reset->era)
                                 : std::string{};
    for (auto const kind : start_order)
    {
        auto const& s = service(kind);
        auto const state = s.held ? std::string_view{"held"}
                           : s.given_up ? std::string_view{"given up"}
                           : s.last     ? link::to_string(s.last->state)
                                        : std::string_view{"not started"};
        text += std::format("{}{} {}", text.empty() || text.ends_with(": ") ? "" : ", ", name_of(kind), state);
    }
    m_options.notify->status(text);
}

// ---- The service domain ----

json::object Centre::describe(const Service& s) const
{
    auto const current = m_supervisor ? m_supervisor->status(service_id(s.kind)) : std::nullopt;
    std::string_view state = "not_started";
    if (current)
        state = link::to_string(current->state);
    else if (s.held)
        state = "held";
    else if (s.given_up)
        state = "given_up";
    else if (s.last)
        state = link::to_string(s.last->state);
    json::object out{{"service", name_of(s.kind)},
                     {"state", state},
                     {"pid", static_cast<std::int64_t>(current ? current->pid : 0)},
                     {"memory_mb", static_cast<std::int64_t>(current ? current->memory_mb : 0)},
                     {"failures", static_cast<std::int64_t>(s.failures)},
                     {"held", s.held},
                     {"given_up", s.given_up},
                     {"changed_at", to_unix(s.since)}};
    if (!s.link.empty())
        out["link"] = s.link;
    auto const& detail = current ? current->detail : s.last ? s.last->detail : s.refusal;
    if (!detail.empty())
        out["detail"] = detail;
    if (current && current->memory_alarm)
        out["memory_alarm"] = true;
    out["restarts"] = static_cast<std::int64_t>(s.restarts);
    json::array history;
    for (auto const& event : s.history)
    {
        json::object entry{{"at", to_unix(event.at)},
                           {"event", event.state == ProcessState::launching ? "started" : link::to_string(event.state)},
                           {"pid", static_cast<std::int64_t>(event.pid)}};
        if (event.state != ProcessState::launching)
            entry["exit_code"] = event.exit_code;
        if (!event.detail.empty())
            entry["detail"] = event.detail;
        history.push_back(std::move(entry));
    }
    out["history"] = std::move(history);
    return out;
}

admin::Result Centre::list() const
{
    json::array out;
    for (auto const kind : start_order)
        out.push_back(describe(service(kind)));
    return json::value(json::object{{"services", std::move(out)}});
}

namespace
{

std::optional<admin::ApiError> busy(bool shutdown, bool resetting, bool halted, bool starts)
{
    if (shutdown)
        return admin::make_error(admin::code::unavailable, "the centre is stopping");
    if (resetting)
        return admin::make_error(admin::code::unavailable,
                                 "the centre is being reset (the store fell): try again in a few seconds");
    if (halted && starts)
        return admin::make_error(admin::code::conflict,
                                 "the centre is halted (the store fell too often): cm service resume");
    return std::nullopt;
}

admin::ApiError not_written(store::Error const& error)
{
    return admin::make_error(error.kind == store::ErrorKind::busy ? admin::code::unavailable : admin::code::internal, "supervisor.db: " + error.message);
}

} // namespace

// Written first, on the thread of the database: a service that would come back at the next start, or not, against the order given,
// is not touched. Meanwhile the supervisor goes on; what the order finds then may have changed.
void Centre::set_held(std::vector<ProcessKind> kinds, bool held, CentreDb::Change change, Answer answer, std::function<admin::Result()> then)
{
    m_db.ask(std::move(change), [weak = weak_from_this(), kinds = std::move(kinds), held, answer = std::move(answer), then = std::move(then)](
                                    CentreDb::Written const& written) {
        auto const self = weak.lock();
        if (!self)
            return answer(cm::unexpected(admin::make_error(admin::code::unavailable, "the centre is stopping")));
        if (!written)
            return answer(cm::unexpected(not_written(written.error())));
        for (auto const kind : kinds)
            self->service(kind).held = held;
        answer(then());
    });
}

void Centre::start_service(ProcessKind kind, Answer answer)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted && is_reset_with_the_store(kind), true))
        return answer(cm::unexpected(*refused));
    if (!service(kind).held)
        return answer(start_now(kind));
    set_held({kind}, false, CentreDb::hold({std::string{name_of(kind)}}, false), std::move(answer), [this, kind] { return start_now(kind); });
}

void Centre::stop_service(ProcessKind kind, Answer answer)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted, false))
        return answer(cm::unexpected(*refused));
    if (kind == ProcessKind::store)
        return answer(cm::unexpected(admin::make_error(
            admin::code::conflict, "the store is never stopped alone: stop the whole centre (cm stop), "
                                   "or reset it (cm service restart store)")));
    set_held({kind}, true, CentreDb::hold({std::string{name_of(kind)}}, true), std::move(answer), [this, kind] { return stop_now(kind); });
}

void Centre::restart_service(ProcessKind kind, Answer answer)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted && is_reset_with_the_store(kind), true))
        return answer(cm::unexpected(*refused));
    if (!service(kind).held)
        return answer(restart_now(kind));
    set_held({kind}, false, CentreDb::hold({std::string{name_of(kind)}}, false), std::move(answer), [this, kind] { return restart_now(kind); });
}

admin::Result Centre::start_now(ProcessKind kind)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted && is_reset_with_the_store(kind), true))
        return cm::unexpected(*refused);
    auto& s = service(kind);
    if (running(kind))
    {
        json::object out = describe(s);
        out["already"] = true;
        return json::value(std::move(out));
    }
    if (kind == ProcessKind::store)
    {
        // A new era: never with a the login service that keeps its sessions.
        new_era("an operator started the store");
        json::object out = describe(s);
        out["reset"] = describe_reset();
        return json::value(std::move(out));
    }
    auto const started = launch(s);
    if (!started)
        return cm::unexpected(admin::make_error(admin::code::conflict, "cannot start: " + started.error()));
    m_log.info("{} started by an operator", name_of(kind));
    return json::value(describe(s));
}

admin::Result Centre::stop_now(ProcessKind kind)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted, false))
        return cm::unexpected(*refused);
    auto& s = service(kind);
    s.restart_after = false;
    json::object out;
    if (running(kind))
    {
        auto const stopped = m_supervisor->stop_child(service_id(kind), link::StopMode::graceful, m_stop_grace);
        if (!stopped)
            return cm::unexpected(admin::make_error(admin::code::conflict, stopped.error().detail));
        m_log.info("{} stopped by an operator: held until `cm service start {}`", name_of(kind),
                   name_of(kind));
        out = describe(s);
        out["grace_s"] = static_cast<std::int64_t>(m_stop_grace.count());
    }
    else
    {
        out = describe(s);
        out["already"] = true;
    }
    return json::value(std::move(out));
}

admin::Result Centre::restart_now(ProcessKind kind)
{
    if (auto const refused = busy(m_shutdown.has_value(), m_reset.has_value(), m_halted && is_reset_with_the_store(kind), true))
        return cm::unexpected(*refused);
    auto& s = service(kind);
    if (kind == ProcessKind::store)
    {
        // A restart of the store is a new era: the whole centre is reset.
        new_era("an operator restarted the store");
        json::object out = describe(s);
        out["restarting"] = true;
        out["reset"] = describe_reset();
        return json::value(std::move(out));
    }
    if (!running(kind))
    {
        auto const started = launch(s);
        if (!started)
            return cm::unexpected(admin::make_error(admin::code::conflict, "cannot start: " + started.error()));
        return json::value(describe(s));
    }
    auto const stopped = m_supervisor->stop_child(service_id(kind), link::StopMode::graceful, m_stop_grace);
    if (!stopped)
        return cm::unexpected(admin::make_error(admin::code::conflict, stopped.error().detail));
    s.restart_after = true;
    m_log.info("{} restarted by an operator", name_of(kind));
    json::object out = describe(s);
    out["restarting"] = true;
    out["grace_s"] = static_cast<std::int64_t>(m_stop_grace.count());
    return json::value(std::move(out));
}

namespace
{

// "/srv/store.db", "mysql://user:***@host:3306/store".
std::string shown(store::Place const& place)
{
    if (auto const* server = std::get_if<store::ServerOptions>(&place))
        return store::describe(*server);
    return supervise::to_text(place);
}

} // namespace

admin::Result Centre::storage() const
{
    json::array services;
    for (auto const kind : start_order)
    {
        if (!has_a_database(kind))
            continue;
        auto const storage = storage_of_service(kind);
        if (!storage)
            return cm::unexpected(admin::make_error(admin::code::internal, storage.error()));
        services.push_back(json::object{{"service", name_of(kind)}, {"database", shown(storage->database)}});
    }
    return json::value(json::object{{"services", std::move(services)},
                                    {"log_dir", cm::paths::to_utf8(log_dir())},
                                    {"data_dir", cm::paths::to_utf8(m_options.data_dir)}});
}

void Centre::set_database(ProcessKind kind, std::optional<std::string_view> location, std::optional<std::string_view> password, Answer answer)
{
    auto const name = name_of(kind);
    auto const invalid = [&answer](std::string why) {
        answer(cm::unexpected(admin::make_error(admin::code::invalid_argument, std::move(why))));
    };
    if (!has_a_database(kind))
        return invalid(std::format("the {} service has no database", name));
    std::string text;
    if (location)
        text = std::string{*location};
    else
    {
        auto stored = m_db.database_of(name);
        if (!stored)
            return answer(cm::unexpected(admin::make_error(admin::code::internal, "supervisor.db: " + stored.error())));
        text = std::move(*stored);
    }
    auto place = supervise::parse_place(text, m_options.data_dir);
    if (!place)
        return invalid(place.error());
    if (auto* server = std::get_if<store::ServerOptions>(&*place))
    {
        if (location && !server->password.empty())
            return invalid("no password in the address: a command line is seen, and kept; give it apart (password)");
        if (server->engine == store::Engine::postgresql && !store::has_postgresql())
            return invalid("this build of cm cannot connect to PostgreSQL");
        if (password)
            server->password = std::string{*password};
        text = supervise::to_text(*place);
    }
    else if (password)
        return invalid("a file has no password");
    m_db.ask(CentreDb::place_database(std::string{name}, std::move(text)),
        [weak = weak_from_this(), name, there = shown(*place), answer = std::move(answer)](CentreDb::Written const& written) {
            if (!written)
                return answer(cm::unexpected(not_written(written.error())));
            if (auto const self = weak.lock())
                self->m_log.info("the database of the {} service: {} (from its next start)", name, there);
            answer(json::value(json::object{{"service", name},
                                            {"database", there},
                                            {"applies", std::format("at its next start (cm service restart {}): what the old one holds is "
                                                                    "not moved", name)}}));
        });
}

json::object Centre::status() const
{
    auto const uptime =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - m_started).count();
    json::array services;
    for (auto const kind : start_order)
        services.push_back(describe(service(kind)));
    auto const memory = supervise::platform::memory_use(supervise::platform::own_pid());
    return json::object{
        {"version", m_options.software},
        {"pid", static_cast<std::int64_t>(supervise::platform::own_pid())},
        {"started_at", m_started_at},
        {"uptime", uptime},
        {"memory_kb", static_cast<std::int64_t>(memory.value_or(0) / 1024)},
        {"data_dir", cm::paths::to_utf8(m_options.data_dir)},
        {"program", cm::paths::to_utf8(m_options.program)},
        {"supervision", json::object{{"port", static_cast<std::int64_t>(m_supervisor ? m_supervisor->port() : 0)},
                                     {"key", m_own_key.fingerprint().to_string()}}},
        {"centre_key", m_directory.centre_key.to_string()},
        {"directory", json::object{{"login", supervise::to_string(m_directory.login)},
                                   {"store", supervise::to_string(m_directory.store)},
                                   {"social", supervise::to_string(m_directory.social)}}},
        {"stopping", m_shutdown.has_value()},
        {"reset", describe_reset()},
        {"services", std::move(services)},
    };
}

// ---- Decision 21: the store never falls; if it does, the centre is reset ----

void Centre::prune_falls(std::int64_t now)
{
    auto const from = std::max(now - static_cast<std::int64_t>(store_fall_window.count()), m_guard_from);
    while (!m_falls.empty() && m_falls.front().at <= from)
        m_falls.pop_front();
}

void Centre::note(std::string what, CentreDb::Change change)
{
    if (auto const written = m_db.note(what, std::move(change)); !written)
        m_log.error("supervisor.db: cannot record {}: {}", what, store::describe(written.error()));
}

void Centre::store_fell(std::string cause)
{
    if (m_detached || m_shutdown || m_halted)
        return;
    // cm::supervise would start it again by itself: never alone (it starts again with the whole centre).
    if (running(ProcessKind::store))
        static_cast<void>(m_supervisor->stop_child(service_id(ProcessKind::store), link::StopMode::kill));
    auto const now = unix_now();
    prune_falls(now);
    auto const era = ++m_era;
    if (cause.empty())
        cause = "crashed";
    m_falls.push_back(Fall{era, now, cause, true});
    m_last = m_falls.back();
    bool const too_many = m_falls.size() >= max_store_falls;
    note("the fall of the store", CentreDb::add_reset(CentreReset{era, now, cause, true, too_many, {}, {}}));
    m_log.error("the store fell ({}): fall {} within {} s", cause, m_falls.size(), store_fall_window.count());
    if (too_many)
        return halt(era);
    begin_reset(era);
}

void Centre::new_era(std::string cause)
{
    auto const now = unix_now();
    auto const era = ++m_era;
    m_last = Fall{era, now, cause, false};
    note("the reset", CentreDb::add_reset(CentreReset{era, now, cause, false, false, {}, {}}));
    m_log.debug("a new era of the store ({}): era {}", cause, era);
    begin_reset(era);
}

void Centre::begin_reset(std::uint64_t era)
{
    m_reset = Reset{era};
    m_reset->stops = std::ranges::any_of(start_order, [this](ProcessKind kind) { return is_reset_with_the_store(kind) && running(kind); });
    m_login_reset = era;
    m_redo.reset();
    ++m_resets;
    // The ordered start waits until every service has ended.
    m_start_next = start_order.size();
    m_start_deadline.reset();
    for (auto& s : m_services)
    {
        s.restart_after = s.restart_after && !is_reset_with_the_store(s.kind);
        s.given_up = false;
    }
    if (m_reset->stops)
        m_log.warning("reset of the centre, era {}: what runs stops ({} s), then the store, the login service and the social service "
                      "start in order; every lease is freed, every session and account lock forgotten",
                      era, reset_grace.count());
    else
        m_log.info("the store, the login service and the social service start (era {})", era);
    for (auto const kind : stop_order)
        if (is_reset_with_the_store(kind) && running(kind))
            if (auto stopped = m_supervisor->stop_child(service_id(kind), link::StopMode::graceful, reset_grace);
                !stopped)
                m_log.warning("{}: {}", name_of(kind), stopped.error().detail);
    advance_reset();
    tell_manager();
}

void Centre::advance_reset()
{
    if (!m_reset || m_detached || m_shutdown)
        return;
    if (!m_reset->starting)
    {
        for (auto const kind : start_order)
            if (is_reset_with_the_store(kind) && running(kind))
                return;
        m_reset->starting = true;
        m_start_next = 0;
        m_start_deadline.reset();
        if (m_reset->stops)
            m_log.info("reset of era {}: every service ended, the centre starts again", m_reset->era);
        advance_start();
    }
    if (m_start_next < first_beside_the_game)
        return; // what comes after them, the game does not wait for
    auto const took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                            m_reset->started);
    note("the end of the reset", CentreDb::reset_done(m_reset->era, unix_now()));
    m_log.info("{} in {} ms", m_reset->stops ? std::format("reset of era {} done", m_reset->era) : std::string{"started"}, took.count());
    m_reset.reset();
    tell_manager();
}

void Centre::halt(std::uint64_t era)
{
    m_halted = true;
    m_reset.reset();
    m_login_reset = era;
    m_start_next = first_beside_the_game;
    m_start_deadline.reset();
    std::vector<std::string> names;
    for (auto& s : m_services)
    {
        if (!is_reset_with_the_store(s.kind))
            continue;
        names.emplace_back(name_of(s.kind));
        s.held = true;
        s.restart_after = false;
    }
    note("what the halt holds", CentreDb::hold(std::move(names), true));
    for (auto const kind : stop_order)
        if (is_reset_with_the_store(kind) && running(kind))
            if (auto stopped = m_supervisor->stop_child(service_id(kind), link::StopMode::graceful, reset_grace);
                !stopped)
                m_log.warning("{}: {}", name_of(kind), stopped.error().detail);
    m_log.error("HALT: the store fell {} times within {} s (era {}): every service but the map, the relay and the web page is stopped and stays stopped; the "
                "realms are offline. Find the cause, then `cm service resume`",
                m_falls.size(), store_fall_window.count(), era);
    tell_manager();
}

void Centre::resume(Answer answer)
{
    auto const refused = [this]() -> std::optional<admin::ApiError> {
        if (m_shutdown)
            return admin::make_error(admin::code::unavailable, "the centre is stopping");
        if (!m_halted)
            return admin::make_error(admin::code::conflict, "the centre is not halted: nothing to resume (cm status)");
        return std::nullopt;
    };
    if (auto const why = refused())
        return answer(cm::unexpected(*why));
    auto const now = unix_now();
    std::vector<ProcessKind> kinds; // the others were not held by the halt
    std::vector<std::string> names;
    for (auto const kind : start_order)
        if (is_reset_with_the_store(kind))
        {
            kinds.push_back(kind);
            names.emplace_back(name_of(kind));
        }
    auto change = [resumed = CentreDb::reset_resumed(m_era, now), free = CentreDb::hold(std::move(names), false)](store::Database& on) {
        auto const done = resumed(on);
        return done ? free(on) : done;
    };
    set_held(std::move(kinds), false, std::move(change), std::move(answer), [this, refused, now]() -> admin::Result {
        if (auto const why = refused()) // meanwhile: a second order, or the end
            return cm::unexpected(*why);
        return resume_now(now);
    });
}

admin::Result Centre::resume_now(std::int64_t now)
{
    m_halted = false;
    m_guard_from = now;
    m_falls.clear();
    m_log.warning("resumed by an administrator: the centre starts again (era {})", m_era);
    begin_reset(m_era);
    json::object out{{"resumed", true}, {"era", static_cast<std::int64_t>(m_era)}};
    out["reset"] = describe_reset();
    return json::value(std::move(out));
}

json::object Centre::describe_reset() const
{
    std::string_view const state = m_halted                   ? "halted"
                                   : !m_reset                 ? "normal"
                                   : m_reset->starting        ? "starting"
                                                              : "stopping";
    json::array falls;
    for (auto const& fall : m_falls)
        falls.push_back(json::object{{"era", static_cast<std::int64_t>(fall.era)}, {"at", fall.at},
                                     {"cause", fall.cause}});
    json::object out{{"state", state},
                     {"era", static_cast<std::int64_t>(m_era)},
                     {"resets", static_cast<std::int64_t>(m_resets)},
                     {"recent_falls", std::move(falls)},
                     {"guard", std::format("{} falls of the store within {} s: halt", max_store_falls,
                                           store_fall_window.count())},
                     {"waits_for_administrator", m_halted}};
    if (m_last)
        out["last"] = json::object{{"era", static_cast<std::int64_t>(m_last->era)}, {"at", m_last->at},
                                   {"cause", m_last->cause}, {"fall", m_last->fall}};
    if (m_halted)
        out["resume"] = "cm service resume";
    return out;
}

void Centre::log_levels(std::vector<admin::Service> targets, std::optional<link::msg::LogLevelSet> order,
                        std::function<void(json::array)> done)
{
    // One entry per target, filled as the answers come (all on this executor); `done` once the last one is in.
    struct Gather
    {
        std::vector<json::object> entries;
        std::size_t left = 0;
        std::function<void(json::array)> done;

        void put(std::size_t at, json::object entry)
        {
            entries[at] = std::move(entry);
            release();
        }
        void release()
        {
            if (--left == 0 && done)
            {
                json::array out;
                for (auto& one : entries)
                    out.push_back(std::move(one));
                std::exchange(done, nullptr)(std::move(out));
            }
        }
    };
    auto const gather = std::make_shared<Gather>();
    gather->entries.resize(targets.size());
    gather->left = targets.size() + 1; // + 1: held until every request is sent
    gather->done = std::move(done);
    for (std::size_t at = 0; at < targets.size(); ++at)
    {
        auto const service = targets[at];
        auto const name = std::string{admin::to_string(service)};
        auto entry = [name](cm::expected<link::msg::LogLevelState, link::Error> const& state) {
            json::object out{{"process", name}};
            if (state)
            {
                out["ok"] = true;
                for (auto& [key, value] : supervise::log_state_json(*state))
                    out[key] = value;
            }
            else
            {
                out["ok"] = false;
                out["error"] = state.error().code == link::Errc::closed
                                   ? std::string{"not running, or not linked to the supervisor now"}
                                   : state.error().message;
            }
            return out;
        };
        if (service == admin::Service::supervisor)
        {
            gather->put(at, entry(order ? m_log_orders->apply(*order) : m_log_orders->state()));
            continue;
        }
        if (!m_supervisor)
        {
            gather->put(at, entry(cm::unexpected(link::Error{link::Errc::closed, "the supervisor is starting"})));
            continue;
        }
        auto const kind = *std::ranges::find(start_order, service, service_of); // the supervisor went above: always one of them
        auto const on_reply = [gather, at, entry](cm::expected<link::msg::LogLevelState, link::Error> state) {
            gather->put(at, entry(state));
        };
        if (order)
            m_supervisor->request(service_id(kind), *order, on_reply);
        else
            m_supervisor->request(service_id(kind), link::msg::LogLevelQuery{}, on_reply);
    }
    gather->release(); // the hold: done now if every answer came already
}

void Centre::on_service_link(std::uint64_t id, link::Connection* link)
{
    for (auto& s : m_services)
        if (service_id(s.kind) == id)
            s.link = link == nullptr ? std::string_view{} : link->local() ? "local" : "network";
    if (link == nullptr)
        return m_followers.unlinked(id);
    std::string name;
    for (auto const kind : start_order)
    {
        if (service_id(kind) == id)
            name = std::string{admin::to_string(service_of(kind))};
    }
    std::weak_ptr<Centre> weak = weak_from_this();
    link->on<link::msg::LogLines>([weak, id](link::msg::LogLines const& lines) {
        if (auto self = weak.lock())
            self->m_followers.lines(id, lines);
    });
    m_followers.linked(id, std::move(name),
                       [weak, id](const link::msg::LogFollow& order, supervise::LogFollowers::Answer answer) {
                           auto const self = weak.lock();
                           if (!self || !self->m_supervisor)
                               return answer(cm::unexpected(std::string{"the supervisor is stopping"}));
                           self->m_supervisor->request(
                               id, order,
                               [answer = std::move(answer)](cm::expected<link::msg::LogLevelState, link::Error> state) {
                                   if (state)
                                       return answer(*state);
                                   answer(cm::unexpected(state.error().code == link::Errc::timeout
                                                             ? std::string{"no answer within 3 s"}
                                                             : state.error().message));
                               });
                       });
}

supervise::LogFollowers::ConsoleId Centre::follow_logs(std::vector<admin::Service> const& targets, cm::log::Level level,
                                                       supervise::LogFollowers::Emit emit)
{
    std::vector<std::uint64_t> keys;
    for (auto const service : targets)
    {
        auto const kind = std::ranges::find(start_order, service, service_of);
        keys.push_back(kind == start_order.end() ? 0 : service_id(*kind)); // 0: the supervisor
    }
    return m_followers.add_console(
        level, [keys](std::uint64_t key) { return std::ranges::find(keys, key) != keys.end(); }, std::move(emit));
}

void Centre::unfollow_logs(supervise::LogFollowers::ConsoleId console)
{
    m_followers.remove_console(console);
}

} // namespace cm::centre
