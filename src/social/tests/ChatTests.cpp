// SPDX-License-Identifier: MIT
// A whisper: who may say it, who hears it, what its author is answered.
#include <boost/test/unit_test.hpp>

#include "CoreSupport.h"

#include "social/core/Chat.h"

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;

namespace
{

struct Fixture : World
{
    Chat& chat = realm->chat;

    Fixture()
    {
        // Maria (relay A, session 77) and Bob (relay B, session 12).
        enter(map_1, player(4211, 12, "Maria", {relay_a, 77}));
        enter(map_2, player(4212, 13, "Bob", {relay_b, 12}));
    }

    static msg::ChatSend whisper(std::uint64_t session, std::uint32_t account, std::uint32_t guid, std::string to,
                                 std::string text, std::uint32_t language = 7)
    {
        return msg::ChatSend{session, account, guid, msg::ChatType::whisper, language, 0, std::move(to), std::move(text)};
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(chat)

BOOST_FIXTURE_TEST_CASE(a_whisper_reaches_its_receiver_and_informs_its_sender, Fixture)
{
    chat.on_chat(relay_a, whisper(77, 12, 4211, "bob", "hello", 7), now);
    auto const to_bob = b->all<msg::ChatEvent>();
    BOOST_REQUIRE(to_bob.size() == 1u);
    BOOST_TEST((to_bob[0].type == msg::ChatEventType::whisper));
    BOOST_TEST(sessions_of(to_bob[0]) == std::vector<std::uint64_t>{12});
    BOOST_TEST(to_bob[0].sender.guid == 4211u);
    BOOST_TEST(to_bob[0].sender.name == "Maria");
    BOOST_TEST(to_bob[0].text == "hello");
    BOOST_TEST(to_bob[0].language == 0u); // always universal
    auto const to_maria = a->all<msg::ChatEvent>();
    BOOST_REQUIRE(to_maria.size() == 1u);
    BOOST_TEST((to_maria[0].type == msg::ChatEventType::whisper_inform));
    BOOST_TEST(sessions_of(to_maria[0]) == std::vector<std::uint64_t>{77});
    BOOST_TEST(to_maria[0].sender.guid == 4212u);
    BOOST_TEST(to_maria[0].text == "hello");
    BOOST_TEST(chat.counters().whispers == 1u);
}

BOOST_FIXTURE_TEST_CASE(unknown_names_are_not_found, Fixture)
{
    chat.on_chat(relay_a, whisper(77, 12, 4211, "nOBODY", "hello"), now);
    auto const notices = a->all<msg::SystemEvent>();
    BOOST_REQUIRE(notices.size() == 1u);
    BOOST_TEST((notices[0].kind == msg::SystemKind::player_not_found));
    BOOST_TEST(notices[0].name == "nOBODY"); // as it was typed
    BOOST_TEST(b->sent.empty());
    BOOST_TEST(chat.counters().not_found == 1u);
}

BOOST_FIXTURE_TEST_CASE(factions_and_game_masters, Fixture)
{
    auto horde = player(4214, 15, "Grom", {relay_b, 13});
    horde.facts.faction = link::Faction::horde;
    enter(map_2, horde);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Grom", "hi"), now);
    BOOST_TEST((a->all<msg::SystemEvent>().at(0).kind == msg::SystemKind::wrong_faction));
    BOOST_TEST(b->sent.empty());

    // A realm that lets the factions talk.
    realm->rules.set_shared(Together::whisper);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Grom", "hi"), now);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
    realm->rules.shared = 0;

    // A game master always may; a game master who refuses whispers is not found by players.
    set_account(15, 2);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Grom", "hi"), now);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 2u);
    horde.facts.accepts_whispers = false;
    enter(map_2, horde);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Grom", "hi"), now);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 2u);
    BOOST_TEST((a->all<msg::SystemEvent>().back().kind == msg::SystemKind::player_not_found));
    // ... but another game master reaches it.
    set_account(12, 1);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Grom", "hi"), now);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 3u);
}

BOOST_FIXTURE_TEST_CASE(a_muted_sender_and_a_language_it_does_not_speak, Fixture)
{
    set_account(12, 0, 90s, now);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi"), now + 30s);
    auto notices = a->all<msg::SystemEvent>();
    BOOST_REQUIRE(notices.size() == 1u);
    BOOST_TEST((notices[0].kind == msg::SystemKind::muted));
    BOOST_TEST(notices[0].remaining_ms == 60'000u);
    // Addons are not muted.
    chat.on_addon(relay_a, msg::AddonSend{77, 12, 4211, msg::ChatType::whisper, "Bob", raw("DBM\tsync")}, now + 30s);
    BOOST_TEST(b->all<msg::AddonEvent>().size() == 1u);
    // The mute ends.
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi"), now + 91s);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
    // Orcish (1) is not one of Maria's languages, Common (7) is. The one that all understand (0) is no player's.
    for (std::uint32_t const language : {1u, 0u})
    {
        a->sent.clear();
        chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi", language), now + 91s);
        BOOST_REQUIRE(a->all<msg::SystemEvent>().size() == 1u);
        BOOST_TEST((a->all<msg::SystemEvent>()[0].kind == msg::SystemKind::language_not_known));
        BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
    }
    set_account(12, 1);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi", 0), now + 91s);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 2u);
}

// What the relay says of an account counts from then on.
BOOST_FIXTURE_TEST_CASE(an_account_that_changes_is_known_at_once, Fixture)
{
    set_account(12, 0, 90s, now);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi"), now + 30s);
    BOOST_TEST(b->all<msg::ChatEvent>().empty());
    set_account(12, 0, 0s, now + 31s);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi"), now + 31s);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
}

BOOST_FIXTURE_TEST_CASE(tags_and_away_messages, Fixture)
{
    auto maria = player(4211, 12, "Maria", {relay_a, 77});
    maria.facts.gm_badge = true;
    maria.facts.dnd = true;
    enter(map_1, maria);
    auto bob = player(4212, 13, "Bob", {relay_b, 12});
    bob.facts.afk = true;
    bob.facts.away_message = "back in 5";
    enter(map_2, bob);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", "hi"), now);
    auto const to_bob = b->all<msg::ChatEvent>();
    BOOST_REQUIRE(to_bob.size() == 1u);
    BOOST_TEST(to_bob[0].sender.gm);
    BOOST_TEST(to_bob[0].sender.dnd);
    BOOST_TEST(!to_bob[0].sender.afk);
    auto const to_maria = a->all<msg::ChatEvent>();
    BOOST_REQUIRE(to_maria.size() == 2u);
    BOOST_TEST((to_maria[0].type == msg::ChatEventType::whisper_inform));
    BOOST_TEST((to_maria[1].type == msg::ChatEventType::afk));
    BOOST_TEST(to_maria[1].text == "back in 5");
    BOOST_TEST(to_maria[1].sender.guid == 4212u);
    // An addon whisper gets neither inform nor away message.
    a->sent.clear();
    chat.on_addon(relay_a, msg::AddonSend{77, 12, 4211, msg::ChatType::whisper, "Bob", raw("DBM\t\xEB\xC7\xFF")}, now);
    BOOST_TEST(a->sent.empty());
    BOOST_TEST((b->all<msg::AddonEvent>().at(0).text == raw("DBM\t\xEB\xC7\xFF"))); // not a byte is another
}

BOOST_FIXTURE_TEST_CASE(texts_are_cut_and_empty_ones_dropped, Fixture)
{
    std::string long_text;
    for (int i = 0; i < 300; ++i)
        long_text += "é";
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", long_text), now);
    BOOST_TEST(b->all<msg::ChatEvent>().at(0).text.size() == 255u * 2);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "Bob", ""), now);
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
    BOOST_TEST(chat.counters().empty == 1u);
}

BOOST_FIXTURE_TEST_CASE(a_relay_speaks_only_for_its_own_sessions, Fixture)
{
    // Relay B claims Maria's session, a wrong account: they wait, then chat_unavailable.
    chat.on_chat(relay_b, whisper(77, 12, 4211, "Bob", "spoof"), now);
    chat.on_chat(relay_a, whisper(77, 99, 4211, "Bob", "spoof"), now);
    BOOST_TEST(chat.waiting() == 2u);
    chat.tick(now + 1s);
    BOOST_TEST(chat.waiting() == 2u);
    chat.tick(now + 3s);
    BOOST_TEST(chat.waiting() == 0u);
    BOOST_TEST(chat.counters().wait_expired == 2u);
    BOOST_TEST(b->all<msg::ChatEvent>().empty());
    auto const to_b = b->all<msg::SystemEvent>();
    BOOST_REQUIRE(to_b.size() == 1u);
    BOOST_TEST((to_b[0].kind == msg::SystemKind::chat_unavailable));
    BOOST_TEST(sessions_of(to_b[0]) == std::vector<std::uint64_t>{77});
}

BOOST_FIXTURE_TEST_CASE(a_message_before_its_entry_waits_for_it, Fixture)
{
    // Carl's client speaks before his map announces him: his messages wait, in order, then go.
    chat.on_chat(relay_a, whisper(5, 16, 4215, "Bob", "first"), now);
    chat.on_chat(relay_a, whisper(5, 16, 4215, "Bob", "second"), now);
    BOOST_TEST(chat.waiting() == 2u);
    BOOST_TEST(b->sent.empty());
    enter(map_1, player(4215, 16, "Carl", {relay_a, 5}));
    BOOST_TEST(chat.waiting() == 0u);
    auto const to_bob = b->all<msg::ChatEvent>();
    BOOST_REQUIRE(to_bob.size() == 2u);
    BOOST_TEST(to_bob[0].text == "first");
    BOOST_TEST(to_bob[1].text == "second");
    BOOST_TEST(chat.counters().wait_resolved == 2u);

    // The bound: beyond it, chat_unavailable at once.
    for (int i = 0; i < 101; ++i)
        chat.on_chat(relay_a, whisper(6, 17, 4216, "Bob", "x"), now);
    BOOST_TEST(chat.waiting() == 100u);
    BOOST_TEST(chat.counters().wait_overflow == 1u);
    // Its relay leaves: they are dropped.
    chat.relay_gone(relay_a);
    BOOST_TEST(chat.waiting() == 0u);
    BOOST_TEST(chat.counters().wait_dropped == 100u);
}

BOOST_AUTO_TEST_SUITE_END()
