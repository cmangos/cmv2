// SPDX-License-Identifier: MIT
// A process's side of the orders its log gets from elsewhere: LogLevelSet and LogLevelQuery, answered the same way by every
// process that gets them (a service of the centre from the supervisor; a node, a relay, a map from the login service; the
// supervisor itself, from its own command line).
//
// What an order changes is the level of the outputs it was given: the screen and the file of the program. The others (a file of
// errors, someone who follows) keep theirs.
//   - an order applies at once, without a restart; after its seconds it ends by itself (a timer on the executor given) and the
//     outputs are back at the configured level (a setting, or the launch block's line); seconds 0: until the next order or a
//     restart; no time said (log_order_default): 600 s for a level above the configured one, kept for one at or below it. An
//     order that names the configured level (or `configured`) ends the one before. A restart always starts at the configured
//     level: nothing is kept;
//   - the reply, the same as a query's: the configured level, the effective one, whether an order holds it, and the seconds it
//     has left;
//   - each change is a line in these outputs, whatever their level, so that a reader of the file knows why its lines changed;
//   - stop() at the process's stop: the timer of an order never holds an executor that should end.
//
// And following its lines: LogFollow on the same connections. A follow is one more output of the log, at the level asked: the
// others do not change. Its lines go to a bounded buffer; every batch_interval the executor sends what it holds, in LogLines
// (bounded in lines and bytes), on the connection the follow came by. A buffer that is full drops the line and counts it; a
// batch the link cannot queue (its stream queue full) is counted too: both are told in the next batch's `lost`. Nothing ever
// waits for the follower. The follow ends with a LogFollow that stops it, with the connection, or at stop().
//
//     auto orders = cm::supervise::LogOrders::create(io.get_executor(), log, {screen, file}, Level::info);
//     orders->serve(*connection);           // on every connection the orders come by
//
// Thread safe.
#pragma once

