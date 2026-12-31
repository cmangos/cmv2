// SPDX-License-Identifier: MIT
// The spells of the real clients that harm at once, when CM_REAL_CLIENT_DATA says where cm_extract wrote them: which are done, and one cast in a duel.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

BOOST_AUTO_TEST_SUITE(damage_of_real_spells)

BOOST_DATA_TEST_CASE(of_the_classes, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = Tables::read(paths::from_utf8(where));
    auto const* const magic = tables->magic(version);
    BOOST_TEST_REQUIRE(magic != nullptr, tables->why_not(version));
    constexpr std::uint32_t of_a_class = 7; // the category of these skills
    std::set<std::uint32_t> all;
    for (auto const& one : magic->spells.abilities.rows())
        if (auto const* const skill = magic->skills.lines.find(one.skill); one.classes != 0 && skill != nullptr && skill->category == of_a_class)
            all.insert(one.spell);
    for (auto const& talent : magic->talents.talents.rows())
        for (auto const spell : talent.spells)
            if (spell != 0)
                all.insert(spell);
    std::size_t active = 0;
    std::size_t done = 0;
    std::map<std::string, int> harm; // by name
    std::map<std::string, int> not_done;
    for (auto const number : all)
    {
        auto const* const spell = magic->spells.client.find(number);
        if (spell == nullptr || spells::is_passive(*spell))
            continue;
        ++active;
        auto const why = world::not_done_here(*spell, version, true, true);
        done += why.empty() ? 1U : 0U;
        if (spells::has_effect(*spell, world::spell_effect::damage))
            ++(why.empty() ? harm[std::string{spell->name}] : not_done[std::string{spell->name} + ": " + why]);
    }
    std::string told = std::format("{}: {} of {} active spells of the classes are done; that harm at once:", link::to_string(version), done, active);
    std::size_t harming = 0;
    for (auto const& [name, count] : harm)
    {
        told += std::format(" {} {},", name, count);
        harming += static_cast<std::size_t>(count);
    }
    BOOST_TEST_MESSAGE(told << " " << harming << " in all");
    if (std::getenv("CM_REAL_DETAILS") != nullptr)
        for (auto const& [name, count] : not_done)
            BOOST_TEST_MESSAGE("  not done, " << count << ": " << name);
    BOOST_TEST(harming > 80U);
    auto const refused = [&](std::uint32_t spell) { return !world::not_done_here(*magic->spells.client.find(spell), version, true, true).empty(); };
    for (std::uint32_t const spell : {116U, 403U, 686U, 585U, 8092U, 8056U}) // frostbolt, lightning bolt, shadow bolt, smite, mind blast, frost shock
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {17U, 1752U, 100U}) // power word: shield, sinister strike, charge
        BOOST_TEST(refused(spell), spell);

    // A frostbolt of the first rank, from a mage of level 60.
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    play.open();
    constexpr std::uint8_t mage = 8;
    play.enter(1, mage, {116, id::duel}, 60);
    play.enter(2, priest, {}, 60, home_x + 10);
    play.turn(2);
    std::string said;
    auto const listener = play.log.add_function({.call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.cast(1, id::duel, 2);
    play.turn();
    play.log.remove(listener);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, said);
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    play.told.clear();
    play.cast(1, 116, 2);
    play.wait(3s);
    auto const told_of = play.heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
    BOOST_TEST_REQUIRE(told_of.size() == 1U);
    auto const damage = client::read_spell_damage(told_of[0]).value();
    BOOST_TEST(damage.damage >= 18U);
    BOOST_TEST(damage.damage <= 40U); // of rank 1: 18 to 20 and little more
    BOOST_TEST(int{damage.schools} == 16);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), 116));
}

BOOST_AUTO_TEST_SUITE_END()
