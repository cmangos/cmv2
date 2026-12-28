// SPDX-License-Identifier: MIT
// A process's side of the log level orders (LogOrders.h): applied at once, ended by themselves, replaced
// by the next one. Over the real links: the supervisor's tests.
#include <cm/supervise/LogOrders.h>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include <chrono>
#include <memory>
#include <mutex>
#include <string>

using namespace cm::supervise;
using namespace std::chrono_literals;
using cm::link::LogLevel;
using cm::log::Level;
namespace msg = cm::link::msg;

namespace
{

struct Orders
{
    boost::asio::io_context io;
    std::mutex mutex;
    std::string text;
    cm::log::Log log; // after what it writes to
    cm::log::Output output;
    std::shared_ptr<LogOrders> orders;

    Orders()
    {
        output = log.add_function({.level = Level::error, .call = [this](Level, std::string_view line) {
            std::lock_guard const lock{mutex};
            text += line;
        }});
        orders = LogOrders::create(io.get_executor(), log, {output}, Level::info);
    }

    bool said(std::string_view what)
    {
        BOOST_TEST(log.flush());
        std::lock_guard const lock{mutex};
        return text.contains(what);
    }
    [[nodiscard]] bool ordered() const { return orders->state().ordered; }

    // Runs the io_context until `done` or `limit`.
    template <class F>
    bool run_until(F done, std::chrono::milliseconds limit = 5s)
    {
        auto const until = std::chrono::steady_clock::now() + limit;
        while (!done() && std::chrono::steady_clock::now() < until)
        {
            io.restart();
            io.run_for(20ms);
        }
        return done();
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(log_orders)

BOOST_FIXTURE_TEST_CASE(an_order_applies_at_once_and_ends_by_itself, Orders)
{
    BOOST_TEST(!log.enabled(Level::debug));
    auto const reply = orders->apply(msg::LogLevelSet{LogLevel::debug, 1});
    BOOST_TEST((reply.configured == LogLevel::info));
    BOOST_TEST((reply.effective == LogLevel::debug));
    BOOST_TEST(reply.ordered);
    BOOST_TEST(reply.remaining_s == 1u);
    BOOST_TEST(log.enabled(Level::debug)); // at once, before the io_context runs
    BOOST_TEST(said("log level debug for 1 s, by order of the centre (configured: info)"));

    BOOST_TEST(run_until([&] { return !ordered(); }));
    BOOST_TEST(!log.enabled(Level::debug));
    auto const after = orders->state();
    BOOST_TEST((after.effective == LogLevel::info));
    BOOST_TEST(!after.ordered);
    BOOST_TEST(after.remaining_s == 0u);
    BOOST_TEST(said("log level back to info (the configured level): the order of 1 s ended"));
}

BOOST_FIXTURE_TEST_CASE(seconds_0_keep_it_until_the_next_order, Orders)
{
    auto const kept = orders->apply(msg::LogLevelSet{LogLevel::debug, 0});
    BOOST_TEST(kept.ordered);
    BOOST_TEST(kept.remaining_s == 0u);
    // A newer order replaces the older's end: the first one's second passes, the second holds.
    orders->apply(msg::LogLevelSet{LogLevel::warning, 1});
    BOOST_TEST(said("log level warning for 1 s")); // said before the level went down
    orders->apply(msg::LogLevelSet{LogLevel::error, 0});
    io.run_for(1500ms);
    BOOST_TEST((output.level() == Level::error));
    BOOST_TEST(orders->state().ordered);
    // `configured`, or the configured level itself: the order ends.
    auto const back = orders->apply(msg::LogLevelSet{LogLevel::configured, 0});
    BOOST_TEST(!back.ordered);
    BOOST_TEST((back.effective == LogLevel::info));
    orders->apply(msg::LogLevelSet{LogLevel::debug, 600});
    auto const same = orders->apply(msg::LogLevelSet{LogLevel::info, 600});
    BOOST_TEST(!same.ordered);
    BOOST_TEST(same.remaining_s == 0u);
    BOOST_TEST(said("log level back to info (the configured level), by order of the centre"));
}

// No time said ("a level raised comes down by itself"): the process decides. Above its configured level,
// 600 s; at or below it, kept until the next order or a restart.
BOOST_FIXTURE_TEST_CASE(without_a_time_a_raised_level_ends_and_a_lowered_one_is_kept, Orders)
{
    auto const up = orders->apply(msg::LogLevelSet{LogLevel::debug, cm::link::log_order_default});
    BOOST_TEST(up.ordered);
    BOOST_TEST(up.remaining_s == cm::link::log_order_default_s);
    BOOST_TEST(said("log level debug for 600 s"));
    auto const down = orders->apply(msg::LogLevelSet{LogLevel::warning, cm::link::log_order_default});
    BOOST_TEST(down.ordered);
    BOOST_TEST((down.effective == LogLevel::warning));
    BOOST_TEST(down.remaining_s == 0u);
    BOOST_TEST(said("log level warning until the next order or a restart"));
    io.run_for(100ms);
    BOOST_TEST((output.level() == Level::warning));
    // The configured level itself: no order holds any more.
    BOOST_TEST(!orders->apply(msg::LogLevelSet{LogLevel::info, cm::link::log_order_default}).ordered);
}

// The timer of an order never holds an executor that should end: stop() cancels it (a process stopping), and an order
// without a deadline (--keep, `configured`) cancels the one before. Without either, run() would wait 10 minutes.
BOOST_FIXTURE_TEST_CASE(an_orders_timer_never_holds_the_executor, Orders)
{
    auto const ran_out = [&] {
        io.restart();
        io.run_for(3s); // returns at once when nothing is left waiting
        return io.stopped();
    };
    auto const armed = [&] { // the order's timer set, waiting
        io.restart();
        io.poll();
    };
    orders->apply(msg::LogLevelSet{LogLevel::debug, 600});
    armed();
    orders->stop();
    BOOST_TEST(ran_out());
    BOOST_TEST(log.enabled(Level::debug)); // the level stays until the end

    auto const kept = LogOrders::create(io.get_executor(), log, {output}, Level::info);
    kept->apply(msg::LogLevelSet{LogLevel::debug, 600});
    armed();
    kept->apply(msg::LogLevelSet{LogLevel::debug, cm::link::log_order_kept});
    BOOST_TEST(ran_out());
    kept->apply(msg::LogLevelSet{LogLevel::warning, 600});
    armed();
    kept->apply(msg::LogLevelSet{LogLevel::configured, 0});
    BOOST_TEST(ran_out());
}

// Each change is a line of the log, whatever its level.
BOOST_FIXTURE_TEST_CASE(each_change_is_written_whatever_the_level, Orders)
{
    orders->set_configured(Level::warning);
    orders->apply(msg::LogLevelSet{LogLevel::error, 1});
    BOOST_TEST(said("log level error for 1 s, by order of the centre (configured: warning)"));
    BOOST_TEST(run_until([&] { return !ordered(); }));
    BOOST_TEST(said("log level back to warning (the configured level): the order of 1 s ended"));
}

BOOST_FIXTURE_TEST_CASE(the_configured_level_changes_under_an_order, Orders)
{
    auto const reply = orders->apply(msg::LogLevelSet{LogLevel::debug, 600});
    BOOST_TEST(reply.remaining_s == 600u);
    orders->set_configured(Level::warning); // `setting set log.level warning` meanwhile
    auto const state = orders->state();
    BOOST_TEST((state.configured == LogLevel::warning));
    BOOST_TEST((state.effective == LogLevel::debug));
    BOOST_TEST(state.remaining_s <= 600u);
    BOOST_TEST(state.remaining_s >= 599u);
    orders->apply(msg::LogLevelSet{LogLevel::configured, 0});
    BOOST_TEST((output.level() == Level::warning));
}

// An output that comes later (the log file) follows the order that holds, and goes back with the others.
BOOST_FIXTURE_TEST_CASE(an_output_that_comes_later_follows_the_order, Orders)
{
    orders->apply(msg::LogLevelSet{LogLevel::debug, 600});
    auto later = log.add_function({.level = Level::error, .call = [](Level, std::string_view) {}});
    orders->set_outputs({output, later});
    BOOST_TEST((later.level() == Level::debug));
    orders->apply(msg::LogLevelSet{LogLevel::configured, 0});
    BOOST_TEST((later.level() == Level::info));
    BOOST_TEST((output.level() == Level::info));
}

BOOST_AUTO_TEST_SUITE_END()