#include <cm/link/Connection.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/object.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cm::supervise
{

// A level of the log on the wire, and back.
[[nodiscard]] link::LogLevel wire_level(cm::log::Level level) noexcept;
// Nothing for `configured`.
[[nodiscard]] std::optional<cm::log::Level> log_level(link::LogLevel level) noexcept;

// A state as the administration shows it: {"configured":"info","effective":"debug","ordered":true,"remaining_s":600}.
// Inline: only the programs that administer link Boost.JSON.
[[nodiscard]] inline boost::json::object log_state_json(const link::msg::LogLevelState& state)
{
    return boost::json::object{{"configured", link::to_string(state.configured)},
                               {"effective", link::to_string(state.effective)},
                               {"ordered", state.ordered},
                               {"remaining_s", static_cast<std::int64_t>(state.remaining_s)}};
}

// Where a follow's batches go (LogOrders::follow): `ok`, sent; `dropped`, not sent this time (the link's queue full:
// counted as lost in the next batch); `gone`, nowhere to send any more (the link closed): the follow ends.
enum class Sent : std::uint8_t
{
    ok,
    dropped,
    gone,
};

// What a refusal of the link means for a follow: `closed` (the link is gone), the follow ends; anything else (its
// queue full, a batch it could not encode), that batch is lost, counted and told in the next one.
[[nodiscard]] Sent sent_of(link::Errc refused) noexcept;

// How much a follow keeps between two batches; past either, a line is dropped and counted.
struct FollowLimits
{
    std::size_t lines = 4096;
    std::size_t bytes = std::size_t{1} << 20U;
};

// What a follow did, since the object was made.
struct FollowCounters
{
    std::uint64_t batches = 0; // LogLines sent
    std::uint64_t lines = 0;   // lines in them
    std::uint64_t lost = 0;    // lines lost: the buffer full, or a batch dropped
};

class LogOrders : public std::enable_shared_from_this<LogOrders>
{
public:
    using Deliver = std::function<Sent(link::msg::LogLines&&)>;
    static constexpr std::chrono::milliseconds batch_interval{250};

    // `outputs`: those whose level the orders change, set to `configured` here. `log` must outlive the object (and the
    // connections it serves).
    [[nodiscard]] static std::shared_ptr<LogOrders> create(const boost::asio::any_io_executor& executor,
        cm::log::Log& log, std::vector<cm::log::Output> outputs, cm::log::Level configured);
    LogOrders(const LogOrders&) = delete;
    LogOrders& operator=(const LogOrders&) = delete;
    ~LogOrders();

    // Applies an order (from any thread); its reply.
    link::msg::LogLevelState apply(const link::msg::LogLevelSet& order);
    [[nodiscard]] link::msg::LogLevelState state() const;
    // The configured level changed (`cm setting set log.level ...`): applied now, or when the order that holds ends.
    void set_configured(cm::log::Level level);
    // Other outputs from now on, put at the level the ones before had (a log file that opens once its place is known).
    void set_outputs(std::vector<cm::log::Output> outputs);
    // Answers LogLevelSet and LogLevelQuery on this connection (with its other handlers: when it opens).
    void serve(link::Connection& connection);
    // The process stops: the timer of an order is cancelled (nothing left waiting on the executor, which may then
    // end), and none is armed again; a follow ends. The level ordered stays until the end.
    void stop();

    // Follows the log's lines at `level` or more important: batches to `deliver`, from the executor, every
    // batch_interval (none while there is nothing to say). Replaces a follow before. Its reply: the level's state.
    // `serve` does it for a LogFollow, delivering on its connection; the supervisor does it for its own log.
    link::msg::LogLevelState follow(cm::log::Level level, Deliver deliver);
    void unfollow();
    // What the process says before anyone follows it is kept for this long, and told to the first who does: a service says what
    // matters most in its first instants, before its supervisor's order to follow it has come.
    static constexpr std::chrono::milliseconds start_time{10'000};
    static constexpr FollowLimits start_limits{.lines = 256, .bytes = std::size_t{1} << 16U};
    void remember_start(std::chrono::milliseconds time = start_time);
    [[nodiscard]] bool following() const;
    void set_follow_limits(FollowLimits limits);
    [[nodiscard]] FollowCounters follow_counters() const;

private:
    class FollowBuffer;

    using Clock = std::chrono::steady_clock;

    LogOrders(const boost::asio::any_io_executor& executor, cm::log::Log& log, std::vector<cm::log::Output> outputs,
        cm::log::Level configured);
    // Under m_mutex: the outputs at `level`, and `text` written in them at whatever level.
    void change_locked(cm::log::Level level, std::string const& text);
    void forget_start();
    void unfollow(std::uint64_t generation); // that follow, if it is still there
    [[nodiscard]] link::msg::LogLevelState state_locked(Clock::time_point now) const; // under m_mutex
    // On the executor: the timer set to `until`, or cancelled (nothing).
    void arm(std::uint64_t generation, std::optional<Clock::time_point> until);
    void expire(std::uint64_t generation);
    // On the executor: the next batch in batch_interval, while `generation` is the follow's.
    void arm_follow(std::uint64_t generation);
    void flush_follow(std::uint64_t generation);

    boost::asio::any_io_executor m_executor;
    cm::log::Log& m_log;
    // Used on m_executor only, without a strand: the executors that run it (a service's runtime, a node's, a relay's,
    // a map's, the supervisor's) have one thread each.
    boost::asio::steady_timer m_timer;

    mutable std::mutex m_mutex;
    std::vector<cm::log::Output> m_outputs;
    cm::log::Level m_configured;
    std::optional<cm::log::Level> m_ordered; // an order holds it
    std::uint64_t m_generation = 0;   // one per order: a timer of an older one does nothing
    std::optional<Clock::time_point> m_until; // the order's end; nothing: none, or until the next order
    std::uint32_t m_seconds = 0;              // the order's, for the log line at its end
    bool m_stopped = false;                   // stop(): no timer any more

    // Following (under m_follow_mutex; the timer on m_executor only, like m_timer).
    boost::asio::steady_timer m_follow_timer;
    mutable std::mutex m_follow_mutex;
    std::shared_ptr<FollowBuffer> m_buffer; // while following: what the output fills
    cm::log::Output m_follower;             // its output in the log
    std::shared_ptr<FollowBuffer> m_start; // remember_start(), until a follow takes it or its time ends
    cm::log::Output m_start_output;
    Deliver m_deliver;
    std::uint64_t m_follow_generation = 0; // one per follow and unfollow: the timer of an older one stops
    std::uint64_t m_behind = 0;            // of the lines the output lost, those counted already
    std::uint64_t m_carried = 0;           // lines lost in batches the link dropped, told in the next one
    FollowLimits m_follow_limits;
    FollowCounters m_follow_counters;
};

} // namespace cm::supervise
