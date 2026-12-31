// SPDX-License-Identifier: MIT
// What the auras of a player keep away and take away, auras dispelled and stolen, and what holds less and less: in a duel of 1 and 2, before a third one.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Combat.h"
#include "game/client/packets/Dispels.h"
#include "game/client/packets/Objects.h"
#include "map/world/Blows.h"
#include "map/world/Dispels.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Immunities.h"
#include "rules/Rules.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::Miss;

namespace cm::map::test
{

namespace id
{
inline constexpr std::uint32_t bubble = 62000;
inline constexpr std::uint32_t late_bubble = 62001; // leaves what is there
inline constexpr std::uint32_t banish = 62002;
inline constexpr std::uint32_t freedom = 62003;
inline constexpr std::uint32_t chill = 62004;     // damage, and a slow
inline constexpr std::uint32_t weariness = 62005; // that nothing keeps away
inline constexpr std::uint32_t mark = 62006;      // harmful, of magic
inline constexpr std::uint32_t mark_2 = 62007;
inline constexpr std::uint32_t hex = 62008;       // harmful, a curse
inline constexpr std::uint32_t blessing = 62009;  // helpful, of magic
inline constexpr std::uint32_t blessing_2 = 62010;
inline constexpr std::uint32_t pile = 62011;      // helpful, of magic, three stacks
inline constexpr std::uint32_t dispel = 62012;    // two of magic, on anyone
inline constexpr std::uint32_t decurse = 62013;
inline constexpr std::uint32_t theft = 62014;
inline constexpr std::uint32_t unfetter = 62015;  // what slows, by its mechanic
inline constexpr std::uint32_t shy = 62016;       // a passive: the spells of its priest resist to be dispelled
inline constexpr std::uint32_t stubborn = 62017;  // a passive: against its enemies
inline constexpr std::uint32_t daze = 62018;      // holds, 15 s
inline constexpr std::uint32_t daze_2 = 62019;    // of the same group
inline constexpr std::uint32_t brave = 62020;     // a passive: half of that
inline constexpr std::uint32_t kept = 62021;      // helpful, of magic, not to be stolen
inline constexpr std::uint32_t slow_mark = 62022; // it flies
inline constexpr std::uint32_t shell = 62023;     // against the damage of frost
} // namespace id

inline Magic with_immunities(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t a_friend = 21;
    constexpr std::uint8_t an_enemy = 6;
    constexpr std::uint8_t anyone = 25;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::uint8_t dispel_type, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = all.emplace_back(spell(number, "Of The Test"));
        out.name = {};
        for (auto const& one : effects)
            add(out, one);
        out.dispel_type = dispel_type;
        out.range_index = 5;
        out.duration_index = 30;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    all.reserve(all.size() + 32);
    for (auto const number : {id::bubble, id::late_bubble})
    {
        auto& one = make(number, 0, {{.effect = 6, .target = itself, .aura = 39, .misc = 127}});
        one.mechanic = 29;
        one.attributes_ex = number == id::bubble ? 0x8000U : 0U;
    }
    make(id::banish, 0, {{.effect = 6, .target = an_enemy, .aura = 39, .misc = 127}}).mechanic = 18;
    make(id::freedom, 1, {{.effect = 6, .target = a_friend, .aura = 77, .misc = 11}}).attributes_ex = 0x8000;
    auto& chill = make(id::chill, 1, {{.effect = 2, .target = an_enemy, .amount = 20}, {.effect = 6, .target = an_enemy, .amount = -40, .aura = 33}});
    chill.effect_mechanic = {0, 11, 0};
    chill.school_mask = 16;
    make(id::weariness, 0, {{.effect = 6, .target = an_enemy, .amount = -10, .aura = 33}}).attributes = 0x20000000;
    for (auto const number : {id::mark, id::mark_2, id::slow_mark})
        make(number, 1, {{.effect = 6, .target = an_enemy, .amount = -10, .aura = 33}}).speed = number == id::slow_mark ? 10.0F : 0.0F;
    make(id::hex, 2, {{.effect = 6, .target = an_enemy, .amount = -10, .aura = 33}});
    for (auto const number : {id::blessing, id::blessing_2, id::pile, id::kept})
    {
        auto& one = make(number, 1, {{.effect = 6, .target = a_friend, .amount = 2, .aura = 29, .misc = 0}});
        one.spell_class_set = 6;
        one.spell_class_mask = {0x00800000, 0, 0};
        one.effect_misc_value[0] = static_cast<std::int32_t>(number % 5); // each a characteristic: together
    }
    all.at(all.size() - 2).cumulative_aura = 3;
    all.back().attributes_ex_d = 0x40;
    make(id::dispel, 0, {{.effect = 38, .target = anyone, .amount = 2, .misc = 1}});
    make(id::decurse, 0, {{.effect = 38, .target = a_friend, .amount = 1, .misc = 2}});
    make(id::theft, 0, {{.effect = 126, .target = an_enemy, .amount = 1, .misc = 1}});
    make(id::unfetter, 0, {{.effect = 108, .target = a_friend, .amount = 1, .misc = 11}});
    auto& shy = make(id::shy, 0, {{.effect = 6, .target = itself, .amount = 30, .aura = 107, .misc = 28}});
    shy.spell_class_set = 6;
    shy.effect_item_type[0] = 0x00800000;
    shy.effect_spell_class_mask_a = {0x00800000, 0, 0};
    make(id::stubborn, 0, {{.effect = 6, .target = itself, .amount = 65, .aura = 235}});
    make(id::brave, 0, {{.effect = 6, .target = itself, .amount = -50, .aura = 232, .misc = 14}});
    for (auto const number : {id::shy, id::stubborn, id::brave})
        std::ranges::find(all, number, &gamedata::Spell::id)->attributes = 0x40;
    for (auto const number : {id::daze, id::daze_2})
    {
        auto& one = make(number, 1, {{.effect = 6, .target = an_enemy, .amount = -10, .aura = 33}});
        one.mechanic = 14;
        one.duration_index = 8;
    }
    make(id::shell, 0, {{.effect = 6, .target = itself, .aura = 40, .misc = 16}});
    if (version == Expansion::classic)
        for (auto& one : all)
            if (one.id >= id::bubble)
            {
                one.school = one.school_mask == 16 ? 4 : 1;
                one.school_mask = 0;
            }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

class Shields : public Play
{
public:
    explicit Shields(Expansion given) : Play(given)
    {
        shared_tables->set_magic(version, with_immunities(version));
        open();
        enter(1, warrior, {}, 60);
        enter(2, priest, {}, 60, home_x + 10);
        enter(3, priest, {}, 60, home_x + 20);
        for (Guid const one : {1, 2, 3})
        {
            give(one, id::duel);
            for (auto number = id::bubble; number <= id::shell; ++number)
                if (number != id::shy && number != id::stubborn && number != id::brave)
                    give(one, number);
        }
        turn();
        cast(1, id::duel, 2);
        turn();
        auto const flag = field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        wait(3100ms);
        for (Guid const one : {1, 2})
            map(one).set(entity(one), Field::UNIT_FIELD_HEALTH, 1000, {});
        turn();
        BOOST_TEST_REQUIRE(world::may_strike(map(1), entity(1), entity(2)));
        told.clear();
    }
    void give(Guid who, std::uint32_t spell)
    {
        world::learn(map(who), entity(who), spell);
        world::settle(map(who), entity(who));
    }
    // It is there, or refused; then a turn, when it does what it does.
    void put(Guid by, std::uint32_t spell, Guid on)
    {
        cast(by, spell, on);
        turn();
    }
    [[nodiscard]] world::Aura const* aura(Guid who, std::uint32_t spell)
    {
        auto const& all = map(who).registry().get<world::Auras>(entity(who)).all;
        auto const at = std::ranges::find(all, spell, &world::Aura::spell);
        return at == all.end() ? nullptr : &*at;
    }
    [[nodiscard]] bool has(Guid who, std::uint32_t spell) { return aura(who, spell) != nullptr; }
    [[nodiscard]] std::optional<Miss> miss() const
    {
        auto const go = client::read_spell_go(heard(3, Opcode::SMSG_SPELL_GO).back()).value();
        return go.misses.empty() ? std::nullopt : std::optional{go.misses.at(0).why};
    }
    [[nodiscard]] bool shielded(Guid who) { return (field(who, Field::UNIT_FIELD_FLAGS) & 0x80000000U) != 0; }
    [[nodiscard]] std::vector<client::Dispelled> gone(Opcode opcode = Opcode::SMSG_SPELLDISPELLOG) const
    {
        std::vector<client::Dispelled> out;
        for (auto const& body : heard(3, opcode))
            out.push_back(client::read_dispelled(body).value());
        return out;
    }
    [[nodiscard]] std::vector<client::NotDispelled> stayed() const
    {
        std::vector<client::NotDispelled> out;
        for (auto const& body : heard(3, Opcode::SMSG_DISPEL_FAILED))
            out.push_back(client::read_not_dispelled(body).value());
        return out;
    }
    // How long it holds, from when it was put.
    [[nodiscard]] std::chrono::milliseconds length(Guid who, std::uint32_t spell)
    {
        auto const* const its = aura(who, spell);
        return its == nullptr || !its->lasts ? 0ms : *its->lasts;
    }
};

using One = client::Dispelled::One;
std::string spells_of(std::vector<One> const& all, bool with_harm)
{
    std::string out;
    for (auto const& one : all)
        out += std::format("{}{}{}", out.empty() ? "" : " ", one.spell, with_harm && one.harmful ? "!" : "");
    return out;
}

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(immunities_of_players)

BOOST_DATA_TEST_CASE(a_shield_takes_away_what_harms, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Shields play{version};
    std::vector<world::AuraGone> went;
    auto const receipt = world::listen<world::AuraGone>(play.map(2), [&](world::MapCopy&, world::AuraGone const& it) { went.push_back(it); });
    for (auto const spell : {id::mark, id::hex, id::chill, id::weariness})
        play.put(1, spell, 2);
    play.put(3, id::blessing, 2);
    BOOST_TEST_REQUIRE((play.has(2, id::mark) && play.has(2, id::hex) && play.has(2, id::chill) && play.has(2, id::weariness) && play.has(2, id::blessing)));
    BOOST_TEST(!play.shielded(2));
    play.told.clear();
    play.put(2, id::bubble, 2);
    BOOST_TEST(play.has(2, id::bubble));
    for (auto const spell : {id::mark, id::hex, id::chill})
        BOOST_TEST(!play.has(2, spell), spell);
    BOOST_TEST(play.has(2, id::weariness)); // it says that nothing rids of it
    BOOST_TEST(play.has(2, id::blessing));  // it helps
    BOOST_TEST(went.size() == 3U);
    BOOST_TEST(play.shielded(2));
    // All at once: 3.3.5a, in one packet, before SMSG_SPELL_GO.
    BOOST_TEST(play.heard(3, Opcode::SMSG_AURA_UPDATE).size() == (wotlk ? 1U : 0U));
    if (wotlk)
        BOOST_TEST(play.names(3) == "SMSG_AURA_UPDATE SMSG_SPELL_START SMSG_SPELL_GO");
    // It takes nothing else away later, and its flag goes with it.
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::bubble);
    play.turn();
    BOOST_TEST(!play.has(2, id::bubble));
    BOOST_TEST(!play.shielded(2));
}

BOOST_DATA_TEST_CASE(without_the_attribute_it_takes_nothing, each_version, version)
{
    Shields play{version};
    play.put(1, id::mark, 2);
    play.put(2, id::late_bubble, 2);
    BOOST_TEST(play.has(2, id::mark));
    play.put(1, id::hex, 2);
    BOOST_TEST(!play.has(2, id::hex)); // but nothing new
}

BOOST_DATA_TEST_CASE(what_a_shield_stops, each_version, version)
{
    Shields play{version};
    play.put(2, id::bubble, 2);
    std::vector<world::Struck> struck;
    auto const receipt = world::listen<world::Struck>(play.map(2), [&](world::MapCopy&, world::Struck const& it) { struck.push_back(it); });
    for (auto const spell : {id::mark, id::hex, id::chill})
    {
        play.told.clear();
        play.put(1, spell, 2);
        BOOST_TEST((play.miss() == Miss::immune), spell);
        BOOST_TEST(client::read_spell_go(play.heard(3, Opcode::SMSG_SPELL_GO).back())->hits.empty());
        BOOST_TEST(!play.has(2, spell), spell);
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLORDAMAGE_IMMUNE).empty()); // it was said once
    }
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 1000U);
    BOOST_TEST(struck.size() == 3U);
    BOOST_TEST((struck.at(0).hit.missed == Miss::immune));
    // Through it: what nothing stops, and what helps.
    play.put(1, id::weariness, 2);
    BOOST_TEST((play.miss() == std::nullopt));
    BOOST_TEST(play.has(2, id::weariness));
    play.put(3, id::blessing, 2);
    BOOST_TEST(play.has(2, id::blessing));
    // Its owner is not kept from its own.
    play.put(2, id::blessing_2, 2);
    BOOST_TEST(play.has(2, id::blessing_2));
    // A weapon, a tick.
    BOOST_TEST(world::immune_to_damage(play.map(2), play.entity(2), 1));
    BOOST_TEST(!world::immune_to_damage(play.map(1), play.entity(1), 1));
}

