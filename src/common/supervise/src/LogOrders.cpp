// SPDX-License-Identifier: MIT
#include <cm/supervise/LogOrders.h>

#include <cm/link/Text.h>

#include <boost/asio/post.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <format>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::supervise
{

namespace asio = boost::asio;

// A copy of each line, in a bounded buffer that the executor empties. Filled by the thread of the output.
class LogOrders::FollowBuffer
{
public:
    // "<seconds since 1970, then the milliseconds in 3 digits> <the line>"
    static constexpr char const* pattern = "%E%e %K%v";

    explicit FollowBuffer(FollowLimits limits) : m_limits(limits) {}

    void add(cm::log::Level level, std::string_view line) noexcept
    {
        try
        {
            link::msg::LogLine out;
            auto const time = std::from_chars(line.data(), line.data() + line.size(), out.time_ms);
            line.remove_prefix(std::min(line.size(), static_cast<std::size_t>(time.ptr - line.data()) + 1));
            if (line.ends_with('\n'))
                line.remove_suffix(1);
            out.level = wire_level(level);
            // Fit for the link whatever the message holds (a client's name in Latin-1, a NUL): never refused there.
            out.text = link::sanitize_text(line, link::limits::log_line);
            std::lock_guard const lock{m_mutex};
            if (out.level > m_least)
                return; // written before begin(), and on its way until now
            if (m_lines.size() >= m_limits.lines || m_bytes + out.text.size() > m_limits.bytes)
            {
                m_lost.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            m_bytes += out.text.size();
            m_lines.push_back(std::move(out));
        }
        catch (...) // out of memory: the line is lost, and counted
        {
            m_lost.fetch_add(1, std::memory_order_relaxed);
        }
    }

    // What it holds, emptied: the lines, and how many were lost since the last time.
    [[nodiscard]] std::pair<std::vector<link::msg::LogLine>, std::uint64_t> take()
    {
        std::vector<link::msg::LogLine> lines;
        {
            std::lock_guard const lock{m_mutex};
            lines.swap(m_lines);
            m_bytes = 0;
        }
        return {std::move(lines), m_lost.exchange(0, std::memory_order_relaxed)};
    }

    // Followed from now on: of what it holds already, the lines at `level` or more important.
    void begin(FollowLimits limits, cm::log::Level level)
    {
        std::lock_guard const lock{m_mutex};
        m_limits = limits;
        m_least = wire_level(level);
        std::erase_if(m_lines, [this](link::msg::LogLine const& line) { return line.level > m_least; });
        m_bytes = 0;
        for (auto const& line : m_lines)
            m_bytes += line.text.size();
    }

private:
    std::mutex m_mutex;
    FollowLimits m_limits;
    link::LogLevel m_least = link::LogLevel::debug;
    std::vector<link::msg::LogLine> m_lines;
    std::size_t m_bytes = 0;
    std::atomic<std::uint64_t> m_lost{0};
};

// The wire has one more, before the others: `configured`.
link::LogLevel wire_level(cm::log::Level level) noexcept
{
    return static_cast<link::LogLevel>(static_cast<std::uint8_t>(level) + 1);
}
static_assert(static_cast<int>(link::LogLevel::error) == static_cast<int>(cm::log::Level::error) + 1);
static_assert(static_cast<int>(link::LogLevel::debug) == static_cast<int>(cm::log::Level::debug) + 1);

std::optional<cm::log::Level> log_level(link::LogLevel level) noexcept
{
    if (level == link::LogLevel::configured || level > link::LogLevel::debug)
        return std::nullopt;
    return static_cast<cm::log::Level>(static_cast<std::uint8_t>(level) - 1);
}

Sent sent_of(link::Errc refused) noexcept
{
    // Only a link that is not open any more ends a follow: anything else (its queue full, a batch it could not encode)
    // loses that batch, counted and told in the next one.
    return refused == link::Errc::closed ? Sent::gone : Sent::dropped;
}

std::shared_ptr<LogOrders> LogOrders::create(
    const asio::any_io_executor& executor, cm::log::Log& log, std::vector<cm::log::Output> outputs, cm::log::Level configured)
{
    return std::shared_ptr<LogOrders>{new LogOrders{executor, log, std::move(outputs), configured}};
}

LogOrders::LogOrders(
    const asio::any_io_executor& executor, cm::log::Log& log, std::vector<cm::log::Output> outputs, cm::log::Level configured)
    : m_executor(executor), m_log(log), m_timer(executor), m_outputs(std::move(outputs)), m_configured(configured),
      m_follow_timer(executor)
{
    for (auto& output : m_outputs)
        output.set_level(configured);
}

LogOrders::~LogOrders()
{
    // A follow's output leaves the log (which outlives this object).
    if (m_buffer)
        m_log.remove(m_follower);
    if (m_start)
        m_log.remove(m_start_output);
}

void LogOrders::change_locked(cm::log::Level level, std::string const& text)
{
    // The level of a line is read when it is written: for this one, the outputs take what they would not.
    for (auto& output : m_outputs)
        output.set_level(std::max(level, cm::log::Level::info));
    m_log.write(cm::log::Level::info, text);
    for (auto& output : m_outputs)
        output.set_level(level);
}

link::msg::LogLevelState LogOrders::apply(const link::msg::LogLevelSet& order)
{
    auto const now = Clock::now();
    std::lock_guard const lock{m_mutex};
    ++m_generation;
    auto const wanted = log_level(order.level);
    if (!wanted || *wanted == m_configured)
    {
        if (m_ordered)
            change_locked(m_configured, std::format("log level back to {} (the configured level), by order of the centre",
                                            cm::log::to_string(m_configured)));
        m_ordered.reset();
        m_until.reset();
        m_seconds = 0;
        arm(m_generation, std::nullopt); // the timer of an order before: nothing left waiting
        return state_locked(now);
    }
    // No time said: a level raised comes down by itself after the default; one lowered (or the same) is kept.
    auto const seconds = order.seconds != link::log_order_default ? order.seconds
                         : *wanted > m_configured               ? link::log_order_default_s
                                                                : link::log_order_kept;
    m_ordered = wanted;
    change_locked(*wanted, seconds > 0 ? std::format("log level {} for {} s, by order of the centre (configured: {})",
                                             cm::log::to_string(*wanted), seconds, cm::log::to_string(m_configured))
                                       : std::format("log level {} until the next order or a restart, by order of the "
                                                     "centre (configured: {})",
                                             cm::log::to_string(*wanted), cm::log::to_string(m_configured)));
    m_seconds = seconds;
    if (seconds > 0)
        m_until = now + std::chrono::seconds{seconds};
    else
        m_until.reset();
    arm(m_generation, m_until);
    return state_locked(now);
}

void LogOrders::set_configured(cm::log::Level level)
{
    std::lock_guard const lock{m_mutex};
    if (level == m_configured)
        return;
    m_configured = level;
    if (!m_ordered)
        change_locked(level, std::format("log level {}, now the configured one", cm::log::to_string(level)));
}

void LogOrders::set_outputs(std::vector<cm::log::Output> outputs)
{
    std::lock_guard const lock{m_mutex};
    m_outputs = std::move(outputs);
    for (auto& output : m_outputs)
        output.set_level(m_ordered.value_or(m_configured));
}

void LogOrders::stop()
{
    {
        std::lock_guard const lock{m_mutex};
        m_stopped = true;
        ++m_generation; // a timer armed from now on does nothing
    }
    unfollow();
    asio::post(m_executor, [self = shared_from_this()] {
        self->m_timer.cancel();
        self->m_follow_timer.cancel();
    });
}

void LogOrders::remember_start(std::chrono::milliseconds time)
{
    {
        std::lock_guard const lock{m_follow_mutex};
        if (m_start || m_buffer)
            return;
        m_start = std::make_shared<FollowBuffer>(start_limits);
        m_start_output = m_log.add_function({.level = cm::log::Level::info,
            .pattern = FollowBuffer::pattern,
            .call = [buffer = m_start](cm::log::Level of, std::string_view line) { buffer->add(of, line); }});
    }
    asio::post(m_executor, [weak = weak_from_this(), time] {
        auto const self = weak.lock();
        if (!self)
            return;
        {
            std::scoped_lock const lock{self->m_mutex, self->m_follow_mutex};
            if (!self->m_start || self->m_stopped)
                return; // followed already
        }
        self->m_follow_timer.expires_after(time);
        self->m_follow_timer.async_wait([weak](const boost::system::error_code& error) {
            if (auto const orders = weak.lock(); orders && !error)
                orders->forget_start();
        });
    });
}

void LogOrders::forget_start()
{
    cm::log::Output output;
    {
        std::lock_guard const lock{m_follow_mutex};
        if (!m_start)
            return;
        m_start.reset();
        output = std::exchange(m_start_output, {});
    }
    m_log.remove(output);
}

link::msg::LogLevelState LogOrders::follow(cm::log::Level level, Deliver deliver)
{
    {
        std::lock_guard const lock{m_mutex};
        if (m_stopped)
            return state_locked(Clock::now()); // stopping: nothing to follow any more
    }
    unfollow(); // one before
    std::uint64_t generation = 0;
    {
        std::lock_guard const lock{m_follow_mutex};
        m_deliver = std::move(deliver);
        generation = ++m_follow_generation;
        m_carried = 0;
        m_behind = 0;
        if (m_start) // the same output goes on: no line is lost between the two, nor told twice
        {
            m_buffer = std::exchange(m_start, nullptr);
            m_follower = std::exchange(m_start_output, {});
            m_follower.set_level(level);
            m_buffer->begin(m_follow_limits, level);
        }
        else
        {
            m_buffer = std::make_shared<FollowBuffer>(m_follow_limits);
            m_follower = m_log.add_function({.level = level,
                .pattern = FollowBuffer::pattern,
                .call = [buffer = m_buffer](cm::log::Level of, std::string_view line) { buffer->add(of, line); }});
        }
    }
    arm_follow(generation);
    return state();
}

void LogOrders::unfollow()
{
    std::uint64_t generation = 0;
    {
        std::lock_guard const lock{m_follow_mutex};
        generation = m_follow_generation;
    }
    unfollow(generation);
}

void LogOrders::unfollow(std::uint64_t generation)
{
    cm::log::Output follower;
    {
        std::lock_guard const lock{m_follow_mutex};
        if (!m_buffer || generation != m_follow_generation)
            return;
        follower = std::exchange(m_follower, {});
        m_buffer.reset();
        m_deliver = nullptr;
        m_carried = 0;
        ++m_follow_generation; // the timer of the follow does nothing
    }
    m_log.remove(follower);
    asio::post(m_executor, [weak = weak_from_this()] {
        auto const self = weak.lock();
        if (!self)
            return;
        std::lock_guard const lock{self->m_follow_mutex};
        if (!self->m_buffer) // else the timer is another follow's
            self->m_follow_timer.cancel();
    });
}

bool LogOrders::following() const
{
    std::lock_guard const lock{m_follow_mutex};
    return m_buffer != nullptr;
}

void LogOrders::set_follow_limits(FollowLimits limits)
{
    std::lock_guard const lock{m_follow_mutex};
    m_follow_limits = limits; // from the next follow
}

FollowCounters LogOrders::follow_counters() const
{
    std::lock_guard const lock{m_follow_mutex};
    return m_follow_counters;
}

void LogOrders::arm_follow(std::uint64_t generation)
{
    asio::post(m_executor, [weak = weak_from_this(), generation] {
        auto const self = weak.lock();
        if (!self)
            return;
        {
            std::lock_guard const lock{self->m_follow_mutex};
            if (generation != self->m_follow_generation)
                return; // another follow (it arms), or none any more
        }
        self->m_follow_timer.expires_after(batch_interval); // a wait of a follow before is cancelled
        self->m_follow_timer.async_wait([weak, generation](const boost::system::error_code& error) {
            if (error)
                return;
            if (auto const orders = weak.lock())
                orders->flush_follow(generation);
        });
    });
}

void LogOrders::flush_follow(std::uint64_t generation)
{
    std::shared_ptr<FollowBuffer> buffer;
    Deliver deliver;
    std::uint64_t lost = 0;
    std::uint64_t lost_before = 0;
    {
        std::lock_guard const lock{m_follow_mutex};
        if (generation != m_follow_generation || !m_buffer)
            return;
        buffer = m_buffer;
        deliver = m_deliver;
        lost = std::exchange(m_carried, 0);
        // Those that found no place before the buffer: the thread of the output was too far behind.
        auto const behind = m_follower.lost();
        lost_before = behind - std::exchange(m_behind, behind);
    }
    auto [lines, dropped_here] = buffer->take();
    dropped_here += lost_before;
    lost += dropped_here;

    // In batches bounded in lines and bytes; the lines lost are told in the first.
    FollowCounters done;
    std::uint64_t dropped = 0;       // lines of batches the link could not take, and the losses they told
    std::uint64_t dropped_lines = 0; // of which lines
    bool gone = false;
    std::size_t at = 0;
    while (!gone && deliver && (at < lines.size() || lost > 0))
    {
        link::msg::LogLines batch;
        std::size_t bytes = 0;
        while (at < lines.size() && batch.lines.size() < link::limits::log_lines &&
               bytes + lines[at].text.size() <= link::limits::log_batch)
        {
            bytes += lines[at].text.size();
            batch.lines.push_back(std::move(lines[at++]));
        }
        auto const told = std::min<std::uint64_t>(lost, std::numeric_limits<std::uint32_t>::max());
        batch.lost = static_cast<std::uint32_t>(told);
        lost -= told;
        auto const count = batch.lines.size();
        switch (deliver(std::move(batch)))
        {
        case Sent::ok:
            ++done.batches;
            done.lines += count;
            break;
        case Sent::dropped:
            dropped += count + told; // told again in the next batch
            dropped_lines += count;
            break;
        case Sent::gone: gone = true; break;
        }
    }

    {
        std::lock_guard const lock{m_follow_mutex};
        m_follow_counters.batches += done.batches;
        m_follow_counters.lines += done.lines;
        m_follow_counters.lost += dropped_here + dropped_lines;
        if (generation != m_follow_generation)
            return; // unfollowed or replaced meanwhile
        m_carried += dropped + lost;
    }
    if (gone)
        return unfollow(generation); // the link closed: the centre follows again on the next one
    arm_follow(generation);
}

link::msg::LogLevelState LogOrders::state() const
{
    std::lock_guard const lock{m_mutex};
    return state_locked(Clock::now());
}

link::msg::LogLevelState LogOrders::state_locked(Clock::time_point now) const
{
    link::msg::LogLevelState out;
    out.configured = wire_level(m_configured);
    out.effective = wire_level(m_ordered.value_or(m_configured));
    out.ordered = m_ordered.has_value();
    if (out.ordered && m_until)
    {
        // Rounded up: an order that has not ended yet has at least 1 s left.
        auto const left = std::chrono::ceil<std::chrono::seconds>(std::max(*m_until - now, Clock::duration::zero()));
        out.remaining_s = static_cast<std::uint32_t>(
            std::clamp<std::int64_t>(left.count(), 1, static_cast<std::int64_t>(link::max_log_order_s)));
    }
    return out;
}

void LogOrders::arm(std::uint64_t generation, std::optional<Clock::time_point> until)
{
    asio::post(m_executor, [weak = weak_from_this(), generation, until] {
        auto const self = weak.lock();
        if (!self)
            return;
        {
            std::lock_guard const lock{self->m_mutex};
            if (generation != self->m_generation || self->m_stopped)
                return; // another order came since (it arms or disarms), or stop() cancels
        }
        if (!until)
        {
            self->m_timer.cancel(); // no deadline: nothing may keep the executor busy
            return;
        }
        self->m_timer.expires_at(*until);
        self->m_timer.async_wait([weak, generation](const boost::system::error_code& error) {
            if (error)
                return; // cancelled: a newer order, stop(), or the object goes
            if (auto const orders = weak.lock())
                orders->expire(generation);
        });
    });
}

void LogOrders::expire(std::uint64_t generation)
{
    std::lock_guard const lock{m_mutex};
    if (generation != m_generation || !m_ordered)
        return;
    m_ordered.reset();
    change_locked(m_configured, std::format("log level back to {} (the configured level): the order of {} s ended",
                                    cm::log::to_string(m_configured), m_seconds));
    m_until.reset();
    m_seconds = 0;
}

void LogOrders::serve(link::Connection& connection)
{
    std::weak_ptr<LogOrders> const weak = weak_from_this();
    connection.on<link::msg::LogLevelSet>(
        [weak](link::msg::LogLevelSet order, link::Responder<link::msg::LogLevelSet> const& responder) {
            auto const self = weak.lock();
            if (!self)
                return responder.fail(link::Errc::unavailable, "the process is stopping");
            static_cast<void>(responder.reply(self->apply(order)));
        });
    connection.on<link::msg::LogLevelQuery>(
        [weak](link::msg::LogLevelQuery, link::Responder<link::msg::LogLevelQuery> const& responder) {
            auto const self = weak.lock();
            if (!self)
                return responder.fail(link::Errc::unavailable, "the process is stopping");
            static_cast<void>(responder.reply(self->state()));
        });
    // Following the lines : they go back on this connection, while it is open.
    std::weak_ptr<link::Connection> const link = connection.weak_from_this();
    connection.on<link::msg::LogFollow>(
        [weak, link](link::msg::LogFollow order, link::Responder<link::msg::LogFollow> const& responder) {
            auto const self = weak.lock();
            if (!self)
                return responder.fail(link::Errc::unavailable, "the process is stopping");
            if (!order.follow)
            {
                self->unfollow();
                return static_cast<void>(responder.reply(self->state()));
            }
            auto const level = log_level(order.level).value_or(cm::log::Level::info);
            static_cast<void>(responder.reply(self->follow(level, [link](link::msg::LogLines&& lines) {
                auto const open = link.lock();
                if (!open)
                    return Sent::gone;
                auto const sent = open->notify(lines);
                return sent ? Sent::ok : sent_of(sent.error().code);
            })));
        });
}

} // namespace cm::supervise
