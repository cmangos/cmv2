// SPDX-License-Identifier: MIT
// The friends and the ignored, on SQLite or on the server of CM_TEST_ENGINE.
#include "Game.h"

#include "vault/db/Contacts.h"

#include <format>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;
using Verb = msg::ContactWriteVerb;
using Status = msg::ContactWriteStatus;

namespace
{

struct Lists : Game
{
    std::uint32_t one(std::string name, std::uint8_t race = 1, std::int64_t realm = 3)
    {
        auto wish = wanted(std::move(name), realm, ++m_account);
        wish.looks.race = race;
        return static_cast<std::uint32_t>(create_character(*db, wish, rules, now).value().id);
    }
    msg::ContactWritten write(std::uint32_t holder, Verb verb, std::string name, std::uint32_t contact = 0, std::string note = {}, bool same_faction = false)
    {
        return write_contact(*db, {.realm = 3, .character = holder, .verb = verb, .contact = contact, .name = std::move(name),
                                      .note = std::move(note), .same_faction = same_faction}).value();
    }
    msg::ContactsLoaded load(std::vector<std::uint32_t> characters, std::uint8_t realm = 3)
    {
        return contacts_of(*db, {.realm = realm, .characters = std::move(characters)}).value();
    }

private:
    std::int64_t m_account = 100;
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(contacts, Lists)

BOOST_AUTO_TEST_CASE(a_row_for_each_written_by_name_and_read_back)
{
    auto const ana = one("Ana");
    auto const bea = one("Bea");
    auto const added = write(ana, Verb::set_friend, "bEA", 0, "healer");
    BOOST_TEST((added.status == Status::done));
    BOOST_TEST((added.contact == msg::StoredContact{bea, "Bea", link::Faction::alliance, msg::contact_flag::friend_, "healer"}));
    BOOST_TEST((write(ana, Verb::set_ignore, {}, bea).status == Status::done));
    auto const loaded = load({ana, bea});
    BOOST_REQUIRE(loaded.lists.size() == 2U);
    BOOST_TEST(loaded.lists[0].character == ana);
    BOOST_TEST(loaded.lists[0].found);
    BOOST_REQUIRE(loaded.lists[0].contacts.size() == 1U);
    BOOST_TEST((loaded.lists[0].contacts[0] == msg::StoredContact{bea, "Bea", link::Faction::alliance, msg::contact_flag::all, "healer"}));
    BOOST_TEST(loaded.lists[1].found);
    BOOST_TEST(loaded.lists[1].contacts.empty()); // one way only
    // The note is a friend's. Not a friend any more, and still ignored; then neither: no row.
    BOOST_TEST(write(ana, Verb::set_note, "Bea", 0, "tank").contact.note == "tank");
    auto const ignored = write(ana, Verb::clear_friend, "BEA");
    BOOST_TEST(ignored.contact.flags == msg::contact_flag::ignored);
    BOOST_TEST(ignored.contact.note.empty());
    BOOST_TEST(write(ana, Verb::set_note, "Bea", 0, "tank").contact.note.empty());
    BOOST_TEST(count("character_contact") == 1);
    BOOST_TEST(write(ana, Verb::clear_ignore, {}, bea).contact.flags == 0U);
    BOOST_TEST(count("character_contact") == 0);
    BOOST_TEST((write(ana, Verb::clear_ignore, {}, bea).status == Status::done)); // asked again: it is so
    BOOST_TEST(write(ana, Verb::set_note, "Bea", 0, "tank").contact.flags == 0U);
    BOOST_TEST(count("character_contact") == 0);
    // Twice the same: one row, the same answer. And it is there after a restart.
    auto const first = write(ana, Verb::set_friend, "Bea", 0, std::string(msg::max_contact_note, 'n'));
    BOOST_TEST((write(ana, Verb::set_friend, "Bea", 0, std::string(msg::max_contact_note, 'n')) == first));
    BOOST_TEST(count("character_contact") == 1);
    open();
    BOOST_TEST((load({ana}).lists[0].contacts[0] == first.contact));
}

BOOST_AUTO_TEST_CASE(nobody_oneself_another_realm_and_the_other_faction)
{
    auto const ana = one("Ana");
    auto const gor = one("Gor", 2);
    auto const elsewhere = one("Cid", 1, 2);
    auto const strange = one("Odd", 77);
    BOOST_TEST((write(ana, Verb::set_friend, "nobody").status == Status::not_found));
    BOOST_TEST((write(ana, Verb::set_friend, "").status == Status::not_found));
    BOOST_TEST((write(ana, Verb::set_friend, "ana").status == Status::self));
    BOOST_TEST((write(ana, Verb::set_friend, {}, elsewhere).status == Status::not_found));
    BOOST_TEST((write(elsewhere, Verb::set_friend, "Ana").status == Status::not_found)); // who asks is of another realm
    BOOST_TEST((write(ana, Verb::set_friend, "gor", 0, {}, true).status == Status::wrong_faction));
    BOOST_TEST((write(gor, Verb::set_friend, "ana", 0, {}, true).status == Status::wrong_faction));
    BOOST_TEST(count("character_contact") == 0);
    BOOST_TEST((write(ana, Verb::set_ignore, "gor", 0, {}, true).status == Status::done)); // anybody may be ignored
    auto const allowed = write(ana, Verb::set_friend, "gor");
    BOOST_TEST((allowed.status == Status::done));
    BOOST_TEST((allowed.contact.faction == link::Faction::horde));
    BOOST_TEST(allowed.contact.guid == gor);
    BOOST_TEST((write(ana, Verb::set_friend, {}, strange, {}, true).status == Status::done)); // of a race nobody knows

    auto const seen_from_elsewhere = load({ana, elsewhere}, 2);
    BOOST_TEST(!seen_from_elsewhere.lists[0].found);
    BOOST_TEST(seen_from_elsewhere.lists[0].contacts.empty());
    BOOST_TEST(seen_from_elsewhere.lists[1].found);
}

BOOST_AUTO_TEST_CASE(a_deletion_empties_the_lists_both_ways_and_a_new_name_is_told)
{
    auto const ana = one("Ana");
    auto const bea = one("Bea");
    auto const cid = one("Cid");
    write(ana, Verb::set_friend, "bea");
    write(cid, Verb::set_ignore, "bea");
    write(bea, Verb::set_friend, "ana");
    write(ana, Verb::set_friend, "cid");
    BOOST_TEST(news.contacts.empty());

    BOOST_REQUIRE(rename_character(*db, news, 3, bea, "Bia", rules.naming).has_value());
    BOOST_REQUIRE(news.contacts.size() == 1U);
    BOOST_TEST((news.contacts[0] == msg::ContactGone{3, bea, msg::ContactGoneReason::renamed, "Bia", {ana, cid}}));
    BOOST_TEST(load({cid}).lists[0].contacts[0].name == "Bia");
    news = {};
    BOOST_REQUIRE(rename_character(*db, news, 3, bea, "bia", rules.naming).has_value()); // the same one
    BOOST_REQUIRE(!rename_character(*db, news, 3, bea, "Ana", rules.naming).has_value());
    BOOST_TEST(news.contacts.empty());

    BOOST_REQUIRE(delete_character(*db, news, 3, bea, now).has_value());
    BOOST_REQUIRE(news.contacts.size() == 1U);
    BOOST_TEST((news.contacts[0] == msg::ContactGone{3, bea, msg::ContactGoneReason::deleted, "", {ana, cid}}));
    BOOST_TEST(count("character_contact") == 1);
    BOOST_TEST(load({ana}).lists[0].contacts.size() == 1U);
    auto const hers = load({bea});
    BOOST_TEST(!hers.lists[0].found);
    BOOST_TEST((write(ana, Verb::set_friend, {}, bea).status == Status::not_found));
    BOOST_TEST((write(bea, Verb::set_friend, "Ana").status == Status::not_found));
    // Nobody has it in a list: nobody is told.
    news = {};
    auto const dan = one("Dan");
    BOOST_REQUIRE(rename_character(*db, news, 3, dan, "Don", rules.naming).has_value());
    BOOST_REQUIRE(delete_character(*db, news, 3, dan, now).has_value());
    BOOST_TEST(news.contacts.empty());
    // Given back: it begins again without.
    BOOST_REQUIRE(restore_character(*db, 3, bea, rules).has_value());
    BOOST_TEST(load({bea}).lists[0].found);
    BOOST_TEST(load({bea}).lists[0].contacts.empty());
    BOOST_TEST(load({cid}).lists[0].contacts.empty());
}

// More than one question's worth, asked in any order, with some that are not there.
BOOST_AUTO_TEST_CASE(many_lists_at_once)
{
    std::vector<std::uint32_t> all;
    for (int i = 0; i < 150; ++i)
        all.push_back(one(std::format("N{}{}", static_cast<char>('a' + i / 26), static_cast<char>('a' + i % 26))));
    for (std::size_t i = 0; i < all.size(); ++i)
        BOOST_REQUIRE((write(all[i], Verb::set_friend, {}, all[(i + 1) % all.size()]).status == Status::done));
    std::vector<std::uint32_t> asked{all.rbegin(), all.rend()};
    asked.insert(asked.begin() + 70, link::limits::max_character);
    asked.push_back(all.front()); // twice
    auto const loaded = load(asked);
    BOOST_REQUIRE(loaded.lists.size() == asked.size());
    for (std::size_t i = 0; i < asked.size(); ++i)
    {
        auto const& list = loaded.lists[i];
        BOOST_TEST(list.character == asked[i]);
        BOOST_TEST(list.found == (asked[i] != link::limits::max_character));
        if (list.found)
        {
            BOOST_REQUIRE(list.contacts.size() == 1U);
            BOOST_TEST(list.contacts[0].guid == (list.character == all.back() ? all.front() : list.character + 1));
        }
    }
    BOOST_TEST(load({}).lists.empty());
}

BOOST_AUTO_TEST_SUITE_END()