// What is for anyone helps a friend and harms an enemy.
BOOST_DATA_TEST_CASE(a_dispel_does_not_go_through_a_shield, each_version, version)
{
    Shields play{version};
    std::vector<bool> harmful;
    auto const receipt = world::listen<world::SpellGone>(play.map(2), [&](world::MapCopy&, world::SpellGone const& it) { harmful.push_back(it.harmful); });
    play.put(3, id::blessing, 2);
    play.put(1, id::mark, 2);
    play.put(2, id::late_bubble, 2);
    BOOST_TEST_REQUIRE(play.has(2, id::mark));
    harmful.clear();
    play.put(1, id::dispel, 2);
    BOOST_TEST((play.miss() == Miss::immune));
    BOOST_TEST(play.has(2, id::blessing));
    BOOST_TEST(play.has(2, id::late_bubble));
    BOOST_TEST(harmful == std::vector{true}, boost::test_tools::per_element());
    play.put(3, id::dispel, 2); // a friend's does
    BOOST_TEST((play.miss() == std::nullopt));
    BOOST_TEST(!play.has(2, id::mark));
    BOOST_TEST(harmful == (std::vector{true, false}), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(who_is_banished_is_not_healed, each_version, version)
{
    Shields play{version};
    play.put(1, id::banish, 2);
    BOOST_TEST(play.has(2, id::banish));
    BOOST_TEST(!play.shielded(2));
    play.told.clear();
    play.put(3, id::blessing, 2);
    BOOST_TEST(!play.has(2, id::blessing));
    BOOST_TEST((play.miss() == Miss::immune));
}

BOOST_DATA_TEST_CASE(free_to_run_but_not_from_the_blow, each_version, version)
{
    Shields play{version};
    play.put(1, id::chill, 2);
    BOOST_TEST(play.has(2, id::chill));
    play.put(3, id::freedom, 2);
    BOOST_TEST(!play.has(2, id::chill)); // the slow
    play.told.clear();
    play.put(1, id::chill, 2);
    BOOST_TEST((play.miss() == std::nullopt)); // it lands
    BOOST_TEST(!play.has(2, id::chill));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 960U); // twice 20
    // And the reverse: the damage alone.
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::freedom);
    play.put(2, id::shell, 2);
    play.put(1, id::chill, 2);
    BOOST_TEST(play.has(2, id::chill));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 960U);
}

