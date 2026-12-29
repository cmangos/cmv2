// SPDX-License-Identifier: MIT
#include <cm/supervise/ServiceRuntime.h>
#include <cm/supervise/LogOrders.h>

#include <cm/link/Tls.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/CentreKeys.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <format>
#include <mutex>
#include <thread>
#include <utility>
#include <variant>

namespace cm::supervise
{

namespace asio = boost::asio;
using link::ProcessKind;
using link::ProcessState;

namespace
{

constexpr std::array<ProcessKind, 6> centre_kinds{
    ProcessKind::login, ProcessKind::store, ProcessKind::social, ProcessKind::web, ProcessKind::relay, ProcessKind::map};

// Standard input to its end, at most max_launch_block bytes (one more tells it is too long).
cm::expected<std::string, std::string> read_stdin()
{
    std::string input;
    std::array<char, 1024> buffer{};
    while (input.size() <= max_launch_block)
    {
        auto const n = std::fread(buffer.data(), 1, buffer.size(), stdin);
        if (n == 0)
            break;
        input.append(buffer.data(), n);
    }
    if (std::ferror(stdin) != 0)
        return cm::unexpected(std::string{"cannot read the launch block on standard input"});
    if (input.size() > max_launch_block)
        return cm::unexpected(std::format("the launch block is longer than {} bytes", max_launch_block));
    return input;
}

// A path of the data directory, or one that is elsewhere already.
std::filesystem::path resolve(const std::filesystem::path& data_dir, const std::filesystem::path& path)
{
    return (data_dir / path).lexically_normal();
}

std::string_view source_name(ServiceRuntime::Stop::Source source) noexcept
{
    switch (source)
    {
    case ServiceRuntime::Stop::Source::supervisor: return "the supervisor's order";
    case ServiceRuntime::Stop::Source::signal: return "a signal";
    case ServiceRuntime::Stop::Source::program: return "the program";
    }
    return "?";
}

} // namespace

std::string_view key_line(ProcessKind kind) noexcept
{
    switch (kind)
    {
    case ProcessKind::login: return centre_lines::login_key;
    case ProcessKind::store: return centre_lines::store_key;
    case ProcessKind::social: return centre_lines::social_key;
    case ProcessKind::web: return centre_lines::web_key;
    case ProcessKind::relay: return centre_lines::relay_key;
    case ProcessKind::map: return centre_lines::map_key;
    }
    return {};
}

std::string to_text(store::Place const& place)
{
    if (auto const* file = std::get_if<std::filesystem::path>(&place))
        return cm::paths::to_utf8(*file);
    auto const& server = std::get<store::ServerOptions>(place);
    auto const quoted = [](std::string_view text) {
        std::string out;
        for (char const c : text)
        {
            auto const byte = static_cast<unsigned char>(c);
            if (byte <= 0x20 || byte >= 0x7F || std::string_view{"%:/@?#[]"}.contains(c))
                out += std::format("%{:02X}", byte);
            else
                out += c;
        }
        return out;
    };
    auto const option = !server.verify_server ? std::string{} : server.authority.empty() ? std::string{"?tls=verify"} : "?ca=" + quoted(server.authority);
    return std::format("{}://{}:{}@{}:{}/{}{}", server.engine == store::Engine::postgresql ? "postgresql" : "mysql", quoted(server.user),
        quoted(server.password), server.host, server.port, server.database, option);
}

cm::expected<store::Place, std::string> parse_place(std::string_view text, std::filesystem::path const& data_dir)
{
    if (text.empty())
        return cm::unexpected(std::string{"no database"});
    if (auto const server = store::parse_server_url(text))
        return store::Place{*server};
    if (text.contains("://")) // its text is not told: it may hold a password
        return cm::unexpected(std::string{"not an address of a database: mysql://user:password@host:port/name, postgresql://... (?tls=verify or ?ca=<file> at the end: a server that proves who it is), or a file"});
    return store::Place{resolve(data_dir, cm::paths::from_utf8(text))};
}

std::string default_database_name(ProcessKind kind)
{
    return std::format("{}.db", link::to_string(kind));
}

Storage default_storage(ProcessKind kind, const std::filesystem::path& data_dir)
{
    return {.database = data_dir / default_database_name(kind), .log_dir = data_dir / default_log_dir};
}

std::vector<std::pair<std::string, std::string>> storage_lines(const Storage& storage, const std::filesystem::path& data_dir)
{
    auto place = storage.database;
    if (auto* file = std::get_if<std::filesystem::path>(&place))
        *file = resolve(data_dir, *file);
    return {{std::string{centre_lines::database}, encode_text(to_text(place))},
        {std::string{centre_lines::log_dir}, encode_text(cm::paths::to_utf8(resolve(data_dir, storage.log_dir)))}};
}

cm::expected<Storage, std::string> storage_of(const LaunchInfo& info, ProcessKind kind, const std::filesystem::path& data_dir)
{
    auto storage = default_storage(kind, data_dir);
    for (auto const key : {centre_lines::database, centre_lines::log_dir})
    {
        auto const value = info.extra_value(key);
        if (!value)
            continue;
        auto const text = decode_text(*value);
        if (!text || text->empty())
            return cm::unexpected(std::format("launch block: {} is not an encoded text", key));
        if (key == centre_lines::log_dir)
        {
            storage.log_dir = resolve(data_dir, cm::paths::from_utf8(*text));
            continue;
        }
        auto place = parse_place(*text, data_dir);
        if (!place)
            return cm::unexpected("launch block: " + place.error());
        storage.database = std::move(*place);
    }
    return storage;
}

std::optional<link::Fingerprint> ServiceRuntime::Keys::peer(ProcessKind kind) const
{
    if (auto const it = peers.find(kind); it != peers.end())
        return it->second;
    return std::nullopt;
}

struct ServiceRuntime::Impl
{
    asio::io_context io{1};
    std::optional<asio::executor_work_guard<asio::io_context::executor_type>> work;
    std::optional<asio::signal_set> signals;
    std::shared_ptr<SupervisedLink> link;
    std::shared_ptr<LogOrders> log_orders;
    std::thread thread;

