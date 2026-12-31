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

namespace
{

// The spell is cast by one of this class, of level 60, on a priest beside it: both asked for the duel by its real spell.
std::unique_ptr<Play> in_a_duel(std::shared_ptr<Tables const> const& tables, Expansion version, std::uint8_t class_id, std::uint32_t spell)
{
    auto out = std::make_unique<Play>(version);
    auto& play = *out;
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    play.open();
    play.enter(1, class_id, {spell, id::duel}, 60);
    play.enter(2, priest, {}, 60, home_x + 10);
    play.turn(2);
    std::string said;
    auto const listener = play.log.add_function({.call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.cast(1, id::duel, 2);
    play.turn();
    BOOST_TEST_REQUIRE(play.refused(1) == -1, said);
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    play.told.clear();
    play.cast(1, spell, 2);
    play.log.remove(listener);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, said);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(damage_of_real_spells)

// By the spells that teach it alone: to speak a language, or to dispel, is another matter.
BOOST_DATA_TEST_CASE(who_parries, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    constexpr std::uint8_t warrior = 1;
    constexpr std::uint32_t parry = 3127;
    constexpr std::uint32_t common = 668;
    constexpr std::uint32_t dispel_magic = 527;
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    play.open();
    play.enter(1, warrior, {parry}, 10);
    play.enter(2, priest, {common, dispel_magic}, 10);
    play.turn(2);
    BOOST_TEST(play.field(1, Field::PLAYER_PARRY_PERCENTAGE) != 0U);
    BOOST_TEST(play.field(2, Field::PLAYER_PARRY_PERCENTAGE) == 0U);
}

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
    for (std::uint32_t const spell : {589U, 172U, 348U, 133U, 8050U, 8921U, 689U}) // shadow word: pain, corruption, immolate, fireball, flame shock, moonfire, drain life
        BOOST_TEST(!refused(spell), spell);
    for (std::uint32_t const spell : {17U, 1752U, 100U, 980U, 603U, 772U}) // power word: shield, sinister strike, charge, curse of agony, curse of doom, rend
        BOOST_TEST(refused(spell), spell);

    // A frostbolt of the first rank, from a mage of level 60.
    constexpr std::uint8_t mage = 8;
    constexpr std::uint8_t warlock = 9;
    {
        auto const play = in_a_duel(tables, version, mage, 116);
        play->wait(3s);
        auto const told_of = play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
        BOOST_TEST_REQUIRE(told_of.size() == 1U);
        auto const damage = client::read_spell_damage(told_of[0]).value();
        BOOST_TEST(damage.damage >= 18U);
        BOOST_TEST(damage.damage <= 40U); // of rank 1: 18 to 20 and little more
        BOOST_TEST(int{damage.schools} == 16);
        BOOST_TEST(world::has_aura(play->map(2), play->entity(2), 116));
    }

    // Those that harm for a time, of the first rank: as many ticks and as much as their own words say.
    struct Lasting
    {
        std::uint8_t class_id = 0;
        std::uint32_t spell = 0;
        std::size_t ticks = 0;
        std::uint32_t each = 0;
        std::uint8_t school = 0;
        bool strikes_too = false;
    };
    for (auto const& it : {Lasting{warlock, 172, 4, 10, 32, false}, Lasting{priest, 589, 6, 5, 32, false}, Lasting{warlock, 348, 5, 4, 4, true}, Lasting{mage, 133, 2, 1, 4, true}})
    {
        auto const play = in_a_duel(tables, version, it.class_id, it.spell);
        play->wait(25s);
        auto const told_of = play->heard(2, Opcode::SMSG_PERIODICAURALOG);
        BOOST_TEST(told_of.size() == it.ticks, it.spell);
        for (auto const& body : told_of)
        {
            auto const tick = client::read_periodic_damage_log(body).value().damage;
            BOOST_TEST(tick.spell == it.spell);
            BOOST_TEST(tick.damage == it.each, it.spell);
            BOOST_TEST(int{tick.schools} == int{it.school}, it.spell);
        }
        BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).size() == (it.strikes_too ? 1U : 0U), it.spell);
        BOOST_TEST(!world::has_aura(play->map(2), play->entity(2), it.spell));
    }
    // One that a priest holds, before 3.3.5a: three ticks. A warlock's drain: five, each for itself too.
    if (version != Expansion::wotlk)
    {
        auto const play = in_a_duel(tables, version, priest, 15407);
        play->wait(10s);
        BOOST_TEST(play->heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 3U);
    }
    auto const play = in_a_duel(tables, version, warlock, 689);
    play->wait(10s);
    BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).size() == 5U);
    BOOST_TEST(play->heard(2, Opcode::SMSG_SPELLHEALLOG).size() == 5U);
}

BOOST_AUTO_TEST_SUITE_END()
