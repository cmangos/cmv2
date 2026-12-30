// SPDX-License-Identifier: MIT
// What the clients keep here, on SQLite or on the server of CM_TEST_ENGINE.
#include "Game.h"

#include "vault/db/ClientData.h"
#include "vault/db/Erase.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;

namespace
{

using Bytes = std::vector<std::uint8_t>;

ClientAccount const wotlk{7, "wotlk-3.3.5"};
ClientAccount const tbc{7, "tbc-2.4.3"};

msg::ClientDataSet slot(std::uint8_t number, std::uint32_t character, Bytes data, std::int64_t time = 1000)
{
    msg::ClientDataSet set;
    set.character = character;
    set.slot = number;
    set.time = time;
    set.size = static_cast<std::uint32_t>(data.size() * 4);
    set.digest = {0xAA, number};
    set.data = std::move(data);
    return set;
}

struct Kept : Game
{
    std::uint32_t maria = static_cast<std::uint32_t>(make("Maria").id);
    ClientSlots account(std::uint32_t mask, bool with_data = true, ClientAccount const& of = wotlk) { return account_slots(*db, of, mask, with_data).value(); }
    ClientSlots hers(std::uint32_t mask, bool with_data = true) { return character_slots(*db, 3, 7, maria, mask, with_data).value(); }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(client_data, Kept)

BOOST_AUTO_TEST_CASE(slots_are_kept_as_sent_per_account_or_per_character)
{
    BOOST_REQUIRE(write_account_slot(*db, wotlk, slot(0, 0, {1, 2, 3})).has_value());
    BOOST_REQUIRE(write_account_slot(*db, wotlk, slot(4, 0, {4})).has_value());
    BOOST_TEST(write_character_slot(*db, 3, 7, slot(7, maria, {7, 0, 7}, 2000)).value());
    auto const of_account = account(0x15, false);
    BOOST_REQUIRE(of_account.size() == 2U);
    BOOST_TEST((of_account[0] == msg::ClientDataEntry{.slot = 0, .per_character = false, .time = 1000, .size = 12, .digest = {0xAA, 0}, .data = {}}));
    BOOST_TEST(of_account[1].slot == 4);
    auto const own = hers(0xEA, false);
    BOOST_REQUIRE(own.size() == 1U);
    BOOST_TEST((own[0] == msg::ClientDataEntry{.slot = 7, .per_character = true, .time = 2000, .size = 12, .digest = {0xAA, 7}, .data = {}}));
    // One slot, byte for byte; those that are not asked for are not told.
    BOOST_TEST((hers(0x80).at(0).data == Bytes{7, 0, 7}));
    BOOST_TEST(hers(0x6A).empty());
    BOOST_TEST(hers(0).empty());
    BOOST_TEST(account(0x04).empty());
    BOOST_TEST(account(0x11).size() == 2U);
    // A new text takes the place of the old one; a size of 0 leaves no row.
    BOOST_REQUIRE(write_account_slot(*db, wotlk, slot(0, 0, {9}, 3000)).has_value());
    BOOST_TEST((account(1).at(0).data == Bytes{9}));
    BOOST_TEST(account(1).at(0).time == 3000);
    BOOST_REQUIRE(write_account_slot(*db, wotlk, slot(4, 0, {})).has_value());
    BOOST_TEST(account(0x10).empty());
    BOOST_TEST(count("account_client_data") == 1);
    BOOST_TEST(write_character_slot(*db, 3, 7, slot(7, maria, {})).value());
    BOOST_TEST(count("character_client_data") == 0);
    // Another game, another account: nothing of it.
    BOOST_TEST(account(0xFF, false, tbc).empty());
    BOOST_TEST(account(0xFF, false, {8, wotlk.family}).empty());
    // As large as a client may send.
    Bytes large(msg::max_client_data_bytes, 0x5C);
    large[1] = 0;
    auto most = slot(5, maria, large);
    most.size = msg::max_client_data_size;
    BOOST_TEST(write_character_slot(*db, 3, 7, most).value());
    open();
    BOOST_TEST((hers(0x20).at(0).data == large));
    BOOST_TEST((account(1).at(0).data == Bytes{9}));
}

BOOST_AUTO_TEST_CASE(a_character_that_is_not_its_own_is_refused)
{
    auto const otto = static_cast<std::uint32_t>(make("Otto", 3, 8).id);
    BOOST_TEST(!write_character_slot(*db, 3, 7, slot(1, otto, {5})).value());
    BOOST_TEST(!write_character_slot(*db, 2, 7, slot(1, maria, {5})).value()); // of another realm
    BOOST_TEST(!write_character_slot(*db, 3, 7, slot(1, 999, {5})).value());
    BOOST_TEST(write_character_slot(*db, 3, 8, slot(1, otto, {5})).value());
    BOOST_TEST(character_slots(*db, 3, 7, otto, 0xFF, false).value().empty());
    BOOST_TEST(character_slots(*db, 2, 8, otto, 0xFF, false).value().empty());
    BOOST_TEST(count("character_client_data") == 1);
    BOOST_REQUIRE(delete_character(*db, news, 3, otto, now).has_value());
    BOOST_TEST(!write_character_slot(*db, 3, 8, slot(2, otto, {5})).value());
}

BOOST_AUTO_TEST_CASE(tutorials_are_one_trimmed_field_per_account_and_game)
{
    BOOST_TEST(tutorials_of(*db, wotlk).value().empty());
    BOOST_REQUIRE(write_tutorials(*db, wotlk, {0x05, 0x00, 0x80, 0x00, 0x00}).has_value());
    BOOST_TEST((tutorials_of(*db, wotlk).value() == Bytes{0x05, 0x00, 0x80}));
    BOOST_TEST(tutorials_of(*db, tbc).value().empty());
    BOOST_TEST(tutorials_of(*db, {8, wotlk.family}).value().empty());
    BOOST_REQUIRE(write_tutorials(*db, wotlk, Bytes(32, 0xFF)).has_value());
    BOOST_TEST((tutorials_of(*db, wotlk).value() == Bytes(32, 0xFF)));
    BOOST_REQUIRE(write_tutorials(*db, wotlk, {0, 0}).has_value()); // reset
    BOOST_TEST(tutorials_of(*db, wotlk).value().empty());
    BOOST_TEST(count("account_tutorial") == 0);
}

// A deleted character may be given back, with all it had.
BOOST_AUTO_TEST_CASE(what_is_kept_goes_with_the_character_and_with_the_account)
{
    BOOST_TEST(write_character_slot(*db, 3, 7, slot(5, maria, {1})).value());
    for (auto const& of : {wotlk, tbc, ClientAccount{8, wotlk.family}})
    {
        BOOST_REQUIRE(write_account_slot(*db, of, slot(2, 0, {2})).has_value());
        BOOST_REQUIRE(write_tutorials(*db, of, {1}).has_value());
    }
    BOOST_REQUIRE(delete_character(*db, news, 3, maria, now).has_value());
    BOOST_TEST(count("character_client_data") == 1);
    Echo echo;
    BOOST_REQUIRE(erase_character(*db, echo, 3, maria, now, true).has_value());
    BOOST_TEST(count("character_client_data") == 0);
    BOOST_TEST(count("account_client_data") == 3);
    BOOST_REQUIRE(erase_client_data(*db, 7).has_value());
    BOOST_TEST(count("account_client_data") == 1);
    BOOST_TEST(count("account_tutorial") == 1);
    BOOST_TEST(account(0xFF, false, {8, wotlk.family}).size() == 1U);
}

BOOST_AUTO_TEST_SUITE_END()