BOOST_DATA_TEST_CASE(a_shield_that_comes_while_it_flies, each_version, version)
{
    Shields play{version};
    int struck = 0;
    auto const receipt = world::listen<world::Struck>(play.map(2), [&](world::MapCopy&, world::Struck const& it) { struck += it.hit.missed == Miss::immune ? 1 : 0; });
    play.cast(1, id::slow_mark, 2); // ten yards, a second
    BOOST_TEST((play.miss() == std::nullopt));
    play.wait(500ms);
    play.cast(2, id::bubble, 2);
    play.wait(1s);
    BOOST_TEST(!play.has(2, id::slow_mark));
    BOOST_TEST(struck == 1);
    auto const told = play.heard(3, Opcode::SMSG_SPELLORDAMAGE_IMMUNE);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    BOOST_TEST((client::read_immune(told[0]).value() == client::Immune{.caster = 1, .target = 2, .spell = id::slow_mark, .tick = false}));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(dispels)

BOOST_DATA_TEST_CASE(of_a_friend_and_of_an_enemy, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    bool const says = version != Expansion::classic; // whether it harmed
    Shields play{version};
    for (auto const spell : {id::mark, id::hex, id::mark_2})
        play.put(1, spell, 2);
    play.put(3, id::blessing, 2);
    // A friend: the two of magic that harm; neither the curse nor what helps.
    play.told.clear();
    play.put(3, id::dispel, 2);
    BOOST_TEST((!play.has(2, id::mark) && !play.has(2, id::mark_2)));
    BOOST_TEST((play.has(2, id::hex) && play.has(2, id::blessing)));
    auto const gone = play.gone();
    BOOST_TEST_REQUIRE(gone.size() == 1U);
    BOOST_TEST((gone[0].target == 2 && gone[0].caster == 3 && gone[0].spell == (says ? id::dispel : 0U)));
    // The last of those that are left, each time.
    BOOST_TEST(spells_of(gone[0].auras, true) == (says ? "62007! 62006!" : "62007 62006"));
    BOOST_TEST(play.stayed().empty());
    // After the cast, and in 3.3.5a the auras before the log.
    BOOST_TEST(play.names(3).ends_with(wotlk ? "SMSG_SPELL_GO SMSG_AURA_UPDATE SMSG_SPELLDISPELLOG" : "SMSG_SPELL_GO SMSG_SPELLDISPELLOG"), play.names(3));
    // Another one for the curse.
    play.put(3, id::decurse, 2);
    BOOST_TEST(!play.has(2, id::hex));
    // An enemy: what helps.
    play.put(1, id::mark, 2);
    play.told.clear();
    play.put(1, id::dispel, 2);
    BOOST_TEST(!play.has(2, id::blessing));
    BOOST_TEST(play.has(2, id::mark));
    BOOST_TEST(spells_of(play.gone().at(0).auras, true) == "62009");
    // Nothing to take: nothing is told.
    play.told.clear();
    play.put(1, id::dispel, 2);
    BOOST_TEST(play.gone().empty());
    BOOST_TEST(play.stayed().empty());
}

BOOST_DATA_TEST_CASE(of_itself_before_the_cast, each_version, version)
{
    Shields play{version};
    play.put(1, id::mark, 2);
    play.told.clear();
    play.put(2, id::dispel, 2);
    BOOST_TEST(!play.has(2, id::mark));
    auto const names = play.names(3);
    BOOST_TEST(names.find("SMSG_SPELLDISPELLOG") < names.find("SMSG_SPELL_GO"));
}

BOOST_DATA_TEST_CASE(a_stack_at_a_time, each_version, version)
{
    Shields play{version};
    for (int i = 0; i < 3; ++i)
        play.put(2, id::pile, 2);
    BOOST_TEST_REQUIRE(int{play.aura(2, id::pile)->stacks} == 3);
    auto const until = play.aura(2, id::pile)->until;
    play.told.clear();
    play.put(1, id::dispel, 2);
    BOOST_TEST_REQUIRE(play.has(2, id::pile));
    BOOST_TEST(int{play.aura(2, id::pile)->stacks} == 1);
    BOOST_TEST((play.aura(2, id::pile)->until == until));
    BOOST_TEST(spells_of(play.gone().at(0).auras, false) == "62011"); // named once
    play.put(1, id::dispel, 2);
    BOOST_TEST(!play.has(2, id::pile));
}

BOOST_DATA_TEST_CASE(some_stay, each_version, version)
{
    Shields play{version};
    play.give(2, id::shy); // 30 %
    play.put(2, id::blessing, 2);
    play.put(2, id::blessing_2, 2);
    play.told.clear();
    play.cast(1, id::dispel, 2);
    play.dice(2, {0.0F, 0.29F, 0.0F, 0.31F}); // the first one stays; the other, alone to be left, goes
    play.turn();
    BOOST_TEST_REQUIRE(play.stayed().size() == 1U);
    BOOST_TEST((play.stayed()[0].auras == std::vector<std::uint32_t>{id::blessing}));
    BOOST_TEST_REQUIRE(play.gone().size() == 1U);
    BOOST_TEST(spells_of(play.gone()[0].auras, false) == "62010"); // one that stayed is not tried again
    BOOST_TEST(play.has(2, id::blessing));
    auto const names = play.names(3);
    BOOST_TEST(names.find("SMSG_SPELLDISPELLOG") < names.find("SMSG_DISPEL_FAILED"));
    // It is the talents of who put it that count, not those of who has it.
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::blessing);
    play.put(3, id::blessing, 2);
    play.told.clear();
    play.cast(1, id::dispel, 2);
    play.dice(2, {0.0F, 0.0F, 0.0F, 0.0F});
    play.turn();
    BOOST_TEST(!play.has(2, id::blessing));
}

