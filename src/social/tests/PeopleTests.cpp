// SPDX-License-Identifier: MIT
// Friends and ignored, with a store in memory; what the ignored are spared; who is there; announcements.
#include <boost/test/unit_test.hpp>

#include "CoreSupport.h"

#include "social/core/Chat.h"
#include "social/core/Names.h"
#include "social/core/People.h"

#include <format>
#include <functional>
#include <algorithm>
#include <map>
#include <optional>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;

namespace
{

// The store's side of the contacts, in memory: the characters of the realm (name, faction) and their rows.
struct FakeStore
{
    struct Character
    {
        std::string name;
        link::Faction faction = link::Faction::alliance;
    };
    std::map<std::uint32_t, Character> characters;
    std::map<std::uint32_t, std::map<std::uint32_t, msg::StoredContact>> rows;
    std::vector<std::pair<msg::ContactWrite, std::function<void(std::optional<msg::ContactWritten>)>>> writes;
    bool up = true;

    msg::ContactsLoaded load(msg::ContactsLoad const& asked)
    {
        msg::ContactsLoaded out;
        for (auto const guid : asked.characters)
        {
            msg::ContactList list{guid, characters.contains(guid), {}};
            for (auto const& [id, row] : rows[guid])
                list.contacts.push_back(row);
            out.lists.push_back(std::move(list));
        }
        return out;
    }

    msg::ContactWritten apply(msg::ContactWrite const& w)
    {
        auto contact = w.contact;
        if (contact == 0)
        {
            for (auto const& [guid, c] : characters)
                if (name_key(c.name) == name_key(w.name))
                    contact = guid;
        }
        if (contact == 0 || !characters.contains(contact))
            return {msg::ContactWriteStatus::not_found, {}};
        if (contact == w.character)
            return {msg::ContactWriteStatus::self, {}};
        auto const& who = characters.at(contact);
        if (w.same_faction && w.verb == msg::ContactWriteVerb::set_friend &&
            who.faction != characters.at(w.character).faction)
            return {msg::ContactWriteStatus::wrong_faction, {}};
        auto& row = rows[w.character][contact];
        row.guid = contact;
        row.name = who.name;
        row.faction = who.faction;
        switch (w.verb)
        {
        case msg::ContactWriteVerb::set_friend:
            row.flags |= msg::contact_flag::friend_;
            row.note = w.note;
            break;
        case msg::ContactWriteVerb::clear_friend:
            row.flags &= static_cast<std::uint8_t>(~msg::contact_flag::friend_);
            row.note.clear();
            break;
        case msg::ContactWriteVerb::set_note: row.note = w.note; break;
        case msg::ContactWriteVerb::set_ignore: row.flags |= msg::contact_flag::ignored; break;
        case msg::ContactWriteVerb::clear_ignore:
            row.flags &= static_cast<std::uint8_t>(~msg::contact_flag::ignored);
            break;
        }
        auto const out = row;
        if (row.flags == 0)
            rows[w.character].erase(contact);
        return {msg::ContactWriteStatus::done, out};
    }
};

struct Fixture : World
{
    std::map<std::uint32_t, std::string> guilds;
    People& people = realm->people;
    Chat& chat = realm->chat;
    FakeStore store;

    Fixture()
    {
        people.set_guild_names([this](std::uint32_t guid) {
            auto const it = guilds.find(guid);
            return it == guilds.end() ? std::string{} : it->second;
        });
        people.set_store([this](msg::ContactWrite const& w, std::function<void(std::optional<msg::ContactWritten>)> done) {
            if (!store.up)
                return false;
            BOOST_TEST(w.realm == 1u);
            store.writes.emplace_back(w, std::move(done));
            return true;
        });
        people.contacts().connected();
        store.characters = {{4211, {"Maria", link::Faction::alliance}},
                            {4212, {"Bob", link::Faction::alliance}},
                            {4213, {"Zug", link::Faction::horde}},
                            {4214, {"Offline", link::Faction::alliance}}};
    }

