// SPDX-License-Identifier: MIT
#include <cm/link/Command.h>

#include <boost/asio/post.hpp>

#include <algorithm>

namespace cm::link
{

namespace asio = boost::asio;
using std::chrono::milliseconds;

// ---- CommandSender ----

std::shared_ptr<CommandSender> CommandSender::create(const asio::any_io_executor& executor, Options options)
{
    options.replay_after = std::max(options.replay_after, milliseconds{1});
    return std::shared_ptr<CommandSender>(new CommandSender(executor, options));
}

CommandSender::CommandSender(const asio::any_io_executor& executor, Options options)
    : m_strand(asio::make_strand(executor)), m_timer(m_strand), m_options(options)
{
}

CommandSender::~CommandSender() = default;

std::uint64_t CommandSender::next_id() noexcept
{
    auto const now = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    auto last = m_last_id.load();
    std::uint64_t id = 0;
    do
        id = std::max(last + 1, now);
    while (!m_last_id.compare_exchange_weak(last, id));
    return id;
}

std::uint64_t CommandSender::add(Target target, std::uint64_t id, SendFn send, AckHandler on_ack)
{
    std::vector<std::function<void()>> later;
    {
        std::lock_guard lock{m_mutex};
        if (m_stopped)
        {
            if (on_ack)
                later.push_back([on_ack = std::move(on_ack)] { on_ack(std::nullopt); });
        }
        else
        {
            auto& state = m_targets[target];
            auto [it, inserted] = state.pending.try_emplace(id);
            if (inserted)
            {
                it->second.send = std::move(send);
                it->second.on_ack = std::move(on_ack);
                ++m_pending;
                send_now(state, it->second, Clock::now());
                arm();
            }
        }
    }
    for (auto& call : later)
        call();
    return id;
}

void CommandSender::send_now(TargetState& state, Pending& pending, Clock::time_point now)
{
    auto connection = state.connection.lock();
    if (!connection || !connection->is_open())
        return;
    if (!pending.send(*connection)) // a full queue or a closed link: the next tick tries again
        return;
    pending.last_sent = now;
    if (pending.ever_sent)
        ++m_stats.replayed;
    else
    {
        pending.ever_sent = true;
        ++m_stats.sent;
    }
}

void CommandSender::arm()
{
    if (m_armed || m_stopped || m_pending == 0)
        return;
    m_armed = true;
    auto const period = std::clamp(m_options.replay_after / 4, milliseconds{5}, milliseconds{500});
    asio::post(m_strand, [weak = weak_from_this(), period] {
        auto self = weak.lock();
        if (!self)
            return;
        self->m_timer.expires_after(period);
        self->m_timer.async_wait([weak](const boost::system::error_code& error) {
            if (error)
                return;
            if (auto sender = weak.lock())
                sender->tick();
        });
    });
}

void CommandSender::tick()
{
    std::lock_guard lock{m_mutex};
    m_armed = false;
    if (m_stopped)
        return;
    auto const now = Clock::now();
    for (auto& [target, state] : m_targets)
        for (auto& [id, pending] : state.pending)
            if (!pending.last_sent || now - *pending.last_sent >= m_options.replay_after)
                send_now(state, pending, now);
    arm();
}

void CommandSender::bind(Target target, const std::shared_ptr<Connection>& connection)
{
    connection->on<msg::CommandAck>([weak = weak_from_this(), target](msg::CommandAck const& ack) {
        if (auto self = weak.lock())
            self->acknowledged(target, ack);
    });
    attach(target, connection);
}

void CommandSender::attach(Target target, const std::shared_ptr<Connection>& connection)
{
    std::lock_guard lock{m_mutex};
    auto& state = m_targets[target];
    state.connection = connection;
    auto const now = Clock::now();
    for (auto& [id, pending] : state.pending)
        send_now(state, pending, now);
}

void CommandSender::detach(Target target)
{
    std::lock_guard lock{m_mutex};
    auto const found = m_targets.find(target);
    if (found == m_targets.end())
        return;
    found->second.connection.reset();
    if (found->second.pending.empty())
        m_targets.erase(found);
}

void CommandSender::check_empty(std::vector<std::function<void()>>& later)
{
    if (m_pending != 0)
        return;
    for (auto& handler : m_when_empty)
        later.push_back(std::move(handler));
    m_when_empty.clear();
}

void CommandSender::acknowledged(Target target, const msg::CommandAck& ack)
{
    std::vector<std::function<void()>> later;
    {
        std::lock_guard lock{m_mutex};
        auto const found = m_targets.find(target);
        if (found == m_targets.end())
        {
            ++m_stats.stale_acks;
            return;
        }
        auto const pending = found->second.pending.find(ack.command_id);
        if (pending == found->second.pending.end())
        {
            ++m_stats.stale_acks;
            return;
        }
        if (pending->second.on_ack)
            later.push_back([on_ack = std::move(pending->second.on_ack), ack] { on_ack(ack); });
        found->second.pending.erase(pending);
        --m_pending;
        ++m_stats.acked;
        check_empty(later);
    }
    for (auto& call : later)
        call();
}

void CommandSender::dead(Target target)
{
    std::vector<std::function<void()>> later;
    {
        std::lock_guard lock{m_mutex};
        auto const found = m_targets.find(target);
        if (found == m_targets.end())
            return;
        for (auto& [id, pending] : found->second.pending)
        {
            if (pending.on_ack)
                later.push_back([on_ack = std::move(pending.on_ack)] { on_ack(std::nullopt); });
            ++m_stats.abandoned;
        }
        m_pending -= found->second.pending.size();
        m_targets.erase(found);
        check_empty(later);
    }
    for (auto& call : later)
        call();
}

void CommandSender::stop()
{
    std::vector<std::function<void()>> later;
    {
        std::lock_guard lock{m_mutex};
        m_stopped = true;
        for (auto& [target, state] : m_targets)
            for (auto& [id, pending] : state.pending)
                if (pending.on_ack)
                    later.push_back([on_ack = std::move(pending.on_ack)] { on_ack(std::nullopt); });
        m_targets.clear();
        m_pending = 0;
        check_empty(later);
    }
    asio::post(m_strand, [self = shared_from_this()] { self->m_timer.cancel(); });
    for (auto& call : later)
        call();
}

std::size_t CommandSender::pending() const
{
    std::lock_guard lock{m_mutex};
    return m_pending;
}

std::size_t CommandSender::pending(Target target) const
{
    std::lock_guard lock{m_mutex};
    auto const found = m_targets.find(target);
    return found == m_targets.end() ? 0 : found->second.pending.size();
}

void CommandSender::when_empty(std::function<void()> handler)
{
    {
        std::lock_guard lock{m_mutex};
        if (m_pending != 0)
        {
            m_when_empty.push_back(std::move(handler));
            return;
        }
    }
    handler();
}

CommandStats CommandSender::stats() const
{
    std::lock_guard lock{m_mutex};
    auto stats = m_stats;
    stats.pending = m_pending;
    stats.targets = m_targets.size();
    return stats;
}

// ---- ExecutedCommands ----

void ExecutedCommands::expire()
{
    auto const now = m_options.now();
    while (!m_expiry.empty() && m_expiry.front().first <= now)
    {
        auto const found = m_slots.find(m_expiry.front().second);
        if (found != m_slots.end() && found->second.done)
            m_slots.erase(found);
        m_expiry.pop_front();
    }
}

ExecutedCommands::Begin ExecutedCommands::begin(std::uint64_t sender, std::uint64_t command_id)
{
    std::lock_guard lock{m_mutex};
    expire();
    auto [it, inserted] = m_slots.try_emplace({sender, command_id});
    if (inserted)
        return {CommandStart::run, {}};
    if (!it->second.done)
        return {CommandStart::running, {}};
    return {CommandStart::done, it->second.ack};
}

void ExecutedCommands::finish(std::uint64_t sender, const msg::CommandAck& ack)
{
    std::lock_guard lock{m_mutex};
    auto& slot = m_slots[{sender, ack.command_id}];
    if (slot.done)
        return;
    slot.done = true;
    slot.ack = ack;
    m_expiry.push_back({m_options.now() + m_options.keep, {sender, ack.command_id}});
}

void ExecutedCommands::abandon(std::uint64_t sender, std::uint64_t command_id)
{
    std::lock_guard lock{m_mutex};
    auto const found = m_slots.find({sender, command_id});
    if (found != m_slots.end() && !found->second.done)
        m_slots.erase(found);
}

std::size_t ExecutedCommands::size() const
{
    std::lock_guard lock{m_mutex};
    return m_slots.size();
}

} // namespace cm::link
