// SPDX-License-Identifier: MIT
// The card of an item (packets/Items.h), in the three versions: two items as the official servers told them, to the byte
// (their clients' caches: 1.12.0, 2.4.3 build 8606, 3.3.0), known by their SHA-1; what differs by version; an item that is
// not; the questions, read bounded.
#include "game/client/packets/Items.h"
#include "game/client/testing/ScopedVersion.h"

#include <cm/crypto/Sha1.h>

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

using namespace cm::client;
using cm::link::Expansion;
using testing::ScopedVersion;

namespace
{

std::string sha1(std::vector<std::uint8_t> const& body)
{
    auto const digest = cm::crypto::sha1({body});
    BOOST_TEST_REQUIRE(digest.has_value());
    std::string out;
    for (auto const byte : *digest)
        for (int shift : {4, 0})
            out.push_back("0123456789abcdef"[(byte >> shift) & 0x0F]);
    return out;
}

// Of these two items, the official servers told the places without a stat as 0 (of two in three others, as -1).
ItemCard plain(std::uint32_t entry, std::string_view name)
{
    ItemCard card;
    card.entry = entry;
    card.name = name;
    for (auto& stat : card.numbers.stats)
        stat.type = 0;
    card.numbers.quality = 1;
    card.numbers.stackable = 1;
    return card;
}

std::uint32_t u32(std::vector<std::uint8_t> const& body, std::size_t at)
{
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i)
        v |= std::uint32_t{body.at(at + i)} << (8 * i);
    return v;
}

} // namespace

BOOST_AUTO_TEST_SUITE(item_cards)

BOOST_AUTO_TEST_CASE(two_items_as_the_official_servers_told_them)
{
    auto sword = plain(25, "Worn Shortsword");
    sword.numbers.item_class = 2;
    sword.numbers.item_subclass = 7;
    sword.numbers.display_id = 1542;
    sword.numbers.buy_price = 36;
    sword.numbers.sell_price = 7;
    sword.numbers.inventory_type = 21;
    sword.numbers.item_level = 2;
    sword.numbers.required_level = 1;
    sword.numbers.damages[0] = {1.0F, 3.0F, 0};
    sword.numbers.delay_ms = 1900;
    sword.numbers.language = 1;
    sword.numbers.material = 1;
    sword.numbers.sheath = 3;
    sword.numbers.max_durability = 20;
    auto stone = plain(6948, "Hearthstone");
    stone.numbers.item_class = 15;
    stone.numbers.display_id = 6418;
    stone.numbers.flags = 64;
    stone.numbers.item_level = 1;
    stone.numbers.max_count = 1;
    stone.numbers.spells[0].spell = 8690;
    stone.numbers.bonding = 1;
    stone.numbers.material = -1;
    struct Known
    {
        Expansion version;
        std::uint32_t buy_price;
        std::size_t sword_size;
        std::string_view sword;
        std::size_t stone_size;
        std::string_view stone;
    };
    for (auto const& known :
         {Known{Expansion::classic, 35, 517, "a5e42e31f1b2f156a5f3a302d9040941574d10ac", 501,
                "9dfbeb5c34a11adb9a6c306e20c60c029149b90a"},
          Known{Expansion::tbc, 36, 528, "aae98bda2b0fc22825689f541abef5e789a6f1bc", 524,
                "1203a025e1332b148299f51df0d0f1a602a4c73a"},
          Known{Expansion::wotlk, 36, 436, "517461e237ffeafd743585d686405696ea869337", 432,
                "2fbfaac42b504ce161e8c673a825fd970552b7ca"}})
        BOOST_TEST_CONTEXT(cm::link::to_string(known.version))
        {
            ScopedVersion scope{known.version};
            sword.numbers.buy_price = known.buy_price;
            BOOST_TEST(write_item_card(sword).size() == known.sword_size);
            BOOST_TEST(sha1(write_item_card(sword)) == known.sword);
            BOOST_TEST(write_item_card(stone).size() == known.stone_size);
            BOOST_TEST(sha1(write_item_card(stone)) == known.stone);
        }
}

BOOST_AUTO_TEST_CASE(what_differs_by_version)
{
    ItemCard card;
    card.entry = 5;
    card.name = "N";
    card.numbers.item_class = 7;
    card.numbers.item_subclass = 9; // not in 1.12.1's ItemSubClass.dbc
    card.numbers.bag_family = 256;  // the keys: 9
    card.numbers.stackable = -1;
    card.numbers.stats_count = 200; // never more than there are
    {
        ScopedVersion classic{Expansion::classic};
        auto const body = write_item_card(card);
        BOOST_TEST(u32(body, 8) == 0U);
        BOOST_TEST((std::vector<std::uint8_t>(body.begin() + 12, body.begin() + 20) ==
                    std::vector<std::uint8_t>{'N', 0, 'N', 0, 'N', 0, 'N', 0}));
        BOOST_TEST(u32(body, body.size() - 4) == 9U);
        card.numbers.item_subclass = 3;
        BOOST_TEST(u32(write_item_card(card), 8) == 3U);
        card.numbers.item_class = 0; // a consumable
        BOOST_TEST(u32(write_item_card(card), 8) == 0U);
    }
    {
        ScopedVersion tbc{Expansion::tbc};
        BOOST_TEST(u32(write_item_card(card), 8) == 3U);
        BOOST_TEST(u32(write_item_card(card), 12) == 0xFFFFFFFFU); // the sound's subclass: none
    }
    ScopedVersion wotlk{Expansion::wotlk};
    auto const all = write_item_card(card);
    // entry, class, subclass, sound, 5 bytes of names, 17 words, max count, then the stack's.
    std::size_t const stack = 16 + 5 + 4 * 18 + 4;
    BOOST_TEST(u32(all, stack) == 0x7FFFFFFFU);
    BOOST_TEST(u32(all, stack + 8) == 10U);
    BOOST_TEST(u32(all, stack + 12) == 0U); // a stat counted has a type
}

BOOST_AUTO_TEST_CASE(the_questions_and_the_short_answers)
{
    std::vector<std::uint8_t> const four{0x24, 0x1B, 0, 0};
    std::vector<std::uint8_t> twelve = four;
    twelve.resize(12, 0);
    {
        ScopedVersion classic{Expansion::classic};
        BOOST_TEST(read_item_query(twelve).value() == 6948U);
        BOOST_TEST(!read_item_query(four).has_value());
    }
    ScopedVersion tbc{Expansion::tbc};
    BOOST_TEST(read_item_query(four).value() == 6948U);
    BOOST_TEST(!read_item_query(twelve).has_value());
    BOOST_TEST(!read_item_query(std::vector<std::uint8_t>{1, 2, 3}).has_value());
    BOOST_TEST(read_item_name_query(twelve).value() == 6948U);
    BOOST_TEST(!read_item_name_query(four).has_value());
    // The official server's, of an item it did not have, and of a name (2.4.1).
    BOOST_TEST((write_no_item(6948) == std::vector<std::uint8_t>{0x24, 0x1B, 0, 0x80}));
    BOOST_TEST((write_item_name(0x6437, "Felscale Boots", 8) ==
                std::vector<std::uint8_t>{0x37, 0x64, 0, 0, 'F', 'e', 'l', 's', 'c', 'a', 'l', 'e', ' ', 'B', 'o', 'o',
                                          't', 's', 0, 8, 0, 0, 0}));
}

BOOST_AUTO_TEST_SUITE_END()
