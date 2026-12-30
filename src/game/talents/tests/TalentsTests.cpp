// SPDX-License-Identifier: MIT
#include "extract/manifest/Manifest.h"
#include "game/talents/Rules.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <format>

using namespace cm::talents;
using cm::gamedata::Table;
using cm::link::Expansion;

namespace
{

constexpr std::uint8_t priest = 5;
constexpr std::uint8_t mage = 8;

Data small()
{
    Data out;
    out.version = Expansion::wotlk;
    out.trees = Table<Tree>{{{.id = 1, .classes = 1U << (priest - 1)}, {.id = 2, .classes = 1U << (priest - 1)}, {.id = 3, .classes = 1U << (mage - 1)}, {.id = 4}}};
    out.talents = Table<Talent>{{
        {.id = 10, .tree = 1, .tier = 0, .spells = {101, 102, 103, 104, 105}},
        {.id = 11, .tree = 1, .tier = 0, .spells = {111, 112}},
        {.id = 12, .tree = 1, .tier = 1, .spells = {121}, .needs = {11}, .needs_rank = {1}},
        {.id = 13, .tree = 1, .tier = 1, .spells = {131, 132, 133, 134, 135}, .needs = {999}}, // gone from the trees
        {.id = 14, .tree = 1, .tier = 2, .spells = {141}},
        {.id = 15, .tree = 2, .tier = 0, .spells = {151, 152, 153, 154, 155}, .needs_spell = 339},
        {.id = 16, .tree = 3, .tier = 0, .spells = {161}},
        {.id = 17, .tree = 4, .tier = 0, .spells = {171}},
        {.id = 18, .tree = 4, .tier = 0, .spells = {171}},
    }};
    out.glyphs = Table<Glyph>{{{.id = 1, .spell = 201, .kind = 0}, {.id = 2, .spell = 202, .kind = 1}}};
    out.glyph_sockets = Table<Socket>{{{.id = 1}, {.id = 21, .kind = 0, .place = 1}, {.id = 22, .kind = 1, .place = 2}}};
    out.index();
    return out;
}

Refusal ask(std::vector<Rank> const& learned, std::uint32_t points, Rank const& wanted, bool knows = true)
{
    return check(small(), priest, learned, points, wanted, [knows](std::uint32_t spell) { return knows && spell == 339; });
}

} // namespace

BOOST_TEST_DONT_PRINT_LOG_VALUE(Refusal)

BOOST_AUTO_TEST_CASE(what_another_player_is_told)
{
    auto data = small();
    data.trees = Table<Tree>{{{.id = 1, .classes = 1U << (priest - 1), .order = 1}, {.id = 2, .classes = 1U << (priest - 1), .order = 0}, {.id = 3, .classes = 1U << (mage - 1)}}};
    // The second tree is the first: 5 ranks; then 5, 2, 1, 5, 1.
    std::vector<Rank> const learned{{15, 4}, {10, 0}, {11, 1}, {14, 0}, {16, 0}, {13, 7}}; // of another class, and no such rank: not told
    std::vector<std::uint8_t> const bits{1U << 4 | 1U << 5, 1U << (11 - 7), 1U << (18 - 14)};
    BOOST_TEST(data.told_to_who_inspects(priest, learned) == bits, boost::test_tools::per_element());
    BOOST_TEST(data.told_to_who_inspects(mage, {}).size() == 1U);
}

BOOST_AUTO_TEST_CASE(what_the_client_has)
{
    auto const data = small();
    BOOST_TEST(data.talents.find(11)->ranks() == 2);
    BOOST_TEST((data.rank_of(103, priest) == Rank{10, 2}));
    BOOST_TEST(!data.rank_of(103, mage).has_value()); // another class's
    BOOST_TEST(!data.rank_of(171, priest).has_value()); // a pet's
    BOOST_TEST(!data.rank_of(0, priest).has_value());
    BOOST_TEST(data.spell_of({11, 1}) == 112U);
    BOOST_TEST(data.spell_of({11, 2}) == 0U);
    BOOST_TEST(data.spell_of({77, 0}) == 0U);
    BOOST_TEST(data.socket(0)->id == 21U);
    BOOST_TEST(data.socket(1)->id == 22U);
    BOOST_TEST(data.socket(2) == nullptr);
}

