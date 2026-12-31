// SPDX-License-Identifier: MIT
// The calendar between a store that is played here and the relays: who hears what, and an answer whatever happens.
#include "social/tests/CoreSupport.h"

#include <boost/test/unit_test.hpp>

#include <functional>
#include <utility>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
using Kind = msg::CalendarNewsKind;

namespace
{

struct Desk : World
{
    std::vector<std::pair<msg::CalendarAsk, std::function<void(std::optional<msg::CalendarDone>)>>> asked;
    bool there = true;

    Desk()
    {
        realm->calendar.set_store([this](msg::CalendarAsk const& ask, auto done) {
            if (there)
                asked.emplace_back(ask, std::move(done));
            return there;
        });
    }
    void ask(std::uint64_t session = 11, std::uint32_t who = 1)
    {
        msg::CalendarCommand command{.session = session, .account = 100 + who, .character = who, .request = {.verb = msg::CalendarVerb::remove, .event = 5}};
        realm->calendar.command({relay_a, session}, command);
    }
    static msg::CalendarNotice notice(std::vector<std::uint32_t> to, Kind kind, bool answer = false)
    {
        msg::CalendarNotice out{.to = std::move(to), .news = {}};
        out.news.kind = kind;
        out.news.answer = answer;
        return out;
    }
};

using Sessions = std::vector<std::uint64_t>;

} // namespace

BOOST_AUTO_TEST_SUITE(the_calendar)

BOOST_FIXTURE_TEST_CASE(those_who_play_hear_it, Desk)
{
    enter(map_1, player(2, 102, "Bea", {relay_b, 22}));
    ask(); // its map has not said yet that it is there
    BOOST_REQUIRE(asked.size() == 1U);
    BOOST_TEST(asked[0].first.character == 1U);
    BOOST_TEST(asked[0].first.account == 101U);
    BOOST_TEST(asked[0].first.request.event == 5U);
    BOOST_TEST(!asked[0].first.two_sides);
    asked[0].second(msg::CalendarDone{{notice({1, 2, 3}, Kind::alert), notice({3}, Kind::put_out), notice({1}, Kind::removed, true)}});
    auto const mine = a->all<msg::CalendarEvent>();
    BOOST_REQUIRE(mine.size() == 2U); // in the order of the store; nothing for who does not play
    BOOST_TEST((mine[0].news.kind == Kind::alert));
    BOOST_TEST(sessions_of(mine[0]) == Sessions{11});
    BOOST_TEST((mine[1].news.kind == Kind::removed));
    auto const hers = b->all<msg::CalendarEvent>();
    BOOST_REQUIRE(hers.size() == 1U);
    BOOST_TEST(sessions_of(hers[0]) == Sessions{22});
}

BOOST_FIXTURE_TEST_CASE(there_is_always_an_answer, Desk)
{
    auto const failures = [this] {
        auto const all = a->all<msg::CalendarEvent>();
        for (auto const& one : all)
            BOOST_TEST((one.news.error == msg::CalendarError::internal && one.news.answer));
        return all.size();
    };
    there = false;
    ask();
    BOOST_TEST(failures() == 1U);
    there = true;
    ask();
    asked[0].second(std::nullopt);
    BOOST_TEST(failures() == 2U);
    // A few at a time, for each of them.
    for (int i = 0; i < 6; ++i)
        ask();
    BOOST_TEST(failures() == 3U);
    BOOST_TEST(asked.size() == 6U);
    ask(12, 2);
    BOOST_TEST(asked.size() == 7U);
    asked[1].second(msg::CalendarDone{});
    ask();
    BOOST_TEST(asked.size() == 8U);
    // The service ends before the store answers.
    realm.reset();
    asked[2].second(msg::CalendarDone{{notice({1}, Kind::removed, true)}});
    BOOST_TEST(failures() == 3U);
}

BOOST_AUTO_TEST_SUITE_END()
