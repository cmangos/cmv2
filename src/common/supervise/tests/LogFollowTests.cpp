// SPDX-License-Identifier: MIT
// Following a process's lines: the process's side (LogOrders::follow: an output, a bounded buffer,
// batches every 250 ms, nothing that waits) and the centre's (LogFollowers: one subscription per process for every
// console, filtered for each). Over the real links: the supervisor's tests (its services), the login service's and the node's.
#include <cm/supervise/LogFollowers.h>
#include <cm/supervise/LogOrders.h>

#include <cm/link/Text.h>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace cm::supervise;
using namespace std::chrono_literals;
using cm::link::LogLevel;
using cm::log::Level;
namespace msg = cm::link::msg;

namespace
{

struct Process
{
    boost::asio::io_context io;
    cm::log::Log log;
    cm::log::Output other; // the program's own, whose level the orders change
    std::shared_ptr<LogOrders> orders;
    std::vector<msg::LogLines> batches; // what a follow delivered
    std::atomic<int> calls{0};
    Sent answer = Sent::ok;

    Process()
    {
        other = log.add_function({.level = Level::info, .call = [](Level, std::string_view) {}});
        orders = LogOrders::create(io.get_executor(), log, {other}, Level::info);
    }

    LogOrders::Deliver deliver()
    {
        return [this](msg::LogLines&& lines) {
            ++calls;
            if (answer == Sent::ok)
                batches.push_back(std::move(lines));
            return answer;
        };
    }

