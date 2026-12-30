// SPDX-License-Identifier: MIT
// What the players write to the game masters (relay/Tickets.h), with real login, store and relay services and a map: every demand is answered,
// and each version's client is told what makes it forget a ticket that is over.
#define BOOST_TEST_MODULE cm_relay_tickets
#include <boost/test/included/unit_test.hpp>

#include "map/tests/PlayBench.h"

#include "game/client/packets/Ticket.h"

using namespace cm;
using namespace cm::map::test;
using client::TicketAnswer;
using client::TicketNews;

namespace
{

struct Desk : PlayBench
{
    explicit Desk(Bench::Wanted wanted = small()) : PlayBench(Rules{}, std::move(wanted)) {}
    static Bench::Wanted small()
    {
        Bench::Wanted out;
        out.times.ticket = 0ms;
        return out;
    }

    static std::uint32_t word(std::optional<Bytes> const& body, std::size_t at = 0)
    {
        BOOST_REQUIRE((body && body->size() >= at + 4));
        return std::uint32_t{(*body)[at]} | std::uint32_t{(*body)[at + 1]} << 8U | std::uint32_t{(*body)[at + 2]} << 16U | std::uint32_t{(*body)[at + 3]} << 24U;
    }
    static std::uint32_t write(Player& player, std::string const& text)
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_GMTICKET_CREATE, client::write_ticket_create({.category = 1, .map = 0, .x = 1, .y = 2, .z = 3, .text = text}));
        return word(player.wait_for(Opcode::SMSG_GMTICKET_CREATE));
    }
    static std::uint32_t change(Player& player, std::string const& text)
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_GMTICKET_UPDATETEXT, client::write_ticket_update({.category = 1, .text = text}));
        return word(player.wait_for(Opcode::SMSG_GMTICKET_UPDATETEXT));
    }
    static Bytes look(Player& player)
    {
        player.send(Opcode::CMSG_GMTICKET_GETTICKET);
        auto body = player.wait_for(Opcode::SMSG_GMTICKET_GETTICKET);
        BOOST_REQUIRE(body.has_value());
        return *body;
    }
    // Its text, as its client reads it; nothing: it has none.
    static std::optional<std::string> text_in(Player const& player, Bytes const& body)
    {
        if (word(body) != 6)
        {
            BOOST_TEST(word(body) == 10U);
            BOOST_TEST(body.size() == 4U);
            return std::nullopt;
        }
        std::size_t const at = player.version() == Expansion::wotlk ? 8 : 4;
        std::string const text{reinterpret_cast<char const*>(body.data() + at)};
        BOOST_TEST(body.size() == at + text.size() + 1 + 15);
        return text;
    }
    json::object ticket(Expansion version) const
    {
        auto const all = asked("ticket.list", {{"realm", realm_of(version)}}).at("tickets").as_array();
        BOOST_REQUIRE(all.size() == 1U);
        return all.at(0).as_object();
    }
    json::object asked(std::string const& name, json::object args) const
    {
        auto const result = command(admin::Service::store, name, std::move(args));
        BOOST_REQUIRE_MESSAGE(result, name << ": " << (result ? std::string{} : result.error().message));
        return result->as_object();
    }
    void close(Expansion version, std::string const& answer) const
    {
        asked("ticket.close", {{"number", ticket(version).at("id")}, {"realm", realm_of(version)}, {"answer", answer}});
    }
    static std::string line(Player& player)
    {
        auto const body = player.wait_for(Opcode::SMSG_MESSAGECHAT);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{player.version()};
        return client::read_chat_line(Opcode::SMSG_MESSAGECHAT, *body).value().text;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(tickets)

BOOST_AUTO_TEST_CASE(written_changed_given_up)
{
    Desk bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& maria = bench.in_world(version, "Maria");
            maria.send(Opcode::CMSG_GMTICKET_SYSTEMSTATUS);
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_SYSTEMSTATUS)) == 1U);
            BOOST_TEST(!Desk::text_in(maria, Desk::look(maria)).has_value());
            BOOST_TEST(Desk::change(maria, "nothing to change") == 5U);
            maria.send(Opcode::CMSG_GMTICKET_DELETETICKET);
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_DELETETICKET)) == 9U); // else its client shows an error

            BOOST_TEST(Desk::write(maria, "  \n ") == 3U);
            BOOST_TEST(Desk::write(maria, "I am stuck\nin a wall") == 2U);
            BOOST_TEST(Desk::text_in(maria, Desk::look(maria)).value_or("") == "I am stuck\nin a wall");
            BOOST_TEST(bench.ticket(version).at("character").as_string() == "Maria");
            BOOST_TEST(Desk::write(maria, "another") == 1U);
            BOOST_TEST(Desk::change(maria, "I am free") == 4U);
            BOOST_TEST(Desk::text_in(maria, Desk::look(maria)).value_or("") == "I am free");
            maria.send(Opcode::CMSG_GMTICKET_DELETETICKET);
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_DELETETICKET)) == 9U);
            BOOST_TEST(!Desk::text_in(maria, Desk::look(maria)).has_value());
            // Cut short: refused, and answered.
            maria.send(Opcode::CMSG_GMTICKET_CREATE, {1, 2, 3});
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_CREATE)) == 3U);
        }
    }
}