    void enter(msg::PlayerPresence const& p) { World::enter(map_1, p); }
    // the store answers every load asked.
    void serve_loads()
    {
        while (auto load = people.contacts().next_load(now))
        {
            std::vector<std::uint32_t> ready;
            people.contacts().loaded(*load, store.load(*load), ready);
            realm->lists_came(ready, now);
        }
    }
    // the store answers every write sent.
    void serve_writes()
    {
        auto writes = std::move(store.writes);
        store.writes.clear();
        for (auto& [w, done] : writes)
            done(store.apply(w));
    }
    void contact(std::uint64_t relay, std::uint64_t session, std::uint32_t account, std::uint32_t guid,
                 msg::ContactVerb verb, std::string name, std::string note = {})
    {
        chat.on_contact(relay, msg::ContactCommand{session, account, guid, verb, 0, std::move(name), std::move(note)},
                        now);
    }
    static msg::ChatSend whisper(std::uint64_t session, std::uint32_t account, std::uint32_t guid, std::string to,
                                 std::string text)
    {
        return msg::ChatSend{session, account, guid, msg::ChatType::whisper, 7, 0, std::move(to), std::move(text)};
    }
    static msg::WhoQuery maria_query()
    {
        msg::WhoQuery out;
        out.session = 77;
        out.account = 12;
        out.character = 4211;
        return out;
    }
    msg::ContactEvent last_contact(RecordingPort const& port) const
    {
        auto const all = port.all<msg::ContactEvent>();
        BOOST_REQUIRE(!all.empty());
        return all.back();
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(people)

BOOST_FIXTURE_TEST_CASE(the_list_is_loaded_at_entry_and_a_command_waits_for_it, Fixture)
{
    store.rows[4211][4212] = msg::StoredContact{4212, "Bob", link::Faction::alliance, msg::contact_flag::friend_, "tank"};
    store.rows[4211][4214] = msg::StoredContact{4214, "Offline", link::Faction::alliance, msg::contact_flag::ignored, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    // The client asks its list at once: it waits for the load.
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::list, {});
    BOOST_TEST(a->all<msg::ContactEvent>().empty());
    serve_loads();
    auto const list = last_contact(*a);
    BOOST_TEST((list.kind == msg::ContactEventKind::list));
    BOOST_REQUIRE(list.contacts.size() == 2u);
    BOOST_TEST(list.contacts[0].name == "Bob");
    BOOST_TEST(list.contacts[0].online);
    BOOST_TEST(list.contacts[0].note == "tank");
    BOOST_TEST(list.contacts[0].level == 70u);
    BOOST_TEST(list.contacts[1].flags == msg::contact_flag::ignored);
    BOOST_TEST(!list.contacts[1].online);
}

BOOST_FIXTURE_TEST_CASE(add_remove_and_note_go_through_the_store_and_are_checked_first, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    serve_loads();
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "bob", "healer");
    BOOST_REQUIRE(store.writes.size() == 1u);
    BOOST_TEST(a->all<msg::ContactEvent>().empty()); // answered after the store
    serve_writes();
    auto added = last_contact(*a);
    BOOST_TEST((added.result == msg::ContactResult::friend_added));
    BOOST_REQUIRE(added.contacts.size() == 1u);
    BOOST_TEST(added.contacts[0].online);
    BOOST_TEST(added.contacts[0].note == "healer");
    // Checked without a write: oneself, already there, unknown in the list.
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "BOB");
    auto const already = last_contact(*a);
    BOOST_TEST((already.result == msg::ContactResult::already_friend));
    BOOST_TEST(already.name == "Bob");
    BOOST_REQUIRE(already.contacts.size() == 1u); // its client names it by its GUID
    BOOST_TEST(already.contacts[0].guid == 4212u);
    BOOST_TEST(already.contacts[0].note == "healer");
    BOOST_TEST(already.contacts[0].online);
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "maria");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::self));
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::remove_ignore, "bob");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::not_ignored));
    BOOST_TEST(store.writes.empty());
    // A name the store does not know.
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "nobody");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::not_found));
    BOOST_TEST(last_contact(*a).name == "Nobody");
    // The note, then the removal.
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::set_note, "bob", "tank now");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::note_set));
    BOOST_TEST(store.rows[4211][4212].note == "tank now");
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::remove_friend, "bob");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::friend_removed));
    BOOST_TEST(people.contacts().list(4211)->rows.empty());
    BOOST_TEST(store.rows[4211].empty());
}

