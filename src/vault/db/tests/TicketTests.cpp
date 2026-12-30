// SPDX-License-Identifier: MIT
// The tickets to the game masters, on SQLite or on the server of CM_TEST_ENGINE.
#include "Game.h"

#include "vault/db/Tickets.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;
using msg::TicketChange;
using msg::TicketResult;
using msg::TicketState;
using msg::TicketVerb;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::TicketResult)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::TicketState)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::vault::Handled)

namespace
{

struct Desk : Game
{
    std::int64_t maria = make("Maria").id; // of the account 7
    std::int64_t otto = make("Otto", 3, 8).id;

    msg::TicketDone open(std::int64_t who, std::string text, std::int64_t at = now, std::int64_t account = 7, std::int64_t realm = 3)
    {
        msg::TicketCreate asked;
        asked.character = static_cast<std::uint32_t>(who);
        asked.category = 2;
        asked.map = 530;
        asked.x = 1.5F;
        asked.y = -2.25F;
        asked.z = 100;
        asked.text = std::move(text);
        return open_ticket(*db, news, realm, account, asked, at).value();
    }
    msg::TicketDone edit(std::int64_t who, TicketVerb verb, std::string text = {}, std::int64_t at = now, std::int64_t account = 7)
    {
        msg::TicketEdit asked;
        asked.character = static_cast<std::uint32_t>(who);
        asked.verb = verb;
        asked.category = 4;
        asked.text = std::move(text);
        return edit_ticket(*db, news, 3, account, asked, at).value();
    }
    msg::TicketFound own(std::int64_t who, std::int64_t at = now, std::int64_t account = 7) { return own_ticket(*db, 3, account, who, at).value(); }
    Ticket ticket(std::int64_t id) { return find_ticket(*db, 3, id).value().value(); }
    std::vector<TicketChange> changes()
    {
        std::vector<TicketChange> out;
        for (auto const& one : news.tickets)
            out.push_back(one.change);
        news.tickets.clear();
        return out;
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(tickets, Desk)

BOOST_AUTO_TEST_CASE(one_open_for_each_character_its_verbs_and_its_news)
{
    auto const opened = open(maria, "stuck in a wall");
    BOOST_TEST(opened.result == TicketResult::ok);
    BOOST_TEST(opened.ticket > 0U);
    auto const again = open(maria, "still stuck");
    BOOST_TEST(again.result == TicketResult::already_open);
    BOOST_TEST(again.ticket == opened.ticket);
    BOOST_TEST((open(maria, "stuck in a wall") == opened)); // its answer was lost
    BOOST_TEST(open(maria, "x", now, 7, 2).result == TicketResult::not_found); // of another realm
    BOOST_TEST(open(maria, "x", now, 8).result == TicketResult::not_found);    // of another account
    // Nobody else changes it.
    BOOST_TEST(edit(otto, TicketVerb::text, "mine", now, 8).result == TicketResult::not_found);
    BOOST_TEST(edit(maria, TicketVerb::text, "mine", now, 8).result == TicketResult::not_found);
    BOOST_TEST(!own(maria, now, 8).found);
    BOOST_TEST(edit(maria, TicketVerb::text, "stuck under a bridge", now + 5).result == TicketResult::ok);
    auto const mine = own(maria, now + 90);
    BOOST_REQUIRE(mine.found);
    BOOST_TEST(mine.ticket.text == "stuck under a bridge");
    BOOST_TEST(mine.ticket.category == 4);
    BOOST_TEST(mine.ticket.age_s == 90U);
    BOOST_TEST(!mine.ticket.seen);
    auto const kept = ticket(opened.ticket);
    BOOST_TEST(kept.author == "Maria");
    BOOST_TEST(kept.account == 7);
    BOOST_TEST(kept.map == 530);
    BOOST_TEST(kept.y == -2.25);
    BOOST_TEST(kept.updated_at == now + 5);

    BOOST_TEST(assign_ticket(*db, news, 3, opened.ticket, 12, now + 6).value() == Handled::done);
    BOOST_TEST(note_ticket(*db, news, 3, opened.ticket, "teleported", now + 7).value() == Handled::done);
    BOOST_TEST(note_ticket(*db, news, 3, opened.ticket, "told", now + 8).value() == Handled::done);
    BOOST_TEST(own(maria).ticket.seen);
    BOOST_TEST(own(maria).ticket.assigned);
    BOOST_TEST(tickets_of(*db, 3, false, 10).value().size() == 1U);
    BOOST_TEST(close_ticket(*db, news, 3, opened.ticket, {}, now + 9).value() == Handled::done);
    BOOST_TEST(tickets_of(*db, 3, false, 10).value().empty());
    auto const closed = ticket(opened.ticket);
    BOOST_TEST(closed.state == TicketState::closed);
    BOOST_TEST(closed.assignee == 12);
    BOOST_TEST(closed.notes == "teleported\ntold");
    BOOST_TEST(closed.seen_at.value_or(0) == now + 6);
    BOOST_TEST(closed.closed_at.value_or(0) == now + 9);
    BOOST_TEST(!find_ticket(*db, 2, opened.ticket).value().has_value()); // of another realm
    BOOST_TEST(edit(maria, TicketVerb::text, "x").result == TicketResult::not_found);
    BOOST_TEST(close_ticket(*db, news, 3, opened.ticket, "x", now).value() == Handled::over);
    BOOST_TEST(close_ticket(*db, news, 2, opened.ticket, "x", now).value() == Handled::not_found);
    BOOST_TEST((changes() == std::vector{TicketChange::created, TicketChange::updated, TicketChange::taken, TicketChange::closed}));

    auto const second = open(maria, "again");
    BOOST_TEST(second.result == TicketResult::ok);
    BOOST_TEST(second.ticket > opened.ticket);
    BOOST_TEST(edit(maria, TicketVerb::abandon).result == TicketResult::ok);
    BOOST_TEST(edit(maria, TicketVerb::abandon).result == TicketResult::not_found);
    BOOST_TEST(!own(maria).found);
    BOOST_TEST((changes() == std::vector{TicketChange::created, TicketChange::abandoned}));
    // After a new start, the numbers go on.
    Game::open();
    BOOST_TEST(open(otto, "after the start", now, 8).ticket > second.ticket);
}

// Its author reads the answer once, however long after; until then he has no other ticket, and a new one says that he has read it.
BOOST_AUTO_TEST_CASE(an_answer_waits_for_who_must_read_it)
{
    auto const first = open(maria, "where is my sword?").ticket;
    BOOST_TEST(edit(maria, TicketVerb::read).result == TicketResult::not_found); // nothing to read
    BOOST_TEST(close_ticket(*db, news, 3, first, "In your bank.", now + 5).value() == Handled::done);
    auto const answered = own(maria, now + 1000);
    BOOST_REQUIRE(answered.found);
    BOOST_TEST(answered.ticket.state == TicketState::answered);
    BOOST_TEST(answered.ticket.answer == "In your bank.");
    BOOST_TEST(edit(maria, TicketVerb::text, "x").result == TicketResult::not_found);
    BOOST_TEST(edit(maria, TicketVerb::abandon).result == TicketResult::not_found);
    BOOST_TEST(tickets_of(*db, 3, false, 10).value().empty()); // nothing for a game master to do
    BOOST_TEST(edit(maria, TicketVerb::read, {}, now + 1001).result == TicketResult::ok);
    BOOST_TEST(!own(maria).found);
    BOOST_TEST(ticket(first).closed_at.value_or(0) == now + 1001);
    BOOST_TEST(ticket(first).answer == "In your bank.");

    auto const second = open(maria, "it is not there").ticket;
    BOOST_TEST(close_ticket(*db, news, 3, second, "Look again.", now).value() == Handled::done);
    auto const third = open(maria, "it is not there").ticket; // the same words, and another ticket
    BOOST_TEST(third > second);
    BOOST_TEST(ticket(second).state == TicketState::closed);
    BOOST_TEST(own(maria).ticket.ticket == third);
    // An answer that a game master takes back: it is closed, and nothing is read.
    BOOST_TEST(close_ticket(*db, news, 3, third, "Wrong player", now).value() == Handled::done);
    BOOST_TEST(close_ticket(*db, news, 3, third, {}, now).value() == Handled::done);
    BOOST_TEST(!own(maria).found);
}

BOOST_AUTO_TEST_CASE(the_wait_is_that_of_the_oldest)
{
    open(otto, "first", now, 8);
    open(maria, "second", now + 600);
    BOOST_TEST(own(maria, now + 700).ticket.oldest_age_s == 700U);
    BOOST_TEST(own(maria, now + 700).ticket.age_s == 100U);
    BOOST_TEST(own(maria, now).ticket.age_s == 0U); // a clock that was set back
    auto const all = tickets_of(*db, 3, false, 10).value();
    BOOST_REQUIRE(all.size() == 2U);
    BOOST_TEST(all[0].author == "Otto");
    BOOST_TEST(tickets_of(*db, 3, false, 1).value().size() == 1U);
}

BOOST_AUTO_TEST_CASE(nobody_fills_the_database)
{
    for (int i = 0; i < 20; ++i)
    {
        BOOST_TEST(open(maria, "help " + std::to_string(i)).result == TicketResult::ok);
        BOOST_TEST(edit(maria, TicketVerb::abandon).result == TicketResult::ok);
    }
    BOOST_TEST(count("gm_ticket") == 1);
    auto const last = open(maria, std::string(4000, 'x')).ticket;
    BOOST_TEST(ticket(last).text.size() == 4000U);
    std::string const line(1000, 'n');
    for (int i = 0; i < 15; ++i)
        BOOST_TEST(note_ticket(*db, news, 3, last, line, now).value() == Handled::done);
    BOOST_TEST(note_ticket(*db, news, 3, last, line, now).value() == Handled::too_long);
    BOOST_TEST(ticket(last).notes.size() == 15'014U);
}

// Deleted, it writes nothing more, and the game masters still read what it wrote; erased, nothing is left.
BOOST_AUTO_TEST_CASE(of_a_character_that_is_gone)
{
    auto const id = open(maria, "help").ticket;
    BOOST_REQUIRE(delete_character(*db, news, 3, maria, now).has_value());
    BOOST_TEST(!own(maria).found);
    BOOST_TEST(edit(maria, TicketVerb::text, "x").result == TicketResult::not_found);
    BOOST_TEST(open(maria, "x").result == TicketResult::not_found);
    BOOST_TEST(ticket(id).text == "help");
    BOOST_REQUIRE(db->exec("DELETE FROM character_identity WHERE character_id = ?", maria).has_value());
    BOOST_TEST(count("gm_ticket") == 0);
}

BOOST_AUTO_TEST_SUITE_END()
