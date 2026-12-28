// SPDX-License-Identifier: MIT
// The client.db of real clients, with what it takes to read it: CM_REAL_CLIENT_DATA=<where cm_extract wrote>. It is no one's
// but its owner's: without it, passed over.
#include "gamedata/CharacterRules.h"
#include "gamedata/Spells.h"
#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <chrono>
#include <cstdlib>
#include <format>
#include <string>

using namespace cm::gamedata;
using cm::link::Expansion;

namespace
{

template <class F>
auto timed(std::string const& what, F&& work)
{
    auto const start = std::chrono::steady_clock::now();
    auto result = work();
    std::chrono::duration<double, std::milli> const took = std::chrono::steady_clock::now() - start;
    BOOST_TEST_MESSAGE(std::format("{}: {:.1f} ms", what, took.count()));
    BOOST_TEST_REQUIRE(result.has_value(), (result ? "" : result.error()));
    return std::move(*result);
}

// How many of each the character screen offers: skins, faces (of the first skin), styles, hair colours, facial hairs.
std::string looks(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex)
{
    Appearance good;
    while (good.face < 32 && !looks_allowed(data, race, class_id, sex, good))
        ++good.face;
    BOOST_TEST(good.face < 32);
    std::string out;
    for (auto const which : {&Appearance::skin, &Appearance::face, &Appearance::hair_style, &Appearance::hair_color,
                             &Appearance::facial_hair})
    {
        int count = 0;
        for (std::uint8_t value = 0; value < 64; ++value)
        {
            auto look = good;
            look.*which = value;
            count += looks_allowed(data, race, class_id, sex, look) ? 1 : 0;
        }
        out += std::format("{} ", count);
    }
    return out;
}

} // namespace

BOOST_AUTO_TEST_CASE(real_data)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    std::size_t versions = 0;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto const name = std::string{cm::link::to_string(version)};
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            continue;
        ++versions;
        auto client = timed(name + ", opened", [&] { return ClientData::open(root, version); });
        auto const data = timed(name + ", characters", [&] { return CharacterData::read(client); });
        auto const spells = timed(name + ", spells", [&] { return client.read<Spell>(); });
        BOOST_TEST_MESSAGE(std::format("{}: {} spells of {} bytes, {:.1f} MiB; characters, {:.2f} MiB", name, spells.size(), sizeof(Spell),
                                       static_cast<double>(spells.memory()) / (1 << 20),
                                       static_cast<double>(data.races.memory() + data.classes.memory() + data.combinations.memory() +
                                                           data.outfits.memory() + data.sections.memory() + data.facial_hairs.memory() +
                                                           data.skills.memory() + data.skill_rules.memory()) /
                                           (1 << 20)));
        std::size_t combinations = 0;
        for (std::uint8_t race = 0; race < 40; ++race)
            for (std::uint8_t class_id = 0; class_id < 20; ++class_id)
            {
                if (!go_together(data, race, class_id))
                    continue;
                ++combinations;
                for (std::uint8_t sex = 0; sex < 2; ++sex)
                {
                    BOOST_TEST(start_items(data, race, class_id, sex).size() > 2U, name << " " << int{race} << " " << int{class_id});
                    auto const offered = looks(data, race, class_id, sex); // not in the message: it tests too
                    BOOST_TEST_MESSAGE(std::format("looks {} race {} class {} sex {}: {}", name, race, class_id, sex, offered));
                }
                BOOST_TEST(skills_open_to(data, race, class_id).size() > 10U);
            }
        BOOST_TEST(combinations == (version == Expansion::classic ? 40U : version == Expansion::tbc ? 52U : 62U));
        BOOST_TEST(spells.find(133) != nullptr);
    }
    BOOST_TEST(versions > 0U);
}
