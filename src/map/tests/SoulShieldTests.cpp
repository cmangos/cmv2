// SPDX-License-Identifier: MIT
// What absorbs, and what goes along with a Power Word: Shield: whom it protects may not be protected so again for a while. On small tables; and the shields of
// the clients, with CM_REAL_CLIENT_DATA.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/SpellDamage.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

// What `who` was told of these two spells: "S17 G17 S6788 G6788".
std::string told_of(Play const& play, Guid who)
{
    std::string out;
    for (auto const& one : play.told)
    {
        if (one.session != 100 + who || (one.opcode != Opcode::SMSG_SPELL_START && one.opcode != Opcode::SMSG_SPELL_GO))
            continue;
        bool const start = one.opcode == Opcode::SMSG_SPELL_START;
        auto const head = start ? client::read_spell_start(one.body).value().head : client::read_spell_go(one.body).value().head;
        out += std::format("{}{}{}:{:x}", out.empty() ? "" : " ", start ? "S" : "G", head.spell, head.flags & 0xFFFFU);
    }
    return out;
}

// What refuses another one, by version: an immunity, a state of the target, an aura it has.
spells::CastResult no_other(Expansion version)
{
    return version == Expansion::classic ? spells::CastResult::immune : spells::CastResult::target_aurastate;
}

} // namespace

BOOST_AUTO_TEST_SUITE(shields_of_the_soul)

BOOST_DATA_TEST_CASE(one_then_no_other_for_a_while, each_version, version)
{
    Play play{version};
    play.open();
    play.enter(1, priest, {id::soul_shield}, 60);
    play.enter(2, priest, {id::soul_shield}, 60, home_x + 5);
    play.turn(2);
    for (Guid const on : {2U, 1U}) // on another, on oneself
    {
        auto const has = [&](std::uint32_t spell) { return world::has_aura(play.map(on), play.entity(on), spell); };
        play.told.clear();
        play.cast(1, id::soul_shield, on);
        BOOST_TEST(play.refused(1) == -1);
        play.turn();
        BOOST_TEST(told_of(play, 2) == "S61402:2 G61402:100 S6788:b G6788:109");
        BOOST_TEST(has(id::soul_shield));
        BOOST_TEST(has(id::weakened_soul));
        BOOST_TEST((play.field(on, Field::UNIT_FIELD_AURASTATE) == 0x20000U) == (version == Expansion::tbc));
        // By nobody.
        for (Guid const by : {1U, 2U})
        {
            play.told.clear();
            play.cast(by, id::soul_shield, on);
            BOOST_TEST(play.refused(by) == play.number(no_other(version)));
        }
        play.wait(15s);
        BOOST_TEST(!has(id::weakened_soul));
        BOOST_TEST(play.field(on, Field::UNIT_FIELD_AURASTATE) == 0U);
        play.told.clear();
        play.cast(2, id::soul_shield, on);
        BOOST_TEST(play.refused(2) == -1);
        play.wait(15s);
    }
}

// What it takes is told on each blow; a cast is not put back by what it takes whole; it goes when it is empty, and the rest is lost.
BOOST_DATA_TEST_CASE(what_it_takes, each_version, version)
{
    Fight play{version, 60};
    world::learn(play.map(1), play.entity(1), id::soul_shield);
    world::learn(play.map(1), play.entity(1), id::shock);
    world::learn(play.map(2), play.entity(2), id::soul_shield);
    play.cast(2, id::soul_shield, 2);
    play.wait(1s);
    BOOST_TEST_REQUIRE(world::has_aura(play.map(2), play.entity(2), id::soul_shield));
    play.told.clear();
    play.cast(2, id::lesser_heal, 2);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> did; // what is lost, what is absorbed
    for (int i = 0; i < 6; ++i)
    {
        play.told.clear();
        play.cast(1, id::shock, 2);
        play.turn();
        auto const all = play.damages(2);
        BOOST_TEST_REQUIRE(all.size() == 1U, i << ", refused: " << play.refused(1));
        did.emplace_back(all[0].damage, all[0].absorbed);
        BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_DELAYED).size() == (i == 5 ? 1U : 0U));
        BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::soul_shield) == (i < 4));
    }
    for (std::size_t i = 0; i < did.size(); ++i)
        BOOST_TEST((did[i] == (i < 5 ? std::pair{0U, 20U} : std::pair{20U, 0U})), i << ": " << did[i].first << " " << did[i].second);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::weakened_soul)); // it stays
}

