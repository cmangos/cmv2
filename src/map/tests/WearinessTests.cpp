// SPDX-License-Identifier: MIT
// What a spell leaves behind, for which the same may not be done again for a while: Forbearance, Hypothermia; and how long they refuse. On small tables; and
// those of the clients, with CM_REAL_CLIENT_DATA.
#include "map/tests/DeathPlay.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <bit>
#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using spells::CastResult;

namespace
{

constexpr std::uint8_t paladin = 2;
constexpr std::uint8_t mage = 8;
// Of the clients: data/companions.txt names them.
constexpr std::uint32_t shield = 642;
constexpr std::uint32_t protection = 1022; // of a friend
constexpr std::uint32_t wrath = 31884;
constexpr std::uint32_t lay_on_hands = 633;
constexpr std::uint32_t ice_block = 45438;
constexpr std::uint32_t forbearance = 25771;
constexpr std::uint32_t wrath_marker = 61987;
constexpr std::uint32_t protected_marker = 61988; // of no client
constexpr std::uint32_t hypothermia = 41425;
constexpr std::uint32_t blood_fury = 20572;
constexpr std::uint32_t healed_for_less = 23230;

// As the rows of each client have them, but for how long: 15 s the first, 6 the two others. Nothing recovers.
Magic with_weariness(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t a_friend = 21;
    constexpr std::uint8_t anyone = 25;
    bool const first = version == Expansion::classic;
    bool const last = version == Expansion::wotlk;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::uint8_t lasts, std::uint8_t mechanic, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = all.emplace_back(spell(number, "Of The Test"));
        for (auto const& one : effects)
            add(out, one);
        out.duration_index = lasts;
        out.mechanic = mechanic;
        out.range_index = 5;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    auto const wearies = [](gamedata::Spell& it) {
        it.attributes = 0x24000000;
        it.attributes_ex = 0x30088;
        it.attributes_ex_b = 4;
    };
    auto const guards = [&](gamedata::Spell& it, bool of_a_friend) {
        it.attributes_ex = 0x8000;
        it.attributes_ex_b = 0x200000;
        if (version == Expansion::tbc)
            (of_a_friend ? it.exclude_target_aura_state : it.exclude_caster_aura_state) = 17;
        if (last)
            (of_a_friend ? it.exclude_target_aura_spell : it.exclude_caster_aura_spell) = protected_marker;
    };
    std::uint8_t const mechanic = first ? 25 : 29;
    guards(make(shield, 33, mechanic, {{.effect = 6, .target = itself, .aura = 39, .misc = 127}}), false);
    guards(make(protection, 33, mechanic, {{.effect = 6, .target = a_friend, .aura = 39, .misc = 1}}), true);
    wearies(make(forbearance, 8, 25, {{.effect = 6, .target = first ? a_friend : anyone, .aura = 77, .misc = 25}}));
    make(lay_on_hands, 1, 0, {{.effect = 67, .target = a_friend}});
    if (!first)
    {
        auto& angry = make(wrath, 33, 0, {{.effect = 6, .target = itself, .amount = 20, .aura = 79, .misc = 127}});
        if (last)
            angry.exclude_caster_aura_spell = wrath_marker;
        else
            angry.exclude_caster_aura_state = 17;
        auto& block = make(ice_block, 33, 29, {{.effect = 6, .target = itself, .aura = 12}, {.effect = 6, .target = itself, .aura = 39, .misc = 127}});
        block.attributes_ex = 0x8000;
        block.attributes_ex_b = 0x200000;
        if (last)
            block.exclude_caster_aura_spell = hypothermia;
        else
            block.exclude_caster_aura_state = 19;
        wearies(make(hypothermia, 8, 0, {{.effect = 6, .target = itself, .aura = 4}}));
    }
    if (last)
        make(wrath_marker, 32, 0, {{.effect = 6, .target = itself, .aura = 4}}).attributes = 0x28000180;
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

} // namespace

namespace cm::map::test
{

struct Weary : Deaths
{
    explicit Weary(Expansion given) : Deaths(given)
    {
        shared_tables->set_magic(version, with_weariness(version));
        enter_all();
    }
    Weary(Expansion given, std::shared_ptr<Tables> const& tables) : Deaths(given)
    {
        shared_tables = tables;
        enter_all();
    }
    void enter_all()
    {
        open();
        enter(1, paladin, {shield, protection, wrath, lay_on_hands, blood_fury}, 80);
        enter(2, mage, {ice_block}, 80, home_x + 5);
        enter(3, priest, {}, 80, home_x + 7);
        turn(2);
        told.clear();
    }
    // What those around were told: the spells begun, each with what it says of itself.
    std::string cast_told(Guid who, std::uint32_t what, Guid on = 0)
    {
        told.clear();
        cast(who, what, on);
        turn();
        std::string out;
        for (auto const& one : told)
            if (one.session == 103 && (one.opcode == Opcode::SMSG_SPELL_START || one.opcode == Opcode::SMSG_SPELL_GO))
            {
                bool const start = one.opcode == Opcode::SMSG_SPELL_START;
                auto const head = start ? client::read_spell_start(one.body).value().head : client::read_spell_go(one.body).value().head;
                out += std::format("{}{}{}", out.empty() ? "" : " ", start ? "S" : "G", head.spell);
            }
        return out;
    }
    bool has(Guid who, std::uint32_t spell) { return world::has_aura(map(who), entity(who), spell); }
};

inline std::string once(std::uint32_t spell)
{
    return std::format("S{0} G{0}", spell);
}

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(weariness)

BOOST_DATA_TEST_CASE(a_paladin_is_protected_once, each_version, version)
{
    Weary play{version};
    bool const last = version == Expansion::wotlk;
    auto const behind = (last ? " " + once(wrath_marker) : std::string{}) + " " + once(forbearance);
    auto const on_itself = version == Expansion::classic ? CastResult::immune : CastResult::caster_aurastate;
    auto const on_another = version == Expansion::classic ? CastResult::immune : CastResult::target_aurastate;
    BOOST_TEST(play.cast_told(1, shield) == once(shield) + behind);
    BOOST_TEST(play.has(1, shield));
    BOOST_TEST(play.has(1, forbearance));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_AURASTATE) == 0x10000U) == (version == Expansion::tbc));
    BOOST_TEST(play.cast_told(1, shield).empty());
    BOOST_TEST(play.refused(1) == play.number(on_itself));
    BOOST_TEST(play.cast_told(1, protection, 1).empty());
    BOOST_TEST(play.refused(1) == play.number(on_another));
    // Another is not weary; then it is, and of no more than this.
    BOOST_TEST(play.cast_told(1, protection, 2) == once(protection) + behind);
    BOOST_TEST(play.has(2, forbearance));
    BOOST_TEST(play.cast_told(1, protection, 2).empty());
    BOOST_TEST(play.refused(1) == play.number(on_another));
    play.wait(14s);
    BOOST_TEST(play.cast_told(1, shield).empty());
    play.wait(2s);
    BOOST_TEST(!play.has(1, forbearance));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_AURASTATE) == 0U);
    BOOST_TEST(play.cast_told(1, shield) == once(shield) + behind);
}

