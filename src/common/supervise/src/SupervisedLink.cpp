// SPDX-License-Identifier: MIT
#include <cm/supervise/SupervisedLink.h>

#include <cm/supervise/LogOrders.h>

#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/PortFile.h>

#include <boost/asio/post.hpp>

#include <format>
#include <utility>

namespace cm::supervise
{

namespace asio = boost::asio;
using std::chrono::milliseconds;

link::Transport transport_of(const LaunchInfo& info) noexcept
{
    auto const text = info.extra_value(transport_key);
    return text ? link::parse_transport(*text).value_or(link::Transport::automatic) : link::Transport::automatic;
}

cm::expected<std::shared_ptr<SupervisedLink>, std::string> SupervisedLink::create(
    const asio::any_io_executor& executor, LaunchInfo info, link::TlsContext tls, Options options)
{
    if (info.identities.empty())
        return cm::unexpected(std::string{"the launch block has no identity"});
    auto const& identity = info.identities.front();
    link::Reconnector::Options reconnect;
    reconnect.client.host = identity.invitation.host;
    reconnect.client.port = identity.invitation.port;
    reconnect.client.server_key = identity.invitation.server_key;
    reconnect.client.name = std::string{link::to_string(identity.kind)} + " " + std::to_string(info.process_id);
    reconnect.client.enrol_token = identity.invitation.token;
    reconnect.client.software = std::move(options.software);
    reconnect.client.role = link::peer_role(identity.kind);
    reconnect.client.timing = options.timing;
    reconnect.client.transport = transport_of(info);
    reconnect.first_delay = options.first_delay;
    reconnect.max_delay = options.max_delay;
    reconnect.seed = options.seed;
    // A supervisor that had to move (its port taken while it restarted) writes its new port there: followed.
    if (auto const file = decode_text(info.extra_value(port_file_key).value_or("")); file && !file->empty())
        reconnect.refresh = [path = cm::paths::from_utf8(*file)](link::ClientOptions& client) {
            if (auto const port = read_port_file(path))
                client.port = *port;
        };

    std::shared_ptr<SupervisedLink> self{new SupervisedLink(executor, std::move(info))};
    self->m_reconnector = link::Reconnector::create(executor, std::move(tls), std::move(reconnect));
    self->m_log_orders = std::move(options.log_orders);
    std::weak_ptr<SupervisedLink> weak = self;
    self->m_reconnector->on_connected([weak](const std::shared_ptr<link::Connection>& connection) {
        if (auto link = weak.lock())
            link->on_connected(connection);
        else
            connection->close();
    });
    self->m_reconnector->on_disconnected([weak](const link::Error&) {
        if (auto link = weak.lock())
            link->on_disconnected();
    });
    self->m_reconnector->on_revoked([weak](const link::Error&) {
        auto link = weak.lock();
        if (!link || link->m_closing.exchange(true))
            return;
        if (link->m_on_connection)
            link->m_on_connection(false);
        if (link->m_on_stop && !link->m_stop_called.exchange(true))
            link->m_on_stop(link::StopMode::kill, milliseconds{0});
    });
    return self;
}

SupervisedLink::SupervisedLink(const asio::any_io_executor& executor, LaunchInfo info)
    : m_executor(executor), m_info(std::move(info)), m_watch_timer(executor)
{
}

SupervisedLink::~SupervisedLink()
{
    if (m_reconnector)
        m_reconnector->stop(link::GoodbyeReason::shutdown, "process stopping");
}

void SupervisedLink::start()
{
    m_reconnector->start();
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): kept beyond the call
void SupervisedLink::set_state(link::ProcessState state, link::NotReadyCause cause, std::string detail)
{
    std::lock_guard const lock{m_mutex};
    if (m_stuck.load() && state != link::ProcessState::stopping)
        return;
    m_state = state;
    m_cause = state == link::ProcessState::not_ready ? cause : link::NotReadyCause::none;
    m_detail = link::sanitize_text(detail, link::limits::text);
    m_reported = false;
    send_state();
}

bool SupervisedLink::wait_reported(milliseconds timeout)
{
    std::unique_lock lock{m_mutex};
    return m_report.wait_for(lock, timeout, [this] { return m_reported; });
}

void SupervisedLink::close()
{
    if (m_closing.exchange(true))
        return;
    asio::post(m_executor, [self = shared_from_this()] { self->m_watch_timer.cancel(); });
    if (m_log_orders)
        m_log_orders->stop(); // the timer of an order must not hold the executor that ends
    // A supervisor that stopped reading delays the end by 2 s at most (a link alone waits while a peer reads).
    m_reconnector->stop(link::GoodbyeReason::shutdown, "process stopping", std::chrono::seconds{2});
}

bool SupervisedLink::connected() const
{
    return m_reconnector->connection() != nullptr;
}

link::ProcessState SupervisedLink::state() const
{
    std::lock_guard const lock{m_mutex};
    return m_state;
}

link::LinkStats SupervisedLink::stats() const
{
    return m_reconnector->stats();
}

void SupervisedLink::on_connected(const std::shared_ptr<link::Connection>& connection)
{
    if (m_closing.load())
        return connection->close();
    auto const role = connection->peer().role;
    if (role != link::PeerRole::node && role != link::PeerRole::supervisor)
        return connection->close(); // not a supervisor: the key in the block was not one
    std::weak_ptr<SupervisedLink> weak = weak_from_this();
    std::weak_ptr<link::Connection> weak_connection = connection;
    connection->on<link::msg::ProcessStop>([weak, weak_connection](link::msg::ProcessStop order) {
        if (auto link = weak_connection.lock())
            (void)link->notify(link::msg::CommandAck{order.command_id, link::CommandResult::done, 0, 0, {}});
        auto self = weak.lock();
        if (!self || !self->m_on_stop || self->m_stop_called.exchange(true))
            return;
        self->m_on_stop(order.mode, milliseconds{order.grace_ms});
    });
    if (m_log_orders)
        m_log_orders->serve(*connection);
    {
        std::lock_guard const lock{m_mutex};
        send_state();
    }
    if (m_on_connection)
        m_on_connection(true);
}

void SupervisedLink::on_disconnected()
{
    if (m_on_connection && !m_closing.load())
        m_on_connection(false);
}

void SupervisedLink::send_state()
{
    auto const connection = m_reconnector ? m_reconnector->connection() : nullptr;
    if (!connection)
        return;
    link::msg::ProcessStatus status;
    status.process_id = m_info.process_id;
    status.state = m_state;
    status.cause = m_cause;
    status.detail = m_detail;
    if (!connection->notify(status))
        return;
    m_reported = true;
    m_report.notify_all();
}

void SupervisedLink::watch(std::shared_ptr<Watchdog> watchdog, milliseconds period)
{
    asio::post(m_executor, [self = shared_from_this(), watchdog = std::move(watchdog), period]() mutable {
        self->m_watchdog = std::move(watchdog);
        self->m_watch_period = std::max(period, milliseconds{1});
        self->arm_watch();
    });
}

void SupervisedLink::arm_watch()
{
    if (m_closing.load() || m_stuck.load() || !m_watchdog)
        return;
    m_watch_timer.expires_after(m_watch_period);
    std::weak_ptr<SupervisedLink> weak = weak_from_this();
    m_watch_timer.async_wait([weak](const boost::system::error_code& error) {
        if (error)
            return;
        if (auto self = weak.lock())
            self->check_watchdog();
    });
}

void SupervisedLink::check_watchdog()
{
    if (auto const stuck = m_watchdog->check())
    {
        std::lock_guard const lock{m_mutex};
        if (m_state == link::ProcessState::stopping)
            return; // stopping already: nothing to add
        m_stuck = true;
        m_state = link::ProcessState::not_ready;
        m_cause = link::NotReadyCause::stuck;
        m_detail = link::sanitize_text(std::format("thread \"{}\" silent for {} ms (limit {} ms)", stuck->name,
                                                   stuck->silent.count(), stuck->limit.count()),
                                       link::limits::text);
        send_state();
        return;
    }
    arm_watch();
}

} // namespace cm::supervise
