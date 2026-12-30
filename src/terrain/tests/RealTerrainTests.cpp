// SPDX-License-Identifier: MIT
// The terrain of real clients: CM_REAL_CLIENT_DATA=<where cm_extract wrote>. It is no one's but its owner's: without it,
// passed over.
#include "terrain/Terrains.h"

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <random>

using namespace cm;
using link::Expansion;
using namespace cm::terrain;

BOOST_AUTO_TEST_SUITE(real_terrain)

BOOST_AUTO_TEST_CASE(places_everybody_knows)
{
    auto const* const root = std::getenv("CM_REAL_CLIENT_DATA");
    if (root == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    for (auto const e : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            using Clock = std::chrono::steady_clock;
            auto const from = Clock::now();
            auto const terrains = Terrains::open(root, e);
            std::chrono::duration<double, std::milli> const took = Clock::now() - from;
            BOOST_TEST_MESSAGE(std::format("{}: {} maps, {:.1f} MiB, opened in {:.0f} ms", link::to_string(e), terrains.maps(),
                                           static_cast<double>(terrains.size()) / (1U << 20), took.count()));
            for (auto const& line : terrains.said())
                BOOST_TEST_MESSAGE("  " << line);
            if (terrains.maps() == 0)
                continue;
            // Farley, the innkeeper of the Lion's Pride Inn: in Goldshire (87), of Elwynn Forest (12), over its cellar.
            auto const farley = terrains.at(0, -9462.66F, 16.19F, 57.0F);
            BOOST_TEST(farley.area == 87U);
            BOOST_TEST(farley.zone == 12U);
            BOOST_TEST((farley.ground == Ground::known));
            BOOST_TEST(std::abs(farley.height - 56.96F) < 0.1F);
            BOOST_TEST(farley.building);
            // One does not see the lake from behind the bar.
            BOOST_TEST(!terrains.sees(0, {-9462.66, 16.19, 59}, {-9450, -100, 62}));
            BOOST_TEST(terrains.sees(0, {-9462.66, 16.19, 59}, {-9461, 14, 59}));
            // The bank of Ironforge, that the terrain says of Dun Morogh; and its lava.
            auto const bank = terrains.at(0, -4891.9F, -991.6F, 504);
            BOOST_TEST(bank.zone == 1537U);
            BOOST_TEST((bank.ground == Ground::known));
            auto const forge = terrains.at(0, -4800, -1108, 499);
            BOOST_TEST(forge.zone == 1537U);
            // A canal of Stormwind.
            auto const canal = terrains.at(0, -8740, 720, 97);
            BOOST_TEST(std::abs(canal.height - 85.89F) < 0.01F);
            BOOST_TEST_REQUIRE(canal.water.has_value());
            BOOST_TEST(std::abs(canal.water->level - 95.47F) < 0.01F);
            // Crystal Lake, beside it.
            auto const lake = terrains.at(0, -9450, -200, 57);
            BOOST_TEST((lake.ground == Ground::known));
            BOOST_TEST(std::abs(lake.height - 48.6F) < 0.1F);
            BOOST_TEST_REQUIRE(lake.water.has_value());
            BOOST_TEST((lake.water->kind == Liquid::water));
            BOOST_TEST(std::abs(lake.water->level - 57.63F) < 0.01F);
            // The sea off Westfall.
            auto const sea = terrains.at(0, -10500, 2500, 5.0F);
            BOOST_TEST_REQUIRE(sea.water.has_value());
            BOOST_TEST((sea.water->kind == Liquid::ocean));
            BOOST_TEST(std::abs(sea.water->level) < 0.01F);

            std::mt19937 draw{1};
            std::uniform_real_distribution<float> north{-11000, 3000};
            std::uniform_real_distribution<float> west{-4500, 2500};
            constexpr int questions = 1'000'000;
            std::vector<std::pair<float, float>> points(questions);
            for (auto& [x, y] : points)
                x = north(draw), y = west(draw);
            int known = 0;
            auto const begun = Clock::now();
            for (auto const& [x, y] : points)
                known += terrains.at(0, x, y, 100).ground == Ground::known ? 1 : 0;
            std::chrono::duration<double, std::nano> const each = Clock::now() - begun;
            BOOST_TEST_MESSAGE(std::format("  {:.0f} ns a question, anywhere on the map 0; {:.0f} % known", each.count() / questions, known * 100.0 / questions));
        }
}

BOOST_AUTO_TEST_SUITE_END()