BOOST_AUTO_TEST_CASE(the_points_of_a_level)
{
    BOOST_TEST(points_at(1) == 0U);
    BOOST_TEST(points_at(9) == 0U);
    BOOST_TEST(points_at(10) == 1U);
    BOOST_TEST(points_at(60) == 51U);
    BOOST_TEST(points_at(70) == 61U);
    BOOST_TEST(points_at(80) == 71U);
    BOOST_TEST(spent({}) == 0U);
    BOOST_TEST(spent(std::vector<Rank>{{10, 4}, {11, 0}}) == 6U);
}

BOOST_AUTO_TEST_CASE(what_may_be_learned)
{
    BOOST_TEST(ask({}, 1, {10, 0}) == Refusal::none);
    BOOST_TEST(ask({}, 0, {10, 0}) == Refusal::not_enough_points);
    BOOST_TEST(ask({{10, 0}}, 2, {10, 1}) == Refusal::none);
    BOOST_TEST(ask({{10, 0}}, 1, {10, 1}) == Refusal::not_enough_points);
    // Several at once cost them all.
    BOOST_TEST(ask({}, 5, {10, 4}) == Refusal::none);
    BOOST_TEST(ask({}, 4, {10, 4}) == Refusal::not_enough_points);
    BOOST_TEST(ask({{10, 1}}, 4, {10, 4}) == Refusal::not_enough_points);
    BOOST_TEST(ask({{10, 1}}, 5, {10, 4}) == Refusal::none);
    BOOST_TEST(ask({{10, 2}}, 9, {10, 2}) == Refusal::known_already);
    BOOST_TEST(ask({{10, 2}}, 9, {10, 0}) == Refusal::known_already);
    BOOST_TEST(ask({}, 9, {11, 2}) == Refusal::no_such_rank);
    BOOST_TEST(ask({}, 9, {11, 200}) == Refusal::no_such_rank);
    BOOST_TEST(ask({}, 9, {77, 0}) == Refusal::no_such_talent);
    BOOST_TEST(ask({}, 9, {16, 0}) == Refusal::no_such_talent); // a mage's
    BOOST_TEST(ask({}, 9, {17, 0}) == Refusal::no_such_talent); // a pet's
    // More spent than it has, after a level lost: nothing more.
    BOOST_TEST(ask({{10, 4}}, 3, {11, 0}) == Refusal::not_enough_points);
}

BOOST_AUTO_TEST_CASE(what_a_talent_asks)
{
    // Its tier.
    BOOST_TEST(ask({{10, 3}}, 20, {13, 0}) == Refusal::tree_too_small);
    BOOST_TEST(ask({{10, 4}}, 20, {13, 0}) == Refusal::none);
    BOOST_TEST(ask({{15, 4}}, 20, {13, 0}) == Refusal::tree_too_small); // those of another tree
    BOOST_TEST(ask({{10, 4}, {13, 3}}, 20, {14, 0}) == Refusal::tree_too_small);
    BOOST_TEST(ask({{10, 4}, {13, 4}}, 20, {14, 0}) == Refusal::none);
    BOOST_TEST(ask({{10, 4}, {14, 0}, {13, 3}}, 20, {14, 0}) == Refusal::known_already);
    // The one before it, at its rank.
    BOOST_TEST(ask({{10, 4}}, 20, {12, 0}) == Refusal::needs_another);
    BOOST_TEST(ask({{10, 4}, {11, 0}}, 20, {12, 0}) == Refusal::needs_another);
    BOOST_TEST(ask({{10, 4}, {11, 1}}, 20, {12, 0}) == Refusal::none);
    // A spell.
    BOOST_TEST(ask({}, 20, {15, 0}, false) == Refusal::needs_a_spell);
    BOOST_TEST(ask({}, 20, {15, 0}, true) == Refusal::none);
}

