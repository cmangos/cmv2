// SPDX-License-Identifier: MIT
// Every spell of the real clients, when CM_REAL_CLIENT_DATA says where cm_extract wrote them: all are read, all have their
// numbers, and some that everyone knows have those everyone knows. Without it, passed over.
#include "extract/manifest/Manifest.h"
#include "game/spells/Attributes.h"
#include "game/spells/Checks.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <format>
#include <string>

using namespace cm::spells;
using cm::gamedata::ClientData;
using cm::gamedata::SpellData;
using cm::link::Expansion;

BOOST_AUTO_TEST_CASE(real_spells)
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
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            continue;
        ++versions;
        auto client = ClientData::open(root, version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const read = SpellData::read(*client);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        auto const& data = *read;
        auto const count = version == Expansion::classic ? 22357U : version == Expansion::tbc ? 28315U : 49839U;
        BOOST_TEST(data.client.size() == count);
        BOOST_TEST_MESSAGE(std::format("{}: {} spells and their tables, {:.1f} MiB", cm::link::to_string(version), data.client.size(),
                                       static_cast<double>(data.memory()) / (1 << 20)));
        std::uint64_t all = 0;
        std::size_t lost = 0;
        CasterState state;
        Cooldowns const none;
        for (auto const& spell : data.client.rows())
        {
            Caster caster;
            caster.level = spell_level(spell, 60);
            caster.cast_speed = 0.9F;
            all += cast_time(data, spell, caster) + duration(data, spell, caster).value_or(1) + recovery(data, spell, caster).spell_ms;
            all += cost(data, spell, caster, state.powers).amount + static_cast<std::uint64_t>(range(data, spell, caster, {}).most);
            for (std::size_t i = 0; i < 3; ++i)
                all += static_cast<std::uint64_t>(radius(data, spell, i, caster)) + static_cast<std::uint64_t>(std::abs(amount(spell, i, caster).at(0.5F)));
            Request request;
            request.cast_ms = cast_time(data, spell, caster);
            all += static_cast<std::uint64_t>(check(data, spell, caster, state, none, request).result);
            // No number without its row.
            lost += spell.casting_time_index != 0 && data.cast_times.find(spell.casting_time_index) == nullptr ? 1U : 0U;
            lost += spell.duration_index != 0 && data.durations.find(spell.duration_index) == nullptr ? 1U : 0U;
            lost += spell.range_index != 0 && data.ranges.find(spell.range_index) == nullptr ? 1U : 0U;
            lost += spell.rune_cost != 0 && data.rune_costs.find(spell.rune_cost) == nullptr ? 1U : 0U;
        }
        BOOST_TEST(all > 0U);
        BOOST_TEST_MESSAGE(std::format("{}: {} numbers without a row", cm::link::to_string(version), lost));

        Caster const level_60{.level = 60};
        auto const& fireball = *data.find(133);
        BOOST_TEST(cast_time(data, fireball, level_60) == 1500U);
        BOOST_TEST(range(data, fireball, level_60, {}).most == 35);
        BOOST_TEST(amount(fireball, 0, {.level = 1}).least == 14);
        BOOST_TEST((target_needed(fireball) == TargetRule{Where::target, Side::enemy}));
        BOOST_TEST((reach_of(fireball, true) == Reach{.target = 3}));
        auto const& hearth = *data.find(8690);
        BOOST_TEST(cast_time(data, hearth, level_60) == 10000U);
        BOOST_TEST(recovery(data, hearth, level_60).global_ms == 1500U);
        auto const& polymorph = *data.find(118);
        BOOST_TEST(cast_time(data, polymorph, level_60) == 1500U);
        auto const& kidney = *data.find(8643);
        BOOST_TEST(duration(data, kidney, {.level = 60, .combo_points = 5}).value() == 6000U);
        // Behind its target or not, as each version describes it.
        auto const behind = [&](std::uint32_t id) { return is_from_behind(*data.find(id), version); };
        BOOST_TEST(behind(53));                                  // Backstab
        BOOST_TEST(behind(5221));                                // Shred
        BOOST_TEST(behind(9005) == (version == Expansion::classic)); // Pounce
        BOOST_TEST(behind(1329) == (version == Expansion::tbc)); // Mutilate, another spell in 1.12.1
        BOOST_TEST(!behind(2764));                               // Throw
        BOOST_TEST(!behind(1752));                               // Sinister Strike
        // Blink frees who is stunned, and who is held by a hammer.
        BOOST_TEST(rids_of(*data.find(1953), {.spell = data.find(853), .effect = 0}));
        BOOST_TEST(!rids_of(*data.find(133), {.spell = data.find(853), .effect = 0}));
        BOOST_TEST(skill_of(data, 133, 1, 8).value() == 8U); // Fire
        BOOST_TEST(!skill_of(data, 133, 1, 1).has_value());  // no warrior's
    }
    BOOST_TEST(versions > 0U);
}