BOOST_FIXTURE_TEST_CASE(the_limits_and_the_factions_are_the_realm_s, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    auto zug = player(4213, 15, "Zug", {relay_b, 13});
    zug.facts.faction = link::Faction::horde;
    enter(zug);
    serve_loads();
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "zug");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::wrong_faction)); // in the world: checked here
    BOOST_TEST(store.writes.empty());
    realm->rules.set_shared(Together::friends);
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "zug");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::friend_added));
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_ignore, "bob");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::ignore_added));
    BOOST_TEST(people.contacts().list(4211)->ignores == 1u);
    // the store unreachable: refused with a message, nothing changed.
    store.up = false;
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::remove_ignore, "bob");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::unavailable));
    BOOST_TEST(people.contacts().list(4211)->ignores == 1u);
}

BOOST_AUTO_TEST_CASE(how_many_each_client_can_hold)
{
    using link::Expansion;
    BOOST_TEST((RealmRules{.expansion = Expansion::classic}.contacts() == msg::ContactCaps{50, 25}));
    BOOST_TEST((RealmRules{.expansion = Expansion::tbc}.contacts() == msg::ContactCaps{50, 25}));
    BOOST_TEST((RealmRules{.expansion = Expansion::wotlk}.contacts() == msg::ContactCaps{100, 50}));
}

BOOST_FIXTURE_TEST_CASE(a_full_list_is_refused_without_a_write, Fixture)
{
    for (std::uint32_t i = 0; i < 50; ++i)
        store.rows[4211][6000 + i] = msg::StoredContact{6000 + i, std::format("Friend{}", i), link::Faction::alliance,
            static_cast<std::uint8_t>(i < 25 ? msg::contact_flag::all : msg::contact_flag::friend_), ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    serve_loads();
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "bob");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::friends_full));
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_ignore, "bob");
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::ignores_full));
    BOOST_TEST(store.writes.empty());
    // One goes, one comes.
    store.characters[6000] = {"Friend0", link::Faction::alliance};
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::remove_friend, "friend0");
    serve_writes();
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "bob");
    serve_writes();
    BOOST_TEST((last_contact(*a).result == msg::ContactResult::friend_added));
}

BOOST_FIXTURE_TEST_CASE(friends_hear_of_a_login_and_a_logout_never_of_a_move, Fixture)
{
    store.rows[4211][4212] = msg::StoredContact{4212, "Bob", link::Faction::alliance, msg::contact_flag::friend_, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    serve_loads();
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    auto online = last_contact(*a);
    BOOST_TEST((online.kind == msg::ContactEventKind::status));
    BOOST_REQUIRE(online.contacts.size() == 1u);
    BOOST_TEST(online.contacts[0].online);
    BOOST_TEST(online.contacts[0].zone == 12u);
    auto const before = a->all<msg::ContactEvent>().size();
    // A move to another map: transfer_out then transfer_in, never offline nor online.
    leave(map_1, 4212, 1, msg::LeaveReason::transfer_out);
    World::enter(map_2, player(4212, 13, "Bob", {relay_b, 12}, 2), false);
    BOOST_TEST(a->all<msg::ContactEvent>().size() == before);
    // A logout: offline.
    leave(map_2, 4212, 2);
    auto offline = last_contact(*a);
    BOOST_TEST((offline.kind == msg::ContactEventKind::status));
    BOOST_TEST(!offline.contacts[0].online);
    BOOST_TEST(offline.contacts[0].name == "Bob");
}

// In 3.3.5a, at once; the others' clients learn it when they open their list.
BOOST_FIXTURE_TEST_CASE(friends_hear_of_a_new_zone_and_of_who_is_away_in_3_3_5a, Fixture)
{
    store.rows[4211][4212] = msg::StoredContact{4212, "Bob", link::Faction::alliance, msg::contact_flag::friend_, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    serve_loads();
    auto bob = player(4212, 13, "Bob", {relay_b, 12});
    enter(bob);
    auto const news = [&] {
        realm->facts(map_1, 4212, 1, bob.facts);
        auto const out = a->all<msg::ContactEvent>();
        a->sent.clear();
        return out;
    };
    news();
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc})
    {
        realm->rules.expansion = version;
        ++bob.facts.zone;
        bob.facts.afk = !bob.facts.afk;
        BOOST_TEST(news().empty());
    }
    realm->rules.expansion = link::Expansion::wotlk;
    bob.facts.zone = 40;
    auto told = news();
    BOOST_REQUIRE(told.size() == 1u);
    BOOST_TEST((told[0].kind == msg::ContactEventKind::moved));
    BOOST_TEST(sessions_of(told[0]) == std::vector<std::uint64_t>{77});
    BOOST_TEST(told[0].contacts.at(0).guid == 4212u);
    BOOST_TEST(told[0].contacts.at(0).zone == 40u);
    for (auto const& [afk, dnd] : {std::pair{true, false}, {false, true}, {false, false}})
    {
        bob.facts.afk = afk;
        bob.facts.dnd = dnd;
        told = news();
        BOOST_REQUIRE(told.size() == 1u);
        BOOST_TEST((told[0].kind == msg::ContactEventKind::away));
        BOOST_TEST(told[0].contacts.at(0).afk == afk);
        BOOST_TEST(told[0].contacts.at(0).dnd == dnd);
    }
    ++bob.facts.level; // nothing of these
    BOOST_TEST(news().empty());
    // To another map: where it is then.
    leave(map_1, 4212, 1, msg::LeaveReason::transfer_out);
    bob.facts.zone = 14;
    bob.epoch = 2;
    World::enter(map_2, bob, false);
    BOOST_REQUIRE(a->all<msg::ContactEvent>().size() == 1u);
    BOOST_TEST(last_contact(*a).contacts.at(0).zone == 14u);
    // Hidden, it goes nowhere.
    a->sent.clear();
    set_account(13, 2);
    bob.facts.gm_visible = false;
    realm->facts(map_2, 4212, 2, bob.facts);
    a->sent.clear();
    bob.facts.zone = 12;
    realm->facts(map_2, 4212, 2, bob.facts);
    BOOST_TEST(a->sent.empty());
}