// In 2.4.3 it wearies as a shield does; in 3.3.5a, for less time, and comes sooner after one.
BOOST_DATA_TEST_CASE(the_wrath_of_a_paladin, boost::unit_test::data::make({Expansion::tbc, Expansion::wotlk}), version)
{
    Weary play{version};
    bool const last = version == Expansion::wotlk;
    BOOST_TEST(play.cast_told(1, wrath) == (last ? once(wrath_marker) + " " + once(wrath) : once(wrath) + " " + once(forbearance)));
    BOOST_TEST(play.cast_told(1, shield).empty());
    BOOST_TEST(play.refused(1) == play.number(CastResult::caster_aurastate));
    play.wait(last ? 6s : 15s);
    BOOST_TEST(!play.cast_told(1, shield).empty());
    BOOST_TEST(play.cast_told(1, wrath).empty());
    BOOST_TEST(play.refused(1) == play.number(CastResult::caster_aurastate));
    play.wait(7s);
    BOOST_TEST(play.cast_told(1, wrath).empty() == !last);
}

BOOST_DATA_TEST_CASE(who_lays_hands_on_himself, each_version, version)
{
    Weary play{version};
    bool const last = version == Expansion::wotlk;
    BOOST_TEST(play.cast_told(1, lay_on_hands, 2) == once(lay_on_hands));
    BOOST_TEST(play.cast_told(1, lay_on_hands, 1) == once(lay_on_hands) + (last ? " " + once(wrath_marker) + " " + once(forbearance) : std::string{}));
    BOOST_TEST(play.cast_told(1, lay_on_hands, 1).empty() == last);
    if (last)
        BOOST_TEST(play.refused(1) == play.number(CastResult::caster_aurastate));
    BOOST_TEST(play.cast_told(1, lay_on_hands, 2) == once(lay_on_hands));
}

// Before it, and the block that frees the mage of all that harms leaves it there.
BOOST_DATA_TEST_CASE(a_mage_in_the_ice, boost::unit_test::data::make({Expansion::tbc, Expansion::wotlk}), version)
{
    Weary play{version};
    BOOST_TEST(play.cast_told(2, ice_block) == once(hypothermia) + " " + once(ice_block));
    BOOST_TEST(play.has(2, ice_block));
    BOOST_TEST(play.has(2, hypothermia));
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) == 0x40000U) == (version == Expansion::tbc));
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, ice_block);
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, hypothermia); // that one stays
    BOOST_TEST(!play.has(2, ice_block));
    BOOST_TEST(play.cast_told(2, ice_block).empty());
    BOOST_TEST(play.refused(2) == play.number(CastResult::caster_aurastate));
    play.wait(15s);
    BOOST_TEST(!play.cast_told(2, ice_block).empty());
}

BOOST_DATA_TEST_CASE(those_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    Weary play{version, tables};
    for (Guid const one : {1, 2})
        for (auto const field : {Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1})
            play.map(one).set(play.entity(one), field, 5000, {});
    bool const last = version == Expansion::wotlk;
    auto const swings = play.field(1, Field::UNIT_FIELD_BASEATTACKTIME);
    BOOST_TEST(play.cast_told(1, shield) == once(shield) + (last ? " " + once(wrath_marker) : std::string{}) + " " + once(forbearance));
    // Half of its blows, or of their force.
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == (last ? swings : 2 * swings));
    if (last)
        BOOST_TEST(play.field(1, Field::PLAYER_FIELD_MOD_DAMAGE_DONE_PCT) == std::bit_cast<std::uint32_t>(0.5F));
    play.wait(last ? 119s : 59s);
    BOOST_TEST(play.has(1, forbearance));
    play.wait(2s);
    BOOST_TEST(!play.has(1, forbearance));
    if (version == Expansion::classic)
        return;
    BOOST_TEST(play.cast_told(2, ice_block) == once(hypothermia) + " " + once(ice_block));
    play.wait(29s);
    BOOST_TEST(play.has(2, hypothermia));
    play.wait(2s);
    BOOST_TEST(!play.has(2, hypothermia));
    BOOST_TEST(play.cast_told(1, blood_fury) == (last ? std::string{} : once(healed_for_less) + " ") + once(blood_fury));
}

BOOST_AUTO_TEST_SUITE_END()