    std::vector<msg::LogLine> lines() const
    {
        std::vector<msg::LogLine> out;
        for (auto const& batch : batches)
            out.insert(out.end(), batch.lines.begin(), batch.lines.end());
        return out;
    }
    std::uint64_t lost() const
    {
        std::uint64_t out = 0;
        for (auto const& batch : batches)
            out += batch.lost;
        return out;
    }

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

BOOST_AUTO_TEST_SUITE(log_follow)

// Nobody follows: nothing delivered, nothing armed (the executor has nothing to do).
BOOST_FIXTURE_TEST_CASE(nobody_follows_nothing_is_sent, Process)
{
    for (int i = 0; i < 1000; ++i)
        log.info("line {}", i);
    BOOST_TEST(!orders->following());
    io.restart();
    BOOST_TEST(io.run_for(300ms) == 0U); // no timer, no batch
    BOOST_TEST(calls.load() == 0);
    BOOST_TEST(orders->follow_counters().batches == 0U);
}

// A service speaks before its supervisor's order to follow it has come.
BOOST_FIXTURE_TEST_CASE(what_was_said_at_the_start_is_told_to_the_first_who_follows, Process)
{
    orders->remember_start();
    log.info("ready");
    log.warning("something lacks");
    orders->follow(Level::warning, deliver());
    log.info("not asked");
    log.warning("later");
    BOOST_TEST(run_until([this] { return lines().size() >= 2; }));
    BOOST_REQUIRE(lines().size() == 2U);
    BOOST_TEST(lines()[0].text == "something lacks");
    BOOST_TEST(lines()[1].text == "later");
    BOOST_TEST(lost() == 0U);
    // The next one is told nothing old.
    orders->follow(Level::info, deliver());
    log.info("now");
    BOOST_TEST(run_until([this] { return lines().size() >= 3; }));
    BOOST_TEST(lines().back().text == "now");
    BOOST_TEST(lines().size() == 3U);
}

BOOST_FIXTURE_TEST_CASE(the_start_is_forgotten_after_a_while, Process)
{
    orders->remember_start(50ms);
    log.warning("old");
    io.restart();
    io.run_for(200ms);
    BOOST_TEST(io.stopped()); // nothing waits any more
    orders->follow(Level::info, deliver());
    log.info("now");
    BOOST_TEST(run_until([this] { return !lines().empty(); }));
    BOOST_REQUIRE(lines().size() == 1U);
    BOOST_TEST(lines()[0].text == "now");
}

// A process that stops at once is not held by it.
BOOST_FIXTURE_TEST_CASE(a_start_that_is_remembered_holds_no_stop, Process)
{
    orders->remember_start();
    io.restart();
    io.run_for(20ms);
    orders->stop();
    io.restart();
    io.run_for(2s);
    BOOST_TEST(io.stopped());
}

BOOST_FIXTURE_TEST_CASE(a_follow_sends_the_lines_at_its_level_in_batches, Process)
{
    orders->set_configured(Level::debug);
    auto const state = orders->follow(Level::info, deliver());
    BOOST_TEST((state.effective == LogLevel::debug));
    BOOST_TEST(orders->following());
    auto const before = std::chrono::system_clock::now();
    log.debug("not asked");
    log.info("first");
    log.warning("second");
    log.error("third");
    BOOST_TEST(run_until([&] { return lines().size() >= 3; }));
    auto const got = lines();
    BOOST_REQUIRE_EQUAL(got.size(), 3U);
    BOOST_TEST(got[0].text == "first");
    BOOST_TEST((got[0].level == LogLevel::info));
    BOOST_TEST((got[1].level == LogLevel::warning));
    BOOST_TEST(got[2].text == "third");
    auto const ms = std::chrono::duration_cast<std::chrono::milliseconds>(before.time_since_epoch()).count();
    BOOST_TEST(got[0].time_ms >= ms);
    BOOST_TEST(got[0].time_ms < ms + 5000);
    BOOST_TEST(lost() == 0U);

    // Nothing to say: nothing sent.
    auto const sent = calls.load();
    io.restart();
    io.run_for(600ms);
    BOOST_TEST(calls.load() == sent);

    // Stopped: its output leaves the log, the timer goes.
    orders->unfollow();
    BOOST_TEST(!orders->following());
    log.info("after");
    io.restart();
    io.run_for(400ms);
    BOOST_TEST(calls.load() == sent);
}

// A follow is an output of its own: it gets the level it asks, and the others stay as they are.
BOOST_FIXTURE_TEST_CASE(following_does_not_change_the_other_outputs, Process)
{
    std::atomic<int> elsewhere{0};
    auto const file = log.add_function({.level = Level::info, .call = [&](Level, std::string_view) { ++elsewhere; }});
    BOOST_TEST(!log.enabled(Level::debug));
    auto const state = orders->follow(Level::debug, deliver());
    BOOST_TEST((state.effective == LogLevel::info));
    BOOST_TEST(log.enabled(Level::debug)); // for the one who follows
    log.debug("a detail");
    log.info("the news");
    BOOST_TEST(run_until([&] { return lines().size() >= 2; }));
    BOOST_REQUIRE_EQUAL(lines().size(), 2U);
    BOOST_TEST(lines().front().text == "a detail");
    BOOST_TEST((lines().front().level == LogLevel::debug));
    BOOST_TEST(log.flush());
    BOOST_TEST(elsewhere == 1);
    BOOST_TEST((other.level() == Level::info));
    orders->unfollow();
    BOOST_TEST(!log.enabled(Level::debug)); // nothing is prepared for nobody
    log.remove(file);
}

// A batch is bounded: many lines go in several, none over the contract's bounds; a long line is cut.
BOOST_FIXTURE_TEST_CASE(batches_are_bounded_and_long_lines_cut, Process)
{
    orders->follow(Level::info, deliver());
    for (int i = 0; i < 1500; ++i)
        log.info("line {}", i);
    log.info("{}", std::string(cm::link::limits::log_line + 100, 'z'));
    BOOST_TEST(run_until([&] { return lines().size() >= 1501; }));
    BOOST_TEST(batches.size() >= 3U);
    for (auto const& batch : batches)
    {
        BOOST_TEST(batch.lines.size() <= cm::link::limits::log_lines);
        BOOST_TEST(msg::log_text_size(batch.lines) <= cm::link::limits::log_batch);
        BOOST_TEST(cm::link::encode(batch).has_value());
    }
    auto const got = lines();
    BOOST_TEST(got[1499].text == "line 1499");
    BOOST_TEST(got[1500].text.size() == cm::link::limits::log_line);
}

// A slow follower: the buffer is full, lines are dropped and counted; a batch the link cannot take is counted too;
// both are told in the next batch. The logging thread never waits, even while the follower is stuck.
BOOST_FIXTURE_TEST_CASE(a_slow_follower_loses_lines_and_the_process_never_waits, Process)
{
    orders->set_follow_limits(FollowLimits{.lines = 100, .bytes = 1U << 20U});
    orders->follow(Level::info, deliver());
    // The executor is not run: the follower takes nothing. 10 000 lines, at the speed of the log alone.
    auto const start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10000; ++i)
        log.info("line {}", i);
    auto const took = std::chrono::steady_clock::now() - start;
    BOOST_TEST(took < 2s); // never waits for the follower (ASan included)
    BOOST_TEST(log.flush());
    BOOST_TEST(run_until([&] { return !batches.empty(); }));
    BOOST_TEST(lines().size() == 100U);
    BOOST_TEST(lost() == 9900U);