BOOST_AUTO_TEST_CASE(what_it_costs_to_forget)
{
    constexpr std::uint32_t gold = 10'000;
    std::uint32_t last = 0;
    for (auto const price : {1U, 5U, 10U, 15U, 20U, 25U, 30U, 35U, 40U, 45U, 50U, 50U})
    {
        last = forget_price(last, 0);
        BOOST_TEST(last == price * gold);
    }
    BOOST_TEST(forget_price(50 * gold, 1) == 45 * gold);
    BOOST_TEST(forget_price(50 * gold, 8) == 10 * gold);
    BOOST_TEST(forget_price(50 * gold, 4'000'000'000) == 10 * gold);
    BOOST_TEST(forget_price(10 * gold, 1) == 10 * gold);
    BOOST_TEST(forget_price(5 * gold, 12) == 10 * gold); // it still goes up to there
    BOOST_TEST(forget_price(gold, 12) == 5 * gold);
    BOOST_TEST(forget_price(0xFFFFFFFF, 0) == 50 * gold);
}

BOOST_AUTO_TEST_CASE(the_sockets_of_a_level)
{
    BOOST_TEST(open_sockets(14) == 0U);
    BOOST_TEST(open_sockets(15) == 3U);
    BOOST_TEST(open_sockets(29) == 3U);
    BOOST_TEST(open_sockets(30) == 11U);
    BOOST_TEST(open_sockets(49) == 11U);
    BOOST_TEST(open_sockets(50) == 15U);
    BOOST_TEST(open_sockets(69) == 15U);
    BOOST_TEST(open_sockets(70) == 31U);
    BOOST_TEST(open_sockets(79) == 31U);
    BOOST_TEST(open_sockets(80) == 63U);
}

// The trees of the real clients: every class can spend every point it will ever have, and each talent can be learned.
BOOST_AUTO_TEST_CASE(real_trees)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            continue;
        auto client = cm::gamedata::ClientData::open(root, version);
        BOOST_TEST_REQUIRE(client.has_value());
        auto const read = Data::read(*client);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        auto const& data = *read;
        BOOST_TEST(data.talents.size() == (version == Expansion::classic ? 432U : version == Expansion::tbc ? 579U : 892U));
        BOOST_TEST(data.glyphs.size() == (version == Expansion::wotlk ? 362U : 0U));
        for (std::size_t place = 0; place < sockets; ++place)
            BOOST_TEST((data.socket(place) != nullptr) == (version == Expansion::wotlk));
        auto const points = points_at(version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80);
        for (std::uint8_t class_id = 1; class_id <= 11; ++class_id)
        {
            std::vector<Rank> all;
            for (bool more = true; more;) // without counting the points: the whole of its three trees
            {
                more = false;
                for (auto const& talent : data.talents.rows())
                {
                    if (!data.is_for(talent, class_id))
                        continue;
                    auto const at = std::ranges::find(all, talent.id, &Rank::talent);
                    Rank const next{talent.id, static_cast<std::uint8_t>(at == all.end() ? 0 : at->rank + 1)};
                    if (check(data, class_id, all, 10'000, next, [](std::uint32_t) { return true; }) != Refusal::none)
                        continue;
                    more = true;
                    if (at == all.end())
                        all.push_back(next);
                    else
                        *at = next;
                    BOOST_TEST((data.rank_of(data.spell_of(next), class_id) == next));
                }
            }
            std::size_t its = 0;
            for (auto const& talent : data.talents.rows())
                its += data.is_for(talent, class_id) ? 1 : 0;
            BOOST_TEST(all.size() == its);
            BOOST_TEST((its == 0 || spent(all) >= points));
        }
    }
}
