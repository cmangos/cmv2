// SPDX-License-Identifier: MIT
// The rules: the original, what is changed of it and by whom, on SQLite or on the server of CM_TEST_ENGINE ("mysql", "postgresql").
#define BOOST_TEST_MODULE cm_rules
#include <boost/test/included/unit_test.hpp>

#include "rules/Database.h"
#include "rules/Watch.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace cm;
using namespace cm::rules;

namespace
{

store::Engine engine()
{
    auto const* const given = std::getenv("CM_TEST_ENGINE");
    std::string const name = given != nullptr ? given : "sqlite";
    if (name == "sqlite")
        return store::Engine::sqlite;
    auto const found = name == "mysql" ? store::Engine::mysql : store::Engine::postgresql;
    if (cm::test::server_url(found).empty())
    {
        std::fputs("no server given for this engine: skipped\n", stderr);
        std::_Exit(77);
    }
    return found;
}

struct Base
{
    static constexpr std::int64_t realm = 1;
    cm::test::TempDir dir{"cm_rules"};
    std::unique_ptr<cm::test::ServerDatabase> server;
    store::Place place = dir / "rules.db";
    std::unique_ptr<store::Database> db;
    Author const admin{.who = Who::administrator, .name = "cyb"};
    Author const mod{.who = Who::mod, .name = "long duels"};
    Author const event{.who = Who::event, .name = "tournament"};