    // The link drops the next batch (its queue full): its lines are told lost in the one after.
    answer = Sent::dropped;
    for (int i = 0; i < 10; ++i)
        log.info("dropped {}", i);
    BOOST_TEST(run_until([&] { return calls.load() >= 2; }));
    answer = Sent::ok;
    log.info("after");
    BOOST_TEST(run_until([&] { return lines().size() >= 101; }));
    BOOST_TEST(lines().back().text == "after");
    BOOST_TEST(lost() == 9910U);
    BOOST_TEST(orders->follow_counters().lost == 9910U);
}

// The link gone: the follow ends by itself (the centre follows again on the next link).
BOOST_FIXTURE_TEST_CASE(a_follow_ends_with_its_link, Process)
{
    orders->follow(Level::info, deliver());
    answer = Sent::gone;
    log.info("to nowhere");
    BOOST_TEST(run_until([&] { return !orders->following(); }));
    BOOST_TEST(batches.empty());
}

// stop(): the follow ends, nothing left on the executor.
BOOST_FIXTURE_TEST_CASE(stop_ends_a_follow, Process)
{
    orders->follow(Level::info, deliver());
    orders->stop();
    BOOST_TEST(!orders->following());
    io.restart();
    io.run_for(400ms);
    BOOST_TEST(io.stopped()); // nothing waits on it
    auto const after = orders->follow(Level::info, deliver()); // stopping: refused
    static_cast<void>(after);
    BOOST_TEST(!orders->following());
}

BOOST_AUTO_TEST_SUITE_END()

// ---- The centre's side ----

namespace
{

// The processes as LogFollowers sees them: what each was asked (LogFollow), answered at once or held.
struct Centre
{
    LogFollowers followers;
    std::map<std::uint64_t, std::vector<msg::LogFollow>> asked;
    std::map<std::uint64_t, LogFollowers::Answer> held; // answers not given yet (hold = true)
    bool hold = false;
    std::map<LogFollowers::ConsoleId, std::vector<LogEvent>> events;
    std::map<LogFollowers::ConsoleId, bool> takes; // false: the console cannot take its events
    LogFollowers::ConsoleId made = 0;

    void link(std::uint64_t key, std::string name)
    {
        followers.linked(key, std::move(name), [this, key](msg::LogFollow const& order, LogFollowers::Answer answer) {
            asked[key].push_back(order);
            if (hold)
                held[key] = std::move(answer);
            else
                answer(msg::LogLevelState{LogLevel::info, LogLevel::info, false, 0});
        });
    }

    LogFollowers::ConsoleId console(Level level, std::vector<std::uint64_t> keys)
    {
        // Its id is known before add_console returns (its first events come within it): they are counted from 1.
        auto const id = std::make_shared<LogFollowers::ConsoleId>(++made);
        auto const added = followers.add_console(
            level, [keys](std::uint64_t key) { return std::ranges::find(keys, key) != keys.end(); },
            [this, id](LogEvent const& event) {
                if (takes.contains(*id) && !takes[*id])
                    return false;
                events[*id].push_back(event);
                return true;
            });
        BOOST_TEST(added == *id);
        return added;
    }

