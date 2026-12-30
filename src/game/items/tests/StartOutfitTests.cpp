// SPDX-License-Identifier: MIT
// What the characters begin with. CM_REAL_CLIENT_DATA (where cm_extract wrote) and CM_REAL_ITEMS (a folder of cards) say it of the game's too.
#include "game/items/StartOutfit.h"

#include "game/items/Holdings.h"
#include "gamedata/ClientData.h"

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <deque>
#include <filesystem>
#include <map>

using namespace cm;
using namespace cm::items;
using link::Expansion;

namespace
{

constexpr char const* cards = "117\tTough Jerky\t\titem_subclass=5 stackable=20 buy_count=5 spell_1=433 spell_category_1=11\n"
                              "118\tA scrap\t\titem_subclass=5 stackable=1 spell_1=433 spell_category_1=11\n"
                              "159\tRefreshing Spring Water\t\tstackable=20 buy_count=5 spell_1=430 spell_category_1=59\n"
                              "2101\tLight Quiver\t\titem_class=11 item_subclass=2 inventory_type=18 container_slots=6\n"
                              "2512\tRough Arrow\t\titem_class=6 stackable=200 buy_count=200\n"
                              "38\tRecruit's Shirt\t\titem_class=4 inventory_type=4 stackable=1\n";

std::vector<gamedata::StartItem> listed(std::initializer_list<std::uint32_t> entries)
{
    std::vector<gamedata::StartItem> out;
    for (auto const entry : entries)
        out.push_back({.item = entry});
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(start)

BOOST_AUTO_TEST_CASE(how_many_of_each)
{
    auto const known = gamedata::ItemCards::parse(cards).value();
    using Outfit = std::vector<Begins>;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST((start_outfit(version, 1, listed({38, 117, 159}), known) == Outfit{{38, 1}, {117, 4}, {159, 2}}));
        BOOST_TEST((start_outfit(version, 3, listed({2512, 38, 2101, 9999}), known) == Outfit{{2101, 1}, {2512, 200}, {38, 1}}));
        BOOST_TEST((start_outfit(version, 1, listed({118}), known) == Outfit{{118, 1}}));
    }
    BOOST_TEST((start_outfit(Expansion::wotlk, 6, listed({117}), known) == Outfit{{117, 10}}));
}

// Every race, every class, both sexes: each item is known, and has its place.
BOOST_AUTO_TEST_CASE(the_outfits_of_the_game)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    auto const* const cards_of = std::getenv("CM_REAL_ITEMS");
    if (where == nullptr || cards_of == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA or CM_REAL_ITEMS is not set: passed over");
        return;
    }
    struct Anyone final : Wearer
    {
        [[nodiscard]] std::uint32_t skill(std::uint32_t) const override { return 1; }
        [[nodiscard]] bool knows(std::uint32_t) const override { return false; }
        [[nodiscard]] std::uint32_t faction_rank(std::uint32_t) const override { return 3; }
    };
    std::map<Expansion, char const*> const files{{Expansion::classic, "items_1.12.1.txt"}, {Expansion::tbc, "items_2.4.3.txt"}, {Expansion::wotlk, "items_3.3.5a.txt"}};
    for (auto const& [version, file] : files)
    {
        auto client = gamedata::ClientData::open(where, version);
        BOOST_REQUIRE_MESSAGE(client, client.error());
        auto const outfits = client->read<gamedata::CharStartOutfit>().value();
        auto const known = gamedata::ItemCards::read(std::filesystem::path{cards_of} / file);
        BOOST_REQUIRE_MESSAGE(known, known.error());
        BOOST_TEST_MESSAGE(link::to_string(version) << ": " << known->size() << " cards, " << known->memory() / 1024 << " KiB, " << outfits.size() << " outfits");
        BOOST_TEST(outfits.size() > 80U);
        for (auto const& row : outfits.rows())
        {
            auto const items = gamedata::start_items(outfits, row.race, row.class_id, row.sex);
            auto const outfit = start_outfit(version, row.class_id, items, *known);
            Anyone who;
            who.class_id = row.class_id;
            who.race = row.race;
            Holdings all{version};
            std::deque<ItemKind> kinds;
            std::string text;
            for (auto const& one : outfit)
            {
                Held like;
                auto const card = known->find(one.entry).value();
                like.kind = &kinds.emplace_back(item_kind(one.entry, card.numbers));
                text += std::string{card.name} + " x" + std::to_string(one.count) + ", ";
                BOOST_TEST(all.begin_with(like, one.count, 0, who) == 0U);
            }
            BOOST_TEST(all.sound());
            if (row.class_id != 6) // a death knight earns its first weapon
                BOOST_TEST((all.at({Place::own, slot::main_hand}) != nullptr || all.at({Place::own, slot::ranged}) != nullptr), int{row.race} << " " << int{row.class_id});
            BOOST_TEST(outfit.size() == items.size(), link::to_string(version) << " " << int{row.race} << " " << int{row.class_id} << ": " << text);
            if (row.sex == 0 && (row.race == 1 || row.class_id == 3))
                BOOST_TEST_MESSAGE(link::to_string(version) << ", race " << int{row.race} << ", class " << int{row.class_id} << ": " << text);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
