// SPDX-License-Identifier: MIT
// Every spell of the real clients, when CM_REAL_CLIENT_DATA says where cm_extract wrote them: all are read, all have their
// numbers, and some that everyone knows have those everyone knows. Without it, passed over. With spell_masks.txt beside them, the talents whose
// spells the clients do not say are looked at too.
#include "extract/manifest/Manifest.h"
#include "game/spells/Attributes.h"
#include "game/spells/Checks.h"
#include "game/spells/ClassMasks.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>

using namespace cm::spells;
using cm::gamedata::ClientData;
using cm::gamedata::SpellData;
using cm::link::Expansion;

namespace
{

// What one has with these talents, each at its last rank.
Modifiers talents_of(SpellData const& data, ClassMasks const& masks, std::uint8_t family, std::initializer_list<std::uint32_t> talents)
{
    Modifiers out{data.version, family};
    for (auto const id : talents)
    {
        auto const& talent = *data.find(id);
        for (std::size_t i = 0; i < 3; ++i)
            if (talent.effect_aura.at(i) == 107 || talent.effect_aura.at(i) == 108)
                out.add(static_cast<Op>(talent.effect_misc_value.at(i)), talent.effect_aura.at(i) == 108, masks.of(talent, i), amount(talent, i, {}).at(0));
    }
    return out;
}

// Some talents, on the spells their texts name.
void known_talents(SpellData const& data, ClassMasks const& masks, bool all_masks)
{
    auto const version = data.version;
    bool const vanilla = version == Expansion::classic;
    bool const wotlk = version == Expansion::wotlk;
    auto const of = [&](std::uint32_t id, std::size_t effect, Modifiers const* with) {
        Caster caster;
        caster.level = 60;
        caster.modifiers = with;
        return amount(*data.find(id), effect, caster);
    };
    constexpr std::uint32_t frostbolt = 10181;
    if (vanilla || wotlk || all_masks)
    {
        auto const permafrost = talents_of(data, masks, 3, {12571});
        BOOST_TEST(of(frostbolt, 0, nullptr).at(0) == -40);
        BOOST_TEST(of(frostbolt, 0, &permafrost).at(0) == -50);
        BOOST_TEST(of(frostbolt, 1, &permafrost).least == of(frostbolt, 1, nullptr).least);
        BOOST_TEST(of(frostbolt, 1, &permafrost).most == of(frostbolt, 1, nullptr).most);
        auto const quiet = talents_of(data, masks, 6, {15320}); // Shadow Affinity makes Fade weaker too
        if (!wotlk)
            BOOST_TEST(of(586, 0, &quiet).least == of(586, 0, nullptr).least * 0.75);
    }
    if (vanilla)
    {
        auto const demons = talents_of(data, masks, 5, {18825});
        BOOST_TEST(of(1098, 1, nullptr).at(0) == -40);
        BOOST_TEST(of(1098, 1, &demons).at(0) == -30); // its blows
        BOOST_TEST(of(1098, 2, &demons).at(0) == of(1098, 2, nullptr).at(0) + 10); // its casts
        auto const shield = talents_of(data, masks, 4, {12945});
        Caster warrior;
        warrior.modifiers = &shield;
        BOOST_TEST(charges(*data.find(2565), {}) == 1U);
        BOOST_TEST(charges(*data.find(2565), warrior) == 2U);
    }
    if (version == Expansion::tbc && all_masks)
    {
        // It shares two bits with the bolt; its text says 3%.
        auto const precision = talents_of(data, masks, 3, {29440});
        BOOST_TEST(precision.apply(*data.find(frostbolt), Op::resisted, 0) == 3);
        BOOST_TEST(precision.apply(*data.find(133), Op::resisted, 0) == 3);
    }
    auto const& flash = *data.find(2061);
    auto const healing = talents_of(data, masks, 6, {15356}); // 10%
    if (wotlk) // told to the client by the operation of the damage, for the heals too
        BOOST_TEST(healing.apply(flash, Op::damage, of(2061, 0, &healing).least) == of(2061, 0, nullptr).least * 1.1, boost::test_tools::tolerance(1e-9));
    else
        BOOST_TEST(healing.sum(flash, Op::damage).nothing());
}

} // namespace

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

        ClassMasks masks{version};
        auto const file = root / "spell_masks.txt";
        bool const written = std::filesystem::exists(file);
        if (written)
            BOOST_TEST(masks.add_from(file).has_value());
        else
            BOOST_TEST_MESSAGE("spell_masks.txt is not there: only what the clients say");
        known_talents(data, masks, written);
    }
    BOOST_TEST(versions > 0U);
}