BOOST_FIXTURE_TEST_CASE(ignores_apply_to_whispers_and_a_game_master_is_never_ignored, Fixture)
{
    store.rows[4212][4211] = msg::StoredContact{4211, "Maria", link::Faction::alliance, msg::contact_flag::ignored, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    serve_loads();
    chat.on_chat(relay_a, whisper(77, 12, 4211, "bob", "hello"), now);
    BOOST_TEST(b->all<msg::ChatEvent>().empty());
    // Her own line first, as if he had read it; then that he ignores her.
    BOOST_REQUIRE(a->sent.size() == 2u);
    auto const* const said = std::get_if<msg::ChatEvent>(&a->sent[0]);
    BOOST_REQUIRE(said != nullptr);
    BOOST_TEST((said->type == msg::ChatEventType::whisper_inform));
    BOOST_TEST(said->sender.guid == 4212u);
    BOOST_TEST(said->text == "hello");
    BOOST_TEST(std::holds_alternative<msg::ContactEvent>(a->sent[1]));
    auto told = last_contact(*a);
    BOOST_TEST((told.result == msg::ContactResult::ignoring_you));
    BOOST_TEST(told.name == "Bob");
    msg::Contact who; // his GUID and his name, nothing of where he is
    who.guid = 4212;
    who.name = "Bob";
    BOOST_TEST((told.contacts == std::vector<msg::Contact>{who}));
    // Ignored already: the contact with it.
    contact(relay_b, 12, 13, 4212, msg::ContactVerb::add_ignore, "maria");
    auto const already = last_contact(*b);
    BOOST_TEST((already.result == msg::ContactResult::already_ignored));
    BOOST_REQUIRE(already.contacts.size() == 1u);
    BOOST_TEST(already.contacts[0].guid == 4211u);
    BOOST_TEST(!already.contacts[0].online); // an ignore: never where she is
    // In this order too when the link to the relay is slow.
    a->sent.clear();
    a->queued_bytes = distributor.limits().window;
    chat.on_chat(relay_a, whisper(77, 12, 4211, "bob", "again"), now);
    BOOST_TEST(a->sent.empty());
    a->queued_bytes = 0;
    distributor.pump();
    BOOST_REQUIRE(a->sent.size() == 2u);
    BOOST_TEST(std::holds_alternative<msg::ChatEvent>(a->sent[0]));
    // An add-on that whispers to who ignores it is told nothing.
    a->sent.clear();
    chat.on_addon(relay_a, msg::AddonSend{77, 12, 4211, msg::ChatType::whisper, "bob", raw("DBM\tv1")}, now);
    BOOST_TEST(a->sent.empty());
    // Bob still whispers Maria (she does not ignore him).
    chat.on_chat(relay_b, whisper(12, 13, 4212, "maria", "hi"), now);
    BOOST_TEST(a->all<msg::ChatEvent>().size() == 1u);
    // A game master's account is never ignored.
    set_account(12, 2);
    chat.on_chat(relay_a, whisper(77, 12, 4211, "bob", "gm here"), now);
    BOOST_REQUIRE(b->all<msg::ChatEvent>().size() == 2u); // Bob's inform, then the game master's whisper
    BOOST_TEST(b->all<msg::ChatEvent>().back().text == "gm here");
}

// 1.12.1's client shows it whoever invites, the others hide it themselves. Its author is not told.
BOOST_FIXTURE_TEST_CASE(who_ignores_is_not_invited_to_a_channel, Fixture)
{
    store.rows[4212][4211] = msg::StoredContact{4211, "Maria", link::Faction::alliance, msg::contact_flag::ignored, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    serve_loads();
    auto const ask = [&](msg::ChannelVerb verb, std::string who) {
        chat.on_channel(relay_a, msg::ChannelCommand{77, 12, 4211, verb, {0, 0, "Tea"}, std::move(who), {}, 0}, now);
        return a->all<msg::ChannelEvent>().back().kind;
    };
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        realm->rules.expansion = version;
        ask(msg::ChannelVerb::join, {});
        BOOST_TEST((ask(msg::ChannelVerb::invite, "bob") == msg::ChannelEventKind::player_invited));
        BOOST_TEST(b->all<msg::ChannelEvent>().empty());
    }
    set_account(12, 2); // a game master is heard
    ask(msg::ChannelVerb::invite, "bob");
    BOOST_REQUIRE(b->all<msg::ChannelEvent>().size() == 1u);
    BOOST_TEST((b->all<msg::ChannelEvent>()[0].kind == msg::ChannelEventKind::invite));
}

BOOST_FIXTURE_TEST_CASE(a_deleted_or_renamed_contact_changes_the_lists_held, Fixture)
{
    store.rows[4211][4214] = msg::StoredContact{4214, "Offline", link::Faction::alliance, msg::contact_flag::friend_, ""};
    store.rows[4211][4212] = msg::StoredContact{4212, "Bob", link::Faction::alliance, msg::contact_flag::friend_, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    serve_loads();
    people.gone(msg::ContactGone{1, 4214, msg::ContactGoneReason::renamed, "Renamed", {4211}});
    auto list = last_contact(*a);
    BOOST_TEST((list.kind == msg::ContactEventKind::list));
    BOOST_REQUIRE(list.contacts.size() == 2u);
    BOOST_TEST(list.contacts[1].name == "Renamed");
    people.gone(msg::ContactGone{1, 4212, msg::ContactGoneReason::deleted, {}, {4211}});
    BOOST_TEST(last_contact(*a).contacts.size() == 1u);
    BOOST_TEST(people.contacts().friend_of(4212).empty());
}

BOOST_FIXTURE_TEST_CASE(a_load_older_than_a_write_is_asked_again, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    serve_loads();
    // A reconnection: every list asked again; a write answered before the reload's answer makes it stale.
    people.contacts().connected();
    auto load = people.contacts().next_load(now);
    BOOST_REQUIRE(load.has_value());
    auto const old = store.load(*load);
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "bob");
    serve_writes();
    std::vector<std::uint32_t> ready;
    people.contacts().loaded(*load, old, ready);
    BOOST_TEST(people.contacts().list(4211)->friends == 1u); // kept
    BOOST_TEST(people.contacts().counters().stale == 1u);
    serve_loads();
    BOOST_TEST(people.contacts().list(4211)->friends == 1u);
}

BOOST_FIXTURE_TEST_CASE(who_filters_sorts_and_stops_at_the_realm_s_limit, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    for (std::uint32_t i = 0; i < 60; ++i)
    {
        auto p = player(5000 + i, 100 + i, std::format("Hero{:02}", i), {relay_b, 1000 + i});
        p.facts.level = static_cast<std::uint8_t>(10 + i);
        p.facts.race = static_cast<std::uint8_t>(1 + i % 2);
        p.facts.class_id = 1;
        p.facts.zone = i < 30 ? 12 : 14;
        enter(p);
    }
    auto horde = player(4213, 15, "Zug", {relay_b, 13});
    horde.facts.faction = link::Faction::horde;
    enter(horde);
    auto gm = player(4215, 16, "Gamemaster", {relay_b, 14});
    gm.facts.gm_visible = false;
    enter(gm);
    set_account(16, 3);
    guilds[5001] = "Knights of Dawn";

    auto all = maria_query();
    chat.on_who(relay_a, all, now);
    auto result = a->all<msg::WhoResult>().back();
    BOOST_TEST(result.total == 61u); // 60 heroes and Maria: neither the other faction nor the invisible GM
    BOOST_TEST(result.rows.size() == 50u);
    BOOST_TEST(result.rows[0].name == "Hero00");

    auto filtered = maria_query();
    filtered.level_min = 20;
    filtered.level_max = 29;
    filtered.races = 1U << 2;
    filtered.zones = {12};
    chat.on_who(relay_a, filtered, now);
    result = a->all<msg::WhoResult>().back();
    BOOST_TEST(result.total == 5u); // levels 20-29 (heroes 10-19), race 2 (odd ones)
    for (auto const& row : result.rows)
        BOOST_TEST(row.race == 2u);

    auto by_guild = maria_query();
    by_guild.words = {{"dawn", {}}};
    chat.on_who(relay_a, by_guild, now);
    result = a->all<msg::WhoResult>().back();
    BOOST_REQUIRE(result.rows.size() == 1u);
    BOOST_TEST(result.rows[0].guild == "Knights of Dawn");

    // A word in the name of a zone; two, each where it is found.
    auto by_zone = maria_query();
    by_zone.words = {{"durotar", {14}}};
    chat.on_who(relay_a, by_zone, now);
    result = a->all<msg::WhoResult>().back();
    BOOST_TEST(result.total == 30u);
    for (auto const& row : result.rows)
        BOOST_TEST(row.zone == 14u);
    by_zone.words = {{"dawn", {}}, {"elwynn", {12}}};
    chat.on_who(relay_a, by_zone, now);
    BOOST_TEST(a->all<msg::WhoResult>().back().total == 1u);
    by_zone.words = {{"dawn", {}}, {"durotar", {14}}};
    chat.on_who(relay_a, by_zone, now);
    BOOST_TEST(a->all<msg::WhoResult>().back().total == 0u);

    // Both factions when the realm allows it; a game master sees the invisible one.
    realm->rules.set_shared(Together::who);
    auto named = maria_query();
    named.name = "ZU";
    chat.on_who(relay_a, named, now);
    BOOST_TEST(a->all<msg::WhoResult>().back().total == 1u);
    set_account(12, 3);
    named.name = "gamem";
    chat.on_who(relay_a, named, now);
    BOOST_TEST(a->all<msg::WhoResult>().back().total == 1u);
}

// What /who hides, its friends do not see either: not that it comes, nor that it plays, nor that it goes.
BOOST_FIXTURE_TEST_CASE(a_game_master_who_hides_is_offline_for_its_friends, Fixture)
{
    for (Guid const holder : {4211u, 4214u})
        store.rows[holder][4212] = msg::StoredContact{4212, "Bob", link::Faction::alliance, msg::contact_flag::friend_, ""};
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4214, 14, "Offline", {relay_b, 14})); // another game master
    serve_loads();
    set_account(13, 2);
    set_account(14, 2);
    auto bob = player(4212, 13, "Bob", {relay_b, 12});
    bob.facts.gm_visible = false;
    enter(bob);
    BOOST_TEST(a->all<msg::ContactEvent>().empty());
    BOOST_REQUIRE(b->all<msg::ContactEvent>().size() == 1u);
    BOOST_TEST(sessions_of(b->all<msg::ContactEvent>()[0]) == std::vector<std::uint64_t>{14});
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::list, {});
    BOOST_TEST(!last_contact(*a).contacts.at(0).online);
    BOOST_TEST(last_contact(*a).contacts.at(0).zone == 0u);
    contact(relay_a, 77, 12, 4211, msg::ContactVerb::add_friend, "bob");
    BOOST_TEST(!last_contact(*a).contacts.at(0).online);
    // It shows itself, and hides again.
    a->sent.clear();
    b->sent.clear();
    for (bool const visible : {true, false})
    {
        bob.facts.gm_visible = visible;
        realm->facts(map_1, 4212, 1, bob.facts);
        BOOST_TEST((last_contact(*a).kind == msg::ContactEventKind::status));
        BOOST_TEST(last_contact(*a).contacts.at(0).online == visible);
    }
    BOOST_TEST(b->all<msg::ContactEvent>().empty());
    a->sent.clear();
    leave(map_1, 4212, 1);
    BOOST_TEST(a->all<msg::ContactEvent>().empty());
    BOOST_TEST(!last_contact(*b).contacts.at(0).online);
}