BOOST_AUTO_TEST_CASE(a_game_master_looks_at_it_and_closes_it)
{
    Desk bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& maria = bench.in_world(version, "Maria");
            BOOST_TEST(Desk::write(maria, "help") == 2U);
            auto const before = Desk::look(maria);
            BOOST_TEST(static_cast<int>(before.back()) == 0); // nobody has seen it
            bench.asked("ticket.assign", {{"number", bench.ticket(version).at("id")}, {"realm", realm_of(version)}, {"account", 5}});
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GM_TICKET_STATUS_UPDATE)) == static_cast<std::uint32_t>(TicketNews::changed));
            auto const seen = Desk::look(maria);
            BOOST_TEST(static_cast<int>(seen.back()) == 1);
            BOOST_TEST(static_cast<int>(seen.at(seen.size() - 2)) == 1);
            bench.close(version, {});
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GM_TICKET_STATUS_UPDATE)) == static_cast<std::uint32_t>(TicketNews::closed));
            BOOST_TEST(!Desk::text_in(maria, Desk::look(maria)).has_value());
            BOOST_TEST(Desk::write(maria, "help again") == 2U);
        }
    }
}

// At once when he is there; else as he comes back.
BOOST_AUTO_TEST_CASE(an_answer_is_read_once)
{
    Desk bench;
    std::string const answer = "In your bank." + std::string(300, '!');
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& maria = bench.in_world(version, "Maria");
            for (bool const there : {true, false})
            {
                BOOST_TEST(Desk::write(maria, "where?") == 2U);
                BOOST_TEST(Desk::text_in(maria, Desk::look(maria)).has_value());
                if (!there)
                    PlayBench::log_out(maria);
                bench.close(version, answer);
                if (!there)
                {
                    bench.enter(maria);
                    maria.send(Opcode::CMSG_GMTICKET_GETTICKET);
                }
                if (version == Expansion::wotlk)
                {
                    auto const window = maria.wait_for(Opcode::SMSG_GMTICKET_GET_RESPONSE);
                    BOOST_TEST(Desk::word(window) != 0U);
                    BOOST_TEST(Desk::word(window, 4) != 0U);
                    std::string const all{window->begin() + 8, window->end()};
                    BOOST_TEST(all == std::string("where?\0", 7) + answer + std::string(4, '\0'));
                    maria.send(Opcode::CMSG_GMTICKET_RESOLVE_RESPONSE);
                    BOOST_TEST(maria.wait_for(Opcode::SMSG_GMTICKET_RESOLVE_RESPONSE).value() == Bytes{0}, boost::test_tools::per_element());
                }
                else
                {
                    while (Desk::line(maria) != "A game master has answered your ticket:")
                        ;
                    BOOST_TEST(Desk::line(maria) == answer.substr(0, 255));
                    BOOST_TEST(Desk::line(maria) == answer.substr(255));
                }
                BOOST_REQUIRE(eventually([&] {
                    auto const all = bench.asked("ticket.list", {{"realm", realm_of(version)}, {"all", true}}).at("tickets").as_array();
                    return !all.empty() && all.back().at("state").as_string() == "closed";
                }));
                BOOST_TEST(!Desk::text_in(maria, Desk::look(maria)).has_value());
            }
        }
    }
}

// 3.3.5a: its player is not happy with the answer, and writes again.
BOOST_AUTO_TEST_CASE(more_help_is_needed)
{
    Desk bench;
    auto& maria = bench.in_world(Expansion::wotlk, "Maria");
    BOOST_TEST(Desk::write(maria, "where?") == 2U);
    bench.close(Expansion::wotlk, "There.");
    BOOST_TEST(maria.wait_for(Opcode::SMSG_GMTICKET_GET_RESPONSE).has_value());
    BOOST_TEST(Desk::write(maria, "no") == 2U);
    BOOST_TEST(Desk::text_in(maria, Desk::look(maria)).value_or("") == "no");
    BOOST_TEST(bench.ticket(Expansion::wotlk).at("text").as_string() == "no");
}

// The store is away: an error, never a silence. Once it is back, everything goes on.
BOOST_AUTO_TEST_CASE(a_store_that_does_not_answer)
{
    auto wanted = Desk::small();
    wanted.times.request = 500ms;
    Desk bench{wanted};
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& maria = bench.in_world(version, "Maria");
            bench.hold_answers(true);
            BOOST_TEST(Desk::word(Desk::look(maria)) == 0U);
            BOOST_TEST(Desk::write(maria, "help") == 3U);
            BOOST_TEST(Desk::change(maria, "help") == 5U);
            maria.send(Opcode::CMSG_GMTICKET_DELETETICKET);
            BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_DELETETICKET)) == 0U);
            if (version == Expansion::wotlk)
            {
                maria.send(Opcode::CMSG_GMTICKET_RESOLVE_RESPONSE);
                BOOST_TEST(maria.wait_for(Opcode::SMSG_GMTICKET_RESPONSE_ERROR).has_value());
            }
            bench.hold_answers(false);
            BOOST_REQUIRE(eventually([&] { return Desk::word(Desk::look(maria)) == 10U; })); // it was given up in the end
            BOOST_TEST(Desk::write(maria, "help") == 2U);
        }
    }
}

// A player does not fill the desk of the game masters.
BOOST_AUTO_TEST_CASE(one_text_at_a_time)
{
    auto wanted = Desk::small();
    wanted.times.ticket = 1h;
    Desk bench{wanted};
    auto& maria = bench.in_world(Expansion::wotlk, "Maria");
    BOOST_TEST(Desk::write(maria, "help") == 2U);
    BOOST_TEST(Desk::change(maria, "help!") == 5U);
    maria.send(Opcode::CMSG_GMTICKET_DELETETICKET);
    BOOST_TEST(Desk::word(maria.wait_for(Opcode::SMSG_GMTICKET_DELETETICKET)) == 9U);
    BOOST_TEST(Desk::write(maria, "help") == 3U);
}

BOOST_AUTO_TEST_SUITE_END()