    std::size_t count(LogFollowers::ConsoleId console, LogEvent::Kind kind)
    {
        return static_cast<std::size_t>(std::ranges::count(events[console], kind, &LogEvent::kind));
    }
    std::vector<msg::LogLine> lines(LogFollowers::ConsoleId console)
    {
        std::vector<msg::LogLine> out;
        for (auto const& event : events[console])
            out.insert(out.end(), event.lines.begin(), event.lines.end());
        return out;
    }
};

msg::LogLines batch_of(std::initializer_list<std::pair<LogLevel, std::string>> lines, std::uint32_t lost = 0)
{
    msg::LogLines out;
    out.lost = lost;
    for (auto const& [level, text] : lines)
        out.lines.push_back(msg::LogLine{1, level, text});
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(log_followers)

// Two consoles on one process: one subscription, at the most detailed level asked; each console gets its own lines;
// one leaves, the level comes down; the last leaves, the process is told to stop.
BOOST_FIXTURE_TEST_CASE(two_consoles_one_subscription, Centre)
{
    link(7, "map 7");
    BOOST_TEST(asked[7].empty()); // nobody follows: nothing asked
    auto const info = console(Level::info, {7});
    BOOST_REQUIRE_EQUAL(asked[7].size(), 1U);
    BOOST_TEST(asked[7].back().follow);
    BOOST_TEST((asked[7].back().level == LogLevel::info));
    BOOST_TEST(count(info, LogEvent::Kind::followed) == 1U);

    auto const debug = console(Level::debug, {7});
    BOOST_REQUIRE_EQUAL(asked[7].size(), 2U);
    BOOST_TEST((asked[7].back().level == LogLevel::debug));
    BOOST_TEST(count(debug, LogEvent::Kind::followed) == 1U);
    BOOST_TEST(count(info, LogEvent::Kind::followed) == 1U); // told once

    followers.lines(7, batch_of({{LogLevel::debug, "detail"}, {LogLevel::info, "news"}}));
    BOOST_TEST(lines(debug).size() == 2U);
    BOOST_REQUIRE_EQUAL(lines(info).size(), 1U);
    BOOST_TEST(lines(info).front().text == "news");

    followers.remove_console(debug);
    BOOST_REQUIRE_EQUAL(asked[7].size(), 3U);
    BOOST_TEST(asked[7].back().follow);
    BOOST_TEST((asked[7].back().level == LogLevel::info));
    followers.remove_console(info);
    BOOST_REQUIRE_EQUAL(asked[7].size(), 4U);
    BOOST_TEST(!asked[7].back().follow);
    BOOST_TEST(!followers.followed_at(7).has_value());
    BOOST_TEST(followers.consoles() == 0U);
}

// A process whose link comes back (it restarted) is followed again; its consoles are told.
BOOST_FIXTURE_TEST_CASE(a_process_that_comes_back_is_followed_again, Centre)
{
    link(2, "store");
    auto const one = console(Level::info, {2});
    BOOST_REQUIRE_EQUAL(asked[2].size(), 1U);
    followers.unlinked(2);
    BOOST_TEST(count(one, LogEvent::Kind::unlinked) == 1U);
    followers.lines(2, batch_of({{LogLevel::info, "late"}})); // no link: ignored
    BOOST_TEST(lines(one).empty());
    link(2, "store");
    BOOST_REQUIRE_EQUAL(asked[2].size(), 2U);
    BOOST_TEST(asked[2].back().follow);
    BOOST_TEST(count(one, LogEvent::Kind::followed) == 2U);
    followers.lines(2, batch_of({{LogLevel::info, "again"}}));
    BOOST_TEST(lines(one).size() == 1U);
    followers.ended(2);
    BOOST_TEST(count(one, LogEvent::Kind::ended) == 1U);
}

// A group follows the processes that join it later; a process outside it is not asked.
BOOST_FIXTURE_TEST_CASE(a_group_follows_the_processes_that_join_it, Centre)
{
    auto const group = console(Level::info, {10, 11});
    link(10, "map 10");
    link(12, "map 12");
    BOOST_TEST(asked[10].size() == 1U);
    BOOST_TEST(asked[12].empty());
    link(11, "map 11");
    BOOST_TEST(asked[11].size() == 1U);
    BOOST_TEST(followers.followed_by(group).size() == 2U);
}

// A console that cannot take its events loses them, counted and told with the next lines.
BOOST_FIXTURE_TEST_CASE(a_slow_console_is_told_what_it_lost, Centre)
{
    link(3, "map 3");
    auto const slow = console(Level::info, {3});
    takes[slow] = false;
    followers.lines(3, batch_of({{LogLevel::info, "a"}, {LogLevel::info, "b"}}, 5));
    takes[slow] = true;
    followers.lines(3, batch_of({{LogLevel::info, "c"}}));
    BOOST_REQUIRE(!events[slow].empty());
    auto const& last = events[slow].back();
    BOOST_TEST(last.lines.size() == 1U);
    BOOST_TEST(last.lost == 7U); // 5 lost at the process, 2 here
}

// An answer that comes later tells the consoles then; a failure is told once.
BOOST_FIXTURE_TEST_CASE(answers_come_later_or_fail, Centre)
{
    hold = true;
    link(4, "relay 4");
    auto const one = console(Level::warning, {4});
    BOOST_TEST(count(one, LogEvent::Kind::followed) == 0U);
    held[4](msg::LogLevelState{LogLevel::info, LogLevel::info, false, 0});
    BOOST_TEST(count(one, LogEvent::Kind::followed) == 1U);
    BOOST_REQUIRE(events[one].back().state.has_value());

    link(5, "relay 5");
    auto const two = console(Level::info, {5});
    held[5](cm::unexpected(std::string{"no answer within 3 s"}));
    BOOST_TEST(count(two, LogEvent::Kind::failed) == 1U);
    BOOST_TEST(!followers.followed_at(5).has_value());
}

// A missed answer never leaves a process followed for nothing: the console gone, its next lines have it told to stop,
// once on this link; while a console still wants it, they have the follow asked again.
BOOST_FIXTURE_TEST_CASE(lines_nobody_follows_have_the_process_told_to_stop, Centre)
{
    hold = true;
    link(6, "map 6");
    auto const one = console(Level::info, {6});
    BOOST_REQUIRE_EQUAL(asked[6].size(), 1U);
    held[6](cm::unexpected(std::string{"no answer within 3 s"})); // the map applied it all the same
    BOOST_TEST(count(one, LogEvent::Kind::failed) == 1U);

    // A console still wants it: its lines have the follow asked again, and come.
    followers.lines(6, batch_of({{LogLevel::info, "late but there"}}));
    BOOST_REQUIRE_EQUAL(asked[6].size(), 2U);
    BOOST_TEST(asked[6].back().follow);
    BOOST_TEST(lines(one).size() == 1U);
    held[6](cm::unexpected(std::string{"no answer within 3 s"}));

    // The console leaves: nothing to stop that it knows of (no follow answered) ...
    followers.remove_console(one);
    BOOST_REQUIRE_EQUAL(asked[6].size(), 2U);
    // ... but the map follows: its lines have it told to stop, once.
    followers.lines(6, batch_of({{LogLevel::info, "nobody reads this"}}));
    BOOST_REQUIRE_EQUAL(asked[6].size(), 3U);
    BOOST_TEST(!asked[6].back().follow);
    followers.lines(6, batch_of({{LogLevel::info, "nor this"}}));
    BOOST_TEST(asked[6].size() == 3U);
    // A new link: told again if it still sends.
    link(6, "map 6");
    followers.lines(6, batch_of({{LogLevel::info, "again"}}));
    BOOST_TEST(asked[6].size() == 4U);
}

// A line that is not UTF-8 (a client's account name in Latin-1, a NUL) is cleaned before it travels: its batch is never
// refused by the link, and the follow goes on.
BOOST_FIXTURE_TEST_CASE(a_line_that_is_not_utf8_is_cleaned_and_the_follow_goes_on, Process)
{
    std::vector<std::string> encoded_ok;
    orders->follow(Level::info, [&](msg::LogLines&& lines) {
        if (!cm::link::encode(lines))
            return sent_of(cm::link::Errc::invalid_argument); // what the link answers to a batch it cannot encode
        for (auto const& line : lines.lines)
            encoded_ok.push_back(line.text);
        return Sent::ok;
    });
    log.info("refused {} from 10.0.0.5", "\xE9t\xE9"); // "ete" in Latin-1, as a client may send it
    log.info("{}", std::string_view{"a\0b", 3});
    log.info("after");
    BOOST_TEST(run_until([&] { return encoded_ok.size() >= 3; }));
    BOOST_REQUIRE_EQUAL(encoded_ok.size(), 3U);
    BOOST_TEST(encoded_ok[0] == "refused ?t? from 10.0.0.5");
    BOOST_TEST(encoded_ok[1] == "a?b");
    BOOST_TEST(orders->following());
    // A refusal of the link other than its end loses the batch, counted; only a closed link ends the follow.
    BOOST_TEST((sent_of(cm::link::Errc::invalid_argument) == Sent::dropped));
    BOOST_TEST((sent_of(cm::link::Errc::would_block) == Sent::dropped));
    BOOST_TEST((sent_of(cm::link::Errc::closed) == Sent::gone));
    // What a console shows of a line: no control character reaches the terminal.
    BOOST_TEST(cm::link::printable_text("a\nfake line\r\t\x1B[31m\xC2\x9B\x01\x7F\xE9 ok \xC3\xA9") ==
               "a\\nfake line\\r\\t\\e[31m\\u009B\\x01\\x7F\\xE9 ok \xC3\xA9");
}

BOOST_AUTO_TEST_SUITE_END()