BOOST_FIXTURE_TEST_CASE(whois_is_for_administrators, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_b, 12}));
    auto whois = maria_query();
    whois.whois = true;
    whois.name = "bob";
    chat.on_who(relay_a, whois, now);
    BOOST_TEST(a->all<msg::WhoisResult>().empty());
    set_account(12, 3);
    chat.on_who(relay_a, whois, now);
    auto const found = a->all<msg::WhoisResult>();
    BOOST_REQUIRE(found.size() == 1u);
    BOOST_TEST(found[0].found);
    BOOST_TEST(found[0].account == 13u);
    BOOST_TEST(found[0].player.name == "Bob");
}

BOOST_FIXTURE_TEST_CASE(announcements_reach_their_scope_once_per_relay, Fixture)
{
    enter(player(4211, 12, "Maria", {relay_a, 77}));
    enter(player(4212, 13, "Bob", {relay_a, 78}));
    auto zug = player(4213, 15, "Zug", {relay_b, 13});
    zug.facts.faction = link::Faction::horde;
    zug.facts.zone = 14;
    enter(zug);
    auto inside = player(4214, 17, "Dungeon", {relay_b, 14});
    inside.facts.map_type = msg::MapType::dungeon;
    enter(inside);
    set_account(13, 2);

    msg::Announce whole;
    whole.text_id = 11;
    whole.arguments = {"5"};
    people.announce(whole);
    BOOST_REQUIRE(a->all<msg::AnnounceEvent>().size() == 1u);
    BOOST_TEST(a->all<msg::AnnounceEvent>()[0].to.size() == 2u);
    BOOST_TEST(b->all<msg::AnnounceEvent>()[0].to.size() == 2u);
    BOOST_TEST(a->all<msg::AnnounceEvent>()[0].arguments == std::vector<std::string>{"5"});

    msg::Announce defense;
    defense.scope = msg::AnnounceScope::faction;
    defense.faction = link::Faction::alliance;
    defense.outside_instances = true;
    defense.kind = msg::AnnounceKind::local_defense;
    people.announce(defense);
    BOOST_TEST(a->all<msg::AnnounceEvent>().size() == 2u);
    BOOST_TEST(b->all<msg::AnnounceEvent>().size() == 1u); // Zug is horde, Dungeon is in an instance

    msg::Announce zone;
    zone.scope = msg::AnnounceScope::zone;
    zone.zone = 14;
    people.announce(zone);
    BOOST_TEST(b->all<msg::AnnounceEvent>().size() == 2u);
    BOOST_TEST(sessions_of(b->all<msg::AnnounceEvent>().back()) == std::vector<std::uint64_t>{13});

    msg::Announce gms;
    gms.scope = msg::AnnounceScope::gm;
    gms.min_security = 2;
    gms.kind = msg::AnnounceKind::gm;
    gms.text = "restart soon";
    people.announce(gms);
    BOOST_TEST(sessions_of(a->all<msg::AnnounceEvent>().back()) == std::vector<std::uint64_t>{78});
    BOOST_TEST(a->all<msg::AnnounceEvent>().back().text == "restart soon");
}

BOOST_AUTO_TEST_SUITE_END()