BOOST_DATA_TEST_CASE(some_resist_their_enemies, each_version, version)
{
    Shields play{version};
    play.give(2, id::stubborn); // 65 %
    play.put(2, id::blessing, 2);
    play.put(1, id::mark, 2);
    play.told.clear();
    play.cast(1, id::dispel, 2);
    play.dice(2, {0.0F, 0.64F});
    play.turn();
    BOOST_TEST(play.has(2, id::blessing));
    BOOST_TEST(play.stayed().size() == 1U);
    play.cast(3, id::dispel, 2);
    play.dice(2, {0.0F, 0.0F});
    play.turn();
    BOOST_TEST(!play.has(2, id::mark)); // a friend
}

BOOST_DATA_TEST_CASE(by_mechanic, each_version, version)
{
    Shields play{version};
    play.put(1, id::chill, 2);
    play.put(1, id::mark, 2);
    play.told.clear();
    play.put(3, id::unfetter, 2);
    BOOST_TEST(!play.has(2, id::chill));
    BOOST_TEST(play.has(2, id::mark));
    BOOST_TEST(spells_of(play.gone().at(0).auras, false) == "62004");
}

BOOST_DATA_TEST_CASE(stolen, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Shields play{version};
    play.put(2, id::kept, 2);
    play.told.clear();
    play.put(1, id::theft, 2);
    BOOST_TEST(play.has(2, id::kept));
    BOOST_TEST(play.gone(Opcode::SMSG_SPELLSTEALLOG).empty());

    for (int i = 0; i < 2; ++i)
        play.put(2, id::pile, 2);
    play.told.clear();
    play.put(1, id::theft, 2);
    BOOST_TEST_REQUIRE((play.has(1, id::pile) && play.has(2, id::pile)));
    BOOST_TEST(int{play.aura(1, id::pile)->stacks} == 1); // one stack changes hands
    BOOST_TEST(int{play.aura(2, id::pile)->stacks} == 1);
    BOOST_TEST(play.aura(1, id::pile)->caster == 1U);
    BOOST_TEST((play.length(1, id::pile) == 120s)); // of half an hour
    BOOST_TEST(play.aura(1, id::pile)->amounts.at(0) == 2);
    BOOST_TEST(play.gone().empty());
    BOOST_TEST(spells_of(play.gone(Opcode::SMSG_SPELLSTEALLOG).at(0).auras, true) == "62011");
    if (wotlk)
        BOOST_TEST(play.names(3).ends_with("SMSG_SPELL_GO SMSG_AURA_UPDATE SMSG_SPELLSTEALLOG SMSG_AURA_UPDATE"), play.names(3));
    play.put(1, id::theft, 2);
    BOOST_TEST(!play.has(2, id::pile));
    BOOST_TEST(int{play.aura(1, id::pile)->stacks} == 2);
}