    mutable std::mutex mutex; // what follows
    std::condition_variable stopped;
    std::optional<Stop> stop;
    ProcessState state = ProcessState::loading;
};

ServiceRuntime::ServiceRuntime(Options options)
    : m_options(std::move(options)), m_log(m_options.log != nullptr ? *m_options.log : default_log()),
      m_watchdog(std::make_shared<Watchdog>()), m_impl(std::make_unique<Impl>())
{
}

cm::expected<std::unique_ptr<ServiceRuntime>, std::string> ServiceRuntime::open(Options options)
{
    if (!link::is_centre_kind(options.kind))
        return cm::unexpected(std::format("a {} is not a service of the centre", link::to_string(options.kind)));
    if (options.data_dir.empty())
        return cm::unexpected(std::string{"no data directory"});
    std::unique_ptr<ServiceRuntime> runtime{new ServiceRuntime(std::move(options))};
    if (auto started = runtime->init(); !started)
        return cm::unexpected(started.error());
    return runtime;
}

cm::expected<void, std::string> ServiceRuntime::init()
{
    auto const kind = m_options.kind;
    auto const own = client_key_of(kind).value_or(CentreKey::login); // open() took a service of the centre only
    auto const& dir = m_options.data_dir;

    if (m_options.supervised)
    {
        auto input = m_options.launch_block ? cm::expected<std::string, std::string>{*m_options.launch_block}
                                            : read_stdin();
        if (!input)
            return cm::unexpected(input.error());
        auto info = LaunchInfo::parse(*input);
        if (!info)
            return cm::unexpected("launch block: " + info.error());
        if (info->identities.size() != 1 || info->identities.front().kind != kind || info->realm != 0)
            return cm::unexpected(std::format("launch block: not one for a {} service of the centre",
                                              link::to_string(kind)));
        m_info = std::move(*info);
    }

    // Our two keys: made when missing alone; supervised, the supervisor made them and the block names them.
    if (auto made = make_keys_dir(dir); !made)
        return cm::unexpected(made.error());
    bool const create = !m_options.supervised;
    auto server = load_key(key_path(dir, CentreKey::centre), create);
    if (!server)
        return cm::unexpected("the centre's server key: " + server.error());
    auto client = load_key(key_path(dir, own), create);
    if (!client)
        return cm::unexpected(std::format("{}'s client key: {}", link::to_string(kind), client.error()));
    if (server->created)
        m_keys.notes.push_back(std::format("the centre's server key made: {} ({})",
                                           cm::paths::to_utf8(key_path(dir, CentreKey::centre)),
                                           server->key.fingerprint().to_string()));
    if (client->created)
        m_keys.notes.push_back(std::format("{}'s client key made: {} ({})", link::to_string(kind),
                                           cm::paths::to_utf8(key_path(dir, own)), client->key.fingerprint().to_string()));
    m_keys.server = std::move(server->key);
    m_keys.client = std::move(client->key);

    if (m_info)
    {
        if (m_info->centre_key != m_keys.server.fingerprint())
            return cm::unexpected(std::format("{} is not the centre's key the supervisor gave ({}): it holds {}",
                                              cm::paths::to_utf8(key_path(dir, CentreKey::centre)),
                                              m_info->centre_key.to_string(),
                                              m_keys.server.fingerprint().to_string()));
        for (auto const other : centre_kinds)
        {
            auto const value = m_info->extra_value(key_line(other));
            if (!value)
                return cm::unexpected(std::format("launch block: no {} line", key_line(other)));
            auto const key = link::Fingerprint::parse(*value);
            if (!key)
                return cm::unexpected(std::format("launch block: {} is not a key fingerprint", key_line(other)));
            if (other == kind)
            {
                if (*key != m_keys.client.fingerprint())
                    return cm::unexpected(std::format("{} is not the key the supervisor gave ({}): it holds {}",
                                                      cm::paths::to_utf8(key_path(dir, own)), key->to_string(),
                                                      m_keys.client.fingerprint().to_string()));
                continue;
            }
            m_keys.peers[other] = *key;
        }
        m_directory = Directory{m_info->login, m_info->store, m_info->social, m_info->centre_key};
        auto storage = storage_of(*m_info, kind, dir);
        if (!storage)
            return cm::unexpected(storage.error());
        m_storage = std::move(*storage);
    }
    else
    {
        // Alone: the other services' keys from their files, when they are there.
        for (auto const other : centre_kinds)
        {
            if (other == kind)
                continue;
            auto const file = key_path(dir, *client_key_of(other));
            std::error_code error;
            if (!std::filesystem::exists(file, error))
                continue;
            auto const key = load_key(file, false);
            if (!key)
                m_keys.notes.push_back(std::format("{}'s client key not read: {}", link::to_string(other), key.error()));
            else
                m_keys.peers[other] = key->key.fingerprint();
        }
        m_storage = default_storage(kind, dir);
        std::string const host = "127.0.0.1";
        m_directory = Directory{Address{host, default_login_port}, Address{host, default_store_port},
                                Address{host, default_social_port}, m_keys.server.fingerprint()};
    }

    auto& impl = *m_impl;
    impl.log_orders = LogOrders::create(impl.io.get_executor(), m_log, m_options.outputs, m_options.log_level);
    impl.log_orders->remember_start();
    impl.work.emplace(impl.io.get_executor());
    if (m_options.handle_signals)
    {
        impl.signals.emplace(impl.io, SIGINT, SIGTERM);
#ifdef _WIN32
        impl.signals->add(SIGBREAK);
#else
        static_cast<void>(std::signal(SIGPIPE, SIG_IGN));
#endif
        impl.signals->async_wait([this](const boost::system::error_code& error, int signal) {
            if (error)
                return;
            m_log.info("{} received: stopping", signal == SIGINT ? "Ctrl-C" : "the signal to end");
            on_stop(Stop{Stop::Source::signal, link::StopMode::graceful, m_options.signal_grace});
        });
    }
    if (m_info)
    {
        auto tls = link::make_tls_context(m_keys.client);
        if (!tls)
            return cm::unexpected("TLS: " + tls.error().message);
        auto link_options = m_options.link;
        link_options.software = m_options.software;
        link_options.log_orders = impl.log_orders;
        auto created = SupervisedLink::create(impl.io.get_executor(), *m_info, *tls, link_options);
        if (!created)
            return cm::unexpected("supervision link: " + created.error());
        impl.link = *created;
        impl.link->on_stop([this](link::StopMode mode, std::chrono::milliseconds grace) {
            on_stop(Stop{Stop::Source::supervisor, mode, grace});
        });
        impl.link->on_connection([this](bool connected) {
            if (connected)
                m_log.info("link to the supervisor up");
            else
                m_log.warning("link to the supervisor lost: reconnecting");
        });
        impl.link->start();
        impl.link->set_state(ProcessState::loading, link::NotReadyCause::none, "loading");
        impl.link->watch(m_watchdog, m_options.watch_period);
    }
    impl.thread = std::thread{[this] { m_impl->io.run(); }};
    return {};
}

ServiceRuntime::~ServiceRuntime() // NOLINT(bugprone-exception-escape): a mutex or a thread that fails here is the end
{
    auto& impl = *m_impl;
    if (impl.link)
    {
        // A stop that was not asked (the program ends on an error): the state it reported stays; the exit tells.
        impl.link->close();
    }
    if (impl.log_orders)
        impl.log_orders->stop();
    asio::post(impl.io, [&impl] {
        if (impl.signals)
            impl.signals->cancel();
        impl.work.reset();
    });
    if (impl.thread.joinable())
    {
        // Let Goodbye leave (the link closes on its own strand), then end.
        impl.thread.join();
    }
}

std::optional<std::uint16_t> ServiceRuntime::own_port() const
{
    if (!m_info)
        return std::nullopt;
    switch (m_options.kind)
    {
    case ProcessKind::login: return m_info->login.port;
    case ProcessKind::store: return m_info->store.port;
    case ProcessKind::social: return m_info->social.port;
    case ProcessKind::web: // no link comes to it
    case ProcessKind::relay:
    case ProcessKind::map: break;
    }
    return std::nullopt;
}

void ServiceRuntime::set(ProcessState state, link::NotReadyCause cause, std::string detail)
{
    {
        std::lock_guard lock{m_impl->mutex};
        if (m_impl->stop && state != ProcessState::stopping)
            return; // stopping is the last word
        m_impl->state = state;
    }
    if (m_impl->link)
        m_impl->link->set_state(state, cause, std::move(detail));
}

void ServiceRuntime::ready(std::string detail)
{
    set(ProcessState::ready, link::NotReadyCause::none, detail.empty() ? std::string{"ready"} : std::move(detail));
}

void ServiceRuntime::not_ready(link::NotReadyCause cause, std::string detail)
{
    set(ProcessState::not_ready, cause, std::move(detail));
}

void ServiceRuntime::fail(link::NotReadyCause cause, std::string detail)
{
    m_log.error("cannot start: {}", detail);
    set(ProcessState::not_ready, cause == link::NotReadyCause::none ? link::NotReadyCause::failed : cause,
        std::move(detail));
    // The process ends next: its supervisor must know why, even when this comes before the link is open.
    if (m_impl->link)
        (void)m_impl->link->wait_reported(std::chrono::seconds{2});
}

ProcessState ServiceRuntime::state() const
{
    std::lock_guard lock{m_impl->mutex};
    return m_impl->state;
}

bool ServiceRuntime::connected() const
{
    return m_impl->link && m_impl->link->connected();
}

link::LinkStats ServiceRuntime::link_stats() const
{
    return m_impl->link ? m_impl->link->stats() : link::LinkStats{};
}

link::Transport ServiceRuntime::transport() const
{
    return m_info ? transport_of(*m_info) : link::Transport::automatic;
}

void ServiceRuntime::on_stop(Stop stop)
{
    {
        std::lock_guard lock{m_impl->mutex};
        if (auto& asked = m_impl->stop)
        {
            asked->grace = std::min(asked->grace, stop.grace); // a second order only shortens it
            return;
        }
        m_impl->stop = stop;
    }
    m_log.info("stop asked by {} ({}, grace {} ms)", source_name(stop.source), link::to_string(stop.mode),
               stop.grace.count());
    m_impl->stopped.notify_all();
}

ServiceRuntime::Stop ServiceRuntime::wait()
{
    Stop stop;
    {
        std::unique_lock lock{m_impl->mutex};
        m_impl->stopped.wait(lock, [this] { return m_impl->stop.has_value(); });
        stop = m_impl->stop.value_or(stop);
    }
    set(ProcessState::stopping, link::NotReadyCause::none, "stopping");
    return stop;
}

std::optional<ServiceRuntime::Stop> ServiceRuntime::stop_requested() const
{
    std::lock_guard lock{m_impl->mutex};
    return m_impl->stop;
}

void ServiceRuntime::set_log_level(cm::log::Level level)
{
    m_impl->log_orders->set_configured(level);
}

void ServiceRuntime::set_log_outputs(std::vector<cm::log::Output> outputs)
{
    m_impl->log_orders->set_outputs(std::move(outputs));
}

void ServiceRuntime::request_stop(std::chrono::milliseconds grace)
{
    on_stop(Stop{Stop::Source::program, link::StopMode::graceful, grace});
}

} // namespace cm::supervise