BOOST_DATA_TEST_CASE(those_of_the_clients, each_version, version)
{
    constexpr std::uint8_t mage = 8;
    constexpr std::uint8_t warlock = 9;
    constexpr std::uint32_t word_shield = 17;     // 44, and by its level 48 at most; then what heals
    constexpr std::uint32_t ice_barrier = 11426;  // 438, and more by level: 454 at most
    constexpr std::uint32_t mana_shield = 1463;   // 120, two of mana each
    constexpr std::uint32_t shadow_ward = 6229;   // 290
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    Play play{version};
    play.shared_tables = tables;
    play.open();
    play.enter(1, priest, {word_shield}, 60);
    play.enter(2, mage, {ice_barrier, mana_shield}, 60, home_x + 5);
    play.enter(3, warlock, {shadow_ward}, 60, home_x + 7);
    play.turn(2);
    for (Guid const one : {1, 2, 3})
        for (auto const field : {Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1})
            play.map(one).set(play.entity(one), field, 5000, {});
    auto const left_of = [&](Guid who, std::uint32_t spell) {
        for (auto const& aura : play.map(who).registry().get<world::Auras>(play.entity(who)).all)
            if (aura.spell == spell)
                return aura.amounts[0];
        return -1;
    };
    struct One
    {
        Guid by;
        std::uint32_t spell;
        std::int32_t least;
        std::int32_t most;
    };
    for (auto const& it : {One{1, word_shield, 44, 48}, One{2, ice_barrier, 438, 455}, One{2, mana_shield, 120, 120}, One{3, shadow_ward, 290, 290}})
    {
        play.told.clear();
        play.cast(it.by, it.spell, it.spell == word_shield ? 1 : 0);
        BOOST_TEST(play.refused(it.by) == -1, it.spell << ": " << play.refused(it.by));
        play.wait(1600ms);
        auto const left = left_of(it.by, it.spell);
        BOOST_TEST((left >= it.least && left <= it.most), it.spell << ": " << left);
    }
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), 6788));
    play.wait(3s); // its own recovery
    play.told.clear();
    play.cast(1, word_shield, 1);
    BOOST_TEST(play.refused(1) == play.number(no_other(version)));
    // One that costs mana takes after the others; what is of fire is nothing to a ward against the shadow.
    auto const hit = [&](Guid who, std::uint8_t schools, std::uint32_t amount) {
        auto shields = world::shields_of(play.map(who), play.entity(who));
        auto const took = combat::absorb(shields.all, schools, amount, shields.mana);
        world::keep(play.map(who), play.entity(who), shields, took.mana);
        return std::pair{took.damage, took.mana};
    };
    auto const barrier = static_cast<std::uint32_t>(left_of(2, ice_barrier));
    BOOST_TEST((hit(2, 4, barrier) == std::pair{barrier, 0U}));
    BOOST_TEST(left_of(2, ice_barrier) == -1);
    bool const physical_alone = version == Expansion::classic; // Mana Shield
    BOOST_TEST((hit(2, 1, 50) == std::pair{50U, version == Expansion::wotlk ? 75U : 100U}));
    BOOST_TEST((hit(2, 4, 50).first == (physical_alone ? 0U : 50U)));
    BOOST_TEST(hit(3, 4, 50).first == 0U);
    BOOST_TEST(hit(3, 32, 300).first == 290U);
    BOOST_TEST(left_of(3, shadow_ward) == -1);
}

BOOST_AUTO_TEST_SUITE_END()