BOOST_DATA_TEST_CASE(what_would_be_found, each_version, version)
{
    Shields play{version};
    auto const* const dispel = world::spell_of(play.map(1), id::dispel);
    auto const* const theft = world::spell_of(play.map(1), id::theft);
    auto const found = [&](Guid by, Guid on, gamedata::Spell const& spell) { return int{world::would_take_away(play.map(by), play.entity(by), play.entity(on), spell)}; };
    BOOST_TEST(found(3, 2, *dispel) == 0);
    play.put(1, id::mark, 2);
    BOOST_TEST(found(3, 2, *dispel) == 1);
    BOOST_TEST(found(2, 2, *dispel) == 1);
    BOOST_TEST(found(1, 2, *dispel) == 0);
    play.put(3, id::blessing, 2);
    BOOST_TEST(found(1, 2, *dispel) == 1);
    BOOST_TEST(found(1, 2, *theft) == 1);
    BOOST_TEST(found(2, 2, *theft) == 0);
    BOOST_TEST(found(1, 2, *world::spell_of(play.map(1), id::chill)) == 0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(what_holds)

BOOST_DATA_TEST_CASE(less_and_less, each_version, version)
{
    bool const limited = version != Expansion::classic;
    auto const whole = limited ? 10'000ms : 15'000ms;
    Shields play{version};
    auto const again = [&](std::uint32_t spell) {
        play.put(1, spell, 2);
        auto const its = play.length(2, spell);
        play.wait(its + 100ms);
        BOOST_TEST(!play.has(2, spell));
        return its;
    };
    BOOST_TEST((again(id::daze) == whole));
    BOOST_TEST((again(id::daze_2) == whole / 2)); // the two are one group
    BOOST_TEST((again(id::daze) == whole / 4));
    play.told.clear();
    play.put(1, id::daze, 2);
    BOOST_TEST(!play.has(2, id::daze));
    BOOST_TEST((play.miss() == Miss::immune));
    // Fifteen seconds after the end of the last, not of the one that was refused.
    play.wait(14'500ms);
    BOOST_TEST((again(id::daze) == 0ms));
    play.wait(500ms);
    BOOST_TEST((again(id::daze) == whole));
    // Another one is not concerned.
    play.put(1, id::daze, 2);
    play.put(2, id::daze, 1);
    BOOST_TEST((play.length(2, id::daze) == whole / 2));
    BOOST_TEST((play.length(1, id::daze) == whole));
}

BOOST_DATA_TEST_CASE(it_counts_until_it_goes, each_version, version)
{
    auto const whole = version != Expansion::classic ? 10'000ms : 15'000ms;
    Shields play{version};
    play.put(1, id::daze, 2);
    play.wait(5s);
    play.put(1, id::daze, 2); // again, over itself: it holds once
    BOOST_TEST((play.length(2, id::daze) == whole / 2));
    play.put(3, id::dispel, 2);
    BOOST_TEST(!play.has(2, id::daze));
    play.wait(15s);
    play.put(1, id::daze, 2);
    BOOST_TEST((play.length(2, id::daze) == whole));
}

BOOST_DATA_TEST_CASE(shorter_for_some_and_as_the_rules_say, each_version, version)
{
    bool const limited = version != Expansion::classic;
    Shields play{version};
    auto& game = world::shared_of(*play.world).game;
    BOOST_TEST_REQUIRE(game.set(rules::Rule::combat_control_time, 6));
    BOOST_TEST_REQUIRE(game.set(rules::Rule::combat_control_forget, 2));
    play.give(2, id::brave);
    play.put(1, id::daze, 2);
    BOOST_TEST((play.length(2, id::daze) == (limited ? 3000ms : 7500ms))); // the limit, then the half
    play.wait(9700ms);
    play.put(1, id::daze, 2);
    BOOST_TEST((play.length(2, id::daze) == (limited ? 3000ms : 7500ms)));
}

BOOST_AUTO_TEST_SUITE_END()

// With the clients' own spells, when CM_REAL_CLIENT_DATA says where cm_extract wrote them.
BOOST_DATA_TEST_CASE(real_immunities_and_dispels, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = Tables::read(paths::from_utf8(where));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    constexpr std::uint8_t mage = 8;
    constexpr std::uint8_t paladin = 2;
    constexpr std::uint32_t frostbolt = 116;
    constexpr std::uint32_t divine_shield = 642;
    constexpr std::uint32_t dispel_magic = 527;
    constexpr std::uint32_t fortitude = 1243;
    constexpr std::uint32_t spellsteal = 30449;
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    play.open();
    play.enter(1, mage, {frostbolt, id::duel, spellsteal}, 60);
    play.enter(2, paladin, {divine_shield}, 60, home_x + 10);
    play.enter(3, priest, {dispel_magic, fortitude}, 60, home_x + 5);
    play.turn(2);
    play.cast(1, id::duel, 2);
    play.turn();
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    auto const has = [&](std::uint32_t spell) { return world::has_aura(play.map(2), play.entity(2), spell); };
    auto const bolt = [&] {
        play.cast(1, frostbolt, 2);
        play.wait(3s);
    };
    bolt();
    BOOST_TEST_REQUIRE(has(frostbolt));
    // A priest takes the slow away.
    play.told.clear();
    play.cast(3, dispel_magic, 2);
    play.turn();
    BOOST_TEST(play.refused(3) == -1);
    BOOST_TEST(!has(frostbolt));
    BOOST_TEST(client::read_dispelled(play.heard(3, Opcode::SMSG_SPELLDISPELLOG).at(0))->auras.at(0).spell == frostbolt);
    // A mage steals.
    if (version != Expansion::classic)
    {
        play.wait(2s); // the global cooldown
        play.cast(3, fortitude, 2);
        play.wait(2s);
        BOOST_TEST_REQUIRE(has(fortitude));
        play.cast(1, spellsteal, 2);
        play.wait(2s);
        BOOST_TEST(!has(fortitude));
        BOOST_TEST(world::has_aura(play.map(1), play.entity(1), fortitude));
    }
    // The shield does, and lets no other one come.
    bolt();
    BOOST_TEST_REQUIRE(has(frostbolt));
    play.told.clear();
    play.cast(2, divine_shield);
    play.turn();
    BOOST_TEST_REQUIRE(play.refused(2) == -1);
    BOOST_TEST(has(divine_shield));
    BOOST_TEST(!has(frostbolt));
    play.told.clear();
    bolt();
    BOOST_TEST(!has(frostbolt));
    auto const go = client::read_spell_go(play.heard(3, Opcode::SMSG_SPELL_GO).back()).value();
    BOOST_TEST_REQUIRE(go.misses.size() == 1U);
    BOOST_TEST((go.misses[0].why == Miss::immune));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).empty());
}