    Base()
    {
        if (engine() != store::Engine::sqlite)
        {
            server = std::make_unique<cm::test::ServerDatabase>(engine());
            place = server->options();
        }
        open();
    }
    void open()
    {
        db.reset();
        auto opened = open_database(place, "test", 100);
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
        db = std::make_unique<store::Database>(std::move(*opened));
    }
    [[nodiscard]] Rules rules(std::int64_t of = realm) const { return read_rules(*db, of).value(); }
    [[nodiscard]] double distance(std::int64_t of = realm) const { return rules(of).of(Rule::duel_leave_distance); }
    [[nodiscard]] std::int64_t now() const { return revision(*db).value(); }
    void set(double value, Author const& by, std::int64_t of = every_realm, Rule rule = Rule::duel_leave_distance)
    {
        BOOST_REQUIRE(change(*db, rule, of, How::sets, value, by, 200).has_value());
    }
    void times(double value, Author const& by, std::int64_t of = every_realm)
    {
        BOOST_REQUIRE(change(*db, Rule::duel_leave_distance, of, How::multiplies, value, by, 200).has_value());
    }
    void by_hand(std::string const& rule, std::string const& value)
    {
        BOOST_REQUIRE(db->exec("INSERT INTO changed (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                               "(0, 'rule', ?1, 'value', 0, ?2, 1, ?2, 0)", rule, value).has_value());
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(of_the_game, Base)

BOOST_AUTO_TEST_CASE(the_original_until_somebody_changes_it)
{
    BOOST_TEST((rules() == Rules{}));
    BOOST_TEST(distance() == 50);
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule").value().value() == static_cast<std::int64_t>(all.size()));
    auto const before = now();
    set(100.5, admin);
    BOOST_TEST(distance() == 100.5);
    BOOST_TEST(now() > before);
    BOOST_TEST(rules().of(Rule::duel_return_distance) == 40); // nothing else
    // The original is still there, and comes back.
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule WHERE rule_name = 'duel.leave_distance' AND original = 50").value().value() == 1);
    BOOST_TEST(take_back(*db, Rule::duel_leave_distance, every_realm, Who::administrator).value() == 1);
    BOOST_TEST(distance() == 50);
    auto const after = now();
    BOOST_TEST(take_back(*db, Rule::duel_leave_distance, every_realm, Who::administrator).value() == 0);
    BOOST_TEST(now() == after); // nothing changed: nobody has to read again
}

BOOST_AUTO_TEST_CASE(a_mod_then_an_administrator_then_an_event)
{
    set(60, mod);
    BOOST_TEST(distance() == 60);
    set(70, event);
    set(80, admin); // after, and yet under the event
    set(65, mod);
    BOOST_TEST(distance() == 70);
    BOOST_TEST_REQUIRE(changes(*db).value().size() == 3U); // one for each author
    BOOST_TEST(take_back(*db, event).value() == 1);
    BOOST_TEST(distance() == 80);
    BOOST_TEST(take_back(*db, admin).value() == 1);
    BOOST_TEST(distance() == 65);
    Author const other{.who = Who::mod, .name = "another"};
    set(90, other); // two mods: the last to speak
    BOOST_TEST(distance() == 90);
    set(66, mod);
    BOOST_TEST(distance() == 66);
}

// One and a half for the administrator; twice as much as long as an event lasts, and it is one and a half again.
BOOST_AUTO_TEST_CASE(an_event_multiplies_what_the_administrator_set)
{
    Author const other{.who = Who::event, .name = "week-end"};
    set(75, admin);
    times(2, event);
    BOOST_TEST(distance() == 150);
    times(1.5, other); // two at once
    BOOST_TEST(distance() == 225);
    set(80, admin); // meanwhile
    BOOST_TEST(distance() == 240);
    BOOST_TEST(take_back(*db, event).value() == 1); // whichever ends first
    BOOST_TEST(distance() == 120);
    BOOST_TEST(take_back(*db, other).value() == 1);
    BOOST_TEST(distance() == 80);
    times(100, event); // never beyond the bounds of the rule
    BOOST_TEST(distance() == 500);
}

BOOST_AUTO_TEST_CASE(for_one_realm_or_for_all)
{
    set(60, admin);
    set(70, admin, 2);
    BOOST_TEST(distance(1) == 60);
    BOOST_TEST(distance(2) == 70);
    set(61, admin); // for all, and last: the one of a realm stays its own
    BOOST_TEST(distance(1) == 61);
    BOOST_TEST(distance(2) == 70);
    set(90, mod, 1); // a mod, on one realm: under the administrator
    BOOST_TEST(distance(1) == 61);
    times(2, event, 1); // an event on one realm alone
    BOOST_TEST(distance(1) == 122);
    BOOST_TEST(distance(2) == 70);
    times(3, event); // on all the others too: not twice where it has its own
    BOOST_TEST(distance(1) == 122);
    BOOST_TEST(distance(2) == 210);
    BOOST_TEST(take_back(*db, event).value() == 2);
    BOOST_TEST(take_back(*db, Rule::duel_leave_distance, 2, Who::administrator).value() == 1);
    BOOST_TEST(distance(2) == 61);
}

BOOST_AUTO_TEST_CASE(a_mod_goes_with_all_it_changed)
{
    set(60, mod);
    set(5, mod, 3, Rule::duel_countdown);
    set(20, admin, every_realm, Rule::duel_return_time);
    BOOST_TEST(take_back(*db, mod).value() == 2);
    BOOST_TEST(distance() == 50);
    BOOST_TEST(rules(3).of(Rule::duel_countdown) == 3);
    BOOST_TEST(rules().of(Rule::duel_return_time) == 20);
}

BOOST_AUTO_TEST_CASE(an_update_brings_the_originals_and_leaves_the_changes)
{
    set(100, admin);
    // As an older version had it: another original, a rule that is no more.
    BOOST_REQUIRE(db->exec("UPDATE rule SET original = 45 WHERE rule_name = 'duel.leave_distance'").has_value());
    BOOST_REQUIRE(db->exec("INSERT INTO rule (rule_name, original, min_value, max_value, unit, description) VALUES ('old', 1, 0, 2, '', '')").has_value());
    auto const before = now();
    open();
    BOOST_TEST(now() > before);
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule WHERE original = 45").value().value() == 0);
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule").value().value() == static_cast<std::int64_t>(all.size()));
    BOOST_TEST(distance() == 100);
    auto const again = now();
    open();
    BOOST_TEST(now() == again); // the same version: nothing is written
}

BOOST_AUTO_TEST_CASE(what_is_written_by_hand_and_makes_no_sense_changes_nothing)
{
    for (std::string const value : {"far", "", "1e9", "-3", "nan", "50 yards"})
    {
        by_hand("duel.leave_distance", value);
        BOOST_TEST(distance() == 50, value);
    }
    by_hand("no.such.rule", "5");
    set(60, mod); // and does not stand in the way of what does
    BOOST_TEST(distance() == 60);
}

// Who plays by them hears of each change, and of nothing else; before the database is there, of nothing.
BOOST_AUTO_TEST_CASE(they_are_read_again_when_they_change)
{
    using namespace std::chrono_literals;
    std::mutex mutex;
    std::condition_variable heard;
    std::vector<double> told;
    std::vector<std::string> troubles;
    auto const wait_for = [&](std::size_t count) {
        std::unique_lock lock{mutex};
        return heard.wait_for(lock, 20s, [&] { return told.size() >= count; });
    };
    Watch const watch{place, 5ms,
        {.on_changes =
                [&](std::vector<Change> const& changed) {
                    std::lock_guard const lock{mutex};
                    told.push_back(final_values(changed, realm).of(Rule::duel_leave_distance));
                    heard.notify_all();
                },
            .on_trouble =
                [&](std::string const& why) {
                    std::lock_guard const lock{mutex};
                    troubles.push_back(why);
                }}};
    BOOST_TEST_REQUIRE(wait_for(1));
    set(70, admin);
    BOOST_TEST_REQUIRE(wait_for(2));
    times(2, event);
    BOOST_TEST_REQUIRE(wait_for(3));
    std::this_thread::sleep_for(50ms); // ten looks more
    std::lock_guard const lock{mutex};
    BOOST_TEST(told == (std::vector<double>{50, 70, 140}), boost::test_tools::per_element());
    BOOST_TEST(troubles.empty());
}

BOOST_AUTO_TEST_CASE(nobody_made_them_yet)
{
    using namespace std::chrono_literals;
    std::atomic<int> said = 0;
    {
        Watch const watch{store::Place{dir / "nowhere.db"}, 5ms, {.on_changes = [&](auto const&) { ++said; }, .on_trouble = [&](auto const&) { ++said; }}};
        std::this_thread::sleep_for(50ms);
    }
    BOOST_TEST(said == 0);
    BOOST_TEST(!std::filesystem::exists(dir / "nowhere.db"));
}

BOOST_AUTO_TEST_SUITE_END()
