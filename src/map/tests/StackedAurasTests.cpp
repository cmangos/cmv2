// SPDX-License-Identifier: MIT
// Several auras on one player: which stay, which leave, which are refused, which are put out and act again; and what its clients are told of it.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Auras.h"
#include "map/world/AuraRules.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace cm::map::test
{

namespace id
{
// By the clients' numbers: the table of the server names them.
inline constexpr std::uint32_t totem = 8076;       // of an area: strength; and agility in 3.3.5a
inline constexpr std::uint32_t horn = 57330;       // likewise, but of no area
inline constexpr std::uint32_t scroll = 8118;      // strength
inline constexpr std::uint32_t might = 19740;      // two blessings
inline constexpr std::uint32_t kings = 20217;
inline constexpr std::uint32_t brilliance = 1459;  // intellect
inline constexpr std::uint32_t fel_mind = 54424;   // intellect and spirit
// Made up.
inline constexpr std::uint32_t pile = 60500;       // harmful, up to three, one pile for all
inline constexpr std::uint32_t own_pile = 60501;   // likewise, each caster its own
inline constexpr std::uint32_t warm_pile = 60502;  // rage, every 3 s, one pile for all
inline constexpr std::uint32_t warm_place = 60503; // of an area: heals every 3 s
inline constexpr std::uint32_t fervour = 60504;    // a passive: the words of fortitude give four times as much
inline constexpr std::uint32_t late = 60505;       // its recovery begins when it ends; of the line of the next one
inline constexpr std::uint32_t later = 60506;
inline constexpr std::uint32_t leads = 60507;      // passives for a group, in battle stance alone, and always
inline constexpr std::uint32_t leads_too = 60508;
inline constexpr std::uint32_t hex = 60509;        // two ranks of what harms
inline constexpr std::uint32_t hex_2 = 60510;
inline constexpr std::uint32_t sure_hex = 60511;   // as the first one, but nothing keeps it out beforehand
} // namespace id

inline Magic with_piles(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t a_friend = 21;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::string_view name, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto& out = all.emplace_back(spell(number, name));
        for (auto const& one : effects)
            add(out, one);
        out.range_index = 5;
        out.duration_index = 30;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    all.reserve(all.size() + 32);
    auto& totem = make(id::totem, "Strength of Earth", {{.effect = 35, .target = itself, .amount = 10, .aura = 29, .misc = 0}});
    auto& horn = make(id::horn, "Horn of Winter", {{.effect = 6, .target = a_friend, .amount = 15, .aura = 29, .misc = 0}});
    make(id::scroll, "Strength", {{.effect = 6, .target = a_friend, .amount = 5, .aura = 29, .misc = 0}});
    make(id::might, "Blessing of Might", {{.effect = 6, .target = a_friend, .amount = 20, .aura = 99}});
    make(id::kings, "Blessing of Kings", {{.effect = 6, .target = a_friend, .amount = 10, .aura = 137, .misc = 0}});
    make(id::brilliance, "Arcane Intellect", {{.effect = 6, .target = a_friend, .amount = 30, .aura = 29, .misc = 3}});
    if (version == Expansion::wotlk)
    {
        add(totem, {.effect = 35, .target = itself, .amount = 10, .aura = 29, .misc = 1});
        add(horn, {.effect = 6, .target = a_friend, .amount = 15, .aura = 29, .misc = 1});
        make(id::fel_mind, "Fel Intelligence", {{.effect = 35, .target = a_friend, .amount = 12, .aura = 29, .misc = 3}, {.effect = 35, .target = a_friend, .amount = 14, .aura = 29, .misc = 4}});
    }
    for (auto const number : {id::pile, id::own_pile})
    {
        auto& one = make(number, number == id::pile ? "Pile" : "Own Pile", {{.effect = 6, .target = a_friend, .amount = -3, .aura = 29, .misc = 1}});
        one.attributes = 0x04000000;
        one.cumulative_aura = 3;
        one.attributes_ex_c = number == id::own_pile ? 0x80U : 0U;
    }
    make(id::warm_pile, "Warm Pile", {{.effect = 6, .target = a_friend, .amount = 10, .aura = 24, .misc = 1, .period = 3000}}).cumulative_aura = 5;
    make(id::warm_place, "Warm Place", {{.effect = 35, .target = itself, .amount = 7, .aura = 8, .period = 3000}});
    auto& fervour = make(id::fervour, "Fervour", {{.effect = 6, .target = itself, .amount = 300, .aura = 108, .misc = 8}});
    fervour.attributes = 0x40;
    fervour.spell_class_set = 6;
    fervour.effect_item_type[0] = 8;
    fervour.effect_spell_class_mask_a = {8, 0, 0};
    for (auto const number : {id::late, id::later})
    {
        auto& one = make(number, "Late", {{.effect = 6, .target = itself, .amount = number == id::late ? 1 : 2, .aura = 29, .misc = 4}});
        one.rank = number == id::late ? "Rank 1" : "Rank 2";
        one.spell_class_set = 8;
        one.attributes = number == id::late ? 0x02000000U : 0U;
        one.recovery_time = number == id::late ? 10'000U : 0U;
    }
    for (auto const number : {id::hex, id::hex_2, id::sure_hex})
    {
        auto& one = make(number, "Hex", {{.effect = 6, .target = a_friend, .amount = number == id::hex_2 ? -9 : -5, .aura = 29, .misc = 4}});
        one.attributes = 0x04000000;
        one.attributes_ex_d = number == id::sure_hex ? 0x100000U : 0U;
    }
    for (auto const number : {id::leads, id::leads_too})
    {
        auto& one = make(number, "Leads", {{.effect = 35, .target = itself, .amount = number == id::leads ? 9 : 4, .aura = 29, .misc = 4}});
        one.spell_class_set = 4;
        one.attributes = 0x40;
        one.shapeshift_mask[0] = number == id::leads ? 1U << 16 : 0U;
    }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    auto const abilities = magic.spells.abilities.rows();
    std::vector<gamedata::SkillLineAbility> lines{abilities.begin(), abilities.end()};
    lines.push_back({.id = 100, .skill = 26, .spell = id::late, .next_rank = id::later});
    lines.push_back({.id = 101, .skill = 613, .spell = id::hex, .next_rank = id::hex_2});
    lines.push_back({.id = 102, .skill = 613, .spell = id::sure_hex, .next_rank = id::hex_2});
    magic.spells.abilities = gamedata::Table<gamedata::SkillLineAbility>{std::move(lines)};
    magic.spells.index();
    return magic;
}

struct Shown // of SMSG_AURA_UPDATE
{
    int slot = 0;
    std::uint32_t spell = 0;
    int effects = 0;
    friend bool operator==(Shown const&, Shown const&) = default;
};
std::vector<Shown> read_aura_update(Bytes const& body)
{
    std::size_t at = 0;
    auto const guid = [&] {
        auto const mask = body.at(at++);
        at += static_cast<std::size_t>(std::popcount(mask));
    };
    guid();
    std::vector<Shown> out;
    while (at < body.size())
    {
        Shown one{.slot = body.at(at++)};
        for (unsigned shift = 0; shift < 32; shift += 8)
            one.spell |= std::uint32_t{body.at(at++)} << shift;
        if (one.spell != 0)
        {
            auto const flags = body.at(at);
            one.effects = flags & 7;
            at += 3;
            if ((flags & 0x08) == 0)
                guid();
            if ((flags & 0x20) != 0)
                at += 8;
        }
        out.push_back(one);
    }
    return out;
}

// Two priests, 1 and 3; whom they cast on, 2, a warrior.
class Stacked : public Play
{
public:
    explicit Stacked(Expansion given) : Play(given)
    {
        shared_tables->set_magic(version, with_piles(version));
        BOOST_TEST_REQUIRE(shared_tables->why_not(version) == "");
        open();
        begin();
    }
    Stacked(Expansion given, std::shared_ptr<Tables> tables) : Play(given)
    {
        shared_tables = std::move(tables);
        open();
        begin();
    }
    void begin()
    {
        std::vector<std::uint32_t> const known{id::horn, id::scroll, id::might, id::kings, id::fortitude, id::fortitude_2, id::renew, id::pile, id::own_pile, id::warm_pile, id::late, id::later, id::hex, id::hex_2, id::sure_hex};
        enter(1, priest, known, 60);
        enter(3, priest, known, 60, home_x - 2);
        enter(2, warrior, {id::battle_stance}, 60, home_x + 5);
        turn(2);
        told.clear();
    }
    // As a cast would, but for what no cast does yet: an area. Its number, 0: refused.
    std::uint32_t lay(Guid by, std::uint32_t what, Guid on = 2)
    {
        auto& m = map(on);
        auto const& its = *world::spell_of(m, what);
        world::AuraCast cast{.spell = its, .caster = by, .level = 60, .effects = world::aura_effects(its), .harmful = !world::is_helpful(its), .lasts = 1800s};
        for (std::size_t i = 0; i < 3; ++i)
        {
            cast.amounts.at(i) = its.effect_base_points.at(i) + 1;
            cast.periods.at(i) = its.effect_aura_period.at(i);
        }
        auto const out = world::put_aura(m, entity(on), cast);
        world::settle(m, entity(on));
        return out;
    }
    void put(Guid by, std::uint32_t what, Guid on = 2)
    {
        cast(by, what, on);
        wait(1500ms);
    }
    void take(std::uint32_t number, Guid on = 2)
    {
        BOOST_TEST_REQUIRE(world::remove_aura(map(on), entity(on), number));
        world::settle(map(on), entity(on));
    }
    // "spell/caster x stacks: its effects that act", but the stance.
    [[nodiscard]] std::string on(Guid guid = 2)
    {
        std::string out;
        for (auto const& aura : map(guid).registry().get<world::Auras>(entity(guid)).all)
            if (aura.origin == world::Aura::Origin::cast && aura.spell != id::battle_stance)
                out += std::format("{}{}/{} x{}: {}", out.empty() ? "" : ", ", aura.spell, aura.caster, aura.stacks, aura.effects);
        return out;
    }
    // As in 3.3.5a, where some have two effects.
    [[nodiscard]] std::string of_two(std::string text) const
    {
        for (auto& one : text)
            if (one == '3' && version != Expansion::wotlk && &one != text.data() && *(&one - 1) == ' ')
                one = '1';
        return text;
    }
    [[nodiscard]] std::string names()
    {
        std::string out;
        for (auto const& aura : map(2).registry().get<world::Auras>(entity(2)).all)
            if (aura.origin == world::Aura::Origin::cast && aura.spell != id::battle_stance)
                out += std::format("{}{}/{}", out.empty() ? "" : ", ", aura.spell, aura.caster);
        return out;
    }
    [[nodiscard]] std::uint32_t stat(int which, Guid of = 2)
    {
        constexpr std::array fields{Field::UNIT_FIELD_STAT0, Field::UNIT_FIELD_STAT1, Field::UNIT_FIELD_STAT2, Field::UNIT_FIELD_STAT3, Field::UNIT_FIELD_STAT4};
        return field(of, fields.at(static_cast<std::size_t>(which)));
    }
    // The bits of the effects of what is in this slot, before 3.3.5a: in the unit's fields.
    [[nodiscard]] std::uint32_t slot_flags(std::uint16_t slot)
    {
        auto const bits = version == Expansion::classic ? 4U : 8U;
        return word(2, Field::UNIT_FIELD_AURAFLAGS, static_cast<std::uint16_t>(slot / (32 / bits))) >> (bits * (slot % (32 / bits))) & ((1U << bits) - 1);
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(stacked_auras)

BOOST_DATA_TEST_CASE(what_an_area_gives_is_put_out_by_a_better_one_and_acts_again, each_version, version)
{
    Stacked play{version};
    auto const strength = play.stat(0);
    auto const agility = play.stat(1);
    play.lay(1, id::totem);
    BOOST_TEST(play.on() == play.of_two("8076/1 x1: 3"));
    BOOST_TEST(play.stat(0) == strength + 10);
    play.turn();
    play.told.clear();
    auto const horn = play.lay(3, id::horn);
    BOOST_TEST(play.on() == play.of_two("8076/1 x1: 0, 57330/3 x1: 3"));
    BOOST_TEST(play.stat(0) == strength + 15); // not 25
    BOOST_TEST(play.stat(1) == agility + (version == Expansion::wotlk ? 15 : 0));
    play.turn();
    if (version == Expansion::wotlk)
    {
        // At once, for whoever sees it: the one that is put out, and the one that comes.
        for (Guid const guid : {1U, 2U, 3U})
        {
            auto const all = play.heard(guid, Opcode::SMSG_AURA_UPDATE);
            BOOST_TEST_REQUIRE(all.size() == 1U);
            BOOST_TEST((read_aura_update(all[0]) == std::vector<Shown>{{1, id::totem, 0}, {2, id::horn, 3}}));
        }
    }
    else
    {
        BOOST_TEST(play.word(2, Field::UNIT_FIELD_AURA, 1) == id::totem); // it stays in its slot
        BOOST_TEST((play.slot_flags(1) & (version == Expansion::classic ? 0x0EU : 0x07U)) == 0U);
        BOOST_TEST((play.slot_flags(2) & (version == Expansion::classic ? 0x0EU : 0x07U)) == (version == Expansion::classic ? 0x08U : 0x01U));
        BOOST_TEST(play.heard(2, Opcode::SMSG_UPDATE_AURA_DURATION).size() == 1U); // of the one that comes alone
    }
    play.told.clear();
    play.take(horn);
    BOOST_TEST(play.on() == play.of_two("8076/1 x1: 3"));
    BOOST_TEST(play.stat(0) == strength + 10);
    play.turn();
    if (version == Expansion::wotlk)
    {
        auto const all = play.heard(3, Opcode::SMSG_AURA_UPDATE);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        BOOST_TEST((read_aura_update(all[0]) == std::vector<Shown>{{1, id::totem, 3}, {2, 0, 0}}));
    }
    else
        BOOST_TEST(play.heard(2, Opcode::SMSG_UPDATE_AURA_DURATION).empty());
}

// An area may be better in one thing and not in the other: 3.3.5a weighs each effect.
BOOST_AUTO_TEST_CASE(a_part_of_an_aura_is_put_out)
{
    Stacked play{Expansion::wotlk};
    auto const intellect = play.stat(3);
    auto const spirit = play.stat(4);
    auto const its = play.lay(1, id::brilliance);
    play.lay(3, id::fel_mind);
    BOOST_TEST(play.on() == "1459/1 x1: 1, 54424/3 x1: 2");
    BOOST_TEST(play.stat(3) == intellect + 30);
    BOOST_TEST(play.stat(4) == spirit + 14);
    play.take(its);
    BOOST_TEST(play.on() == "54424/3 x1: 3");
    BOOST_TEST(play.stat(3) == intellect + 12);
}

BOOST_DATA_TEST_CASE(two_of_an_area_that_are_equal, each_version, version)
{
    Stacked play{version};
    auto const strength = play.stat(0);
    auto const first = play.lay(1, id::totem);
    auto const second = play.lay(3, id::totem);
    BOOST_TEST(play.on() == play.of_two("8076/1 x1: 3, 8076/3 x1: 0")); // the lowest slot
    BOOST_TEST(play.stat(0) == strength + 10);
    play.take(first);
    BOOST_TEST(play.on() == play.of_two("8076/3 x1: 3"));
    play.lay(1, id::totem); // in the slot that is free, a lower one
    BOOST_TEST(play.on() == play.of_two("8076/3 x1: 0, 8076/1 x1: 3"));
    play.take(second);
}

BOOST_DATA_TEST_CASE(something_more_powerful_is_there, each_version, version)
{
    Stacked play{version};
    play.put(1, id::scroll);
    BOOST_TEST(play.on() == "8118/1 x1: 1");
    play.told.clear();
    play.put(3, id::horn); // of another line: both give strength
    BOOST_TEST(play.on() == play.of_two("57330/3 x1: 3"));
    if (version == Expansion::wotlk)
    {
        auto const all = play.heard(1, Opcode::SMSG_AURA_UPDATE);
        BOOST_TEST_REQUIRE(all.size() == 1U); // it leaves and the other comes, at once: in another slot, for it was there still
        BOOST_TEST((read_aura_update(all[0]) == std::vector<Shown>{{1, 0, 0}, {2, id::horn, 3}}));
    }
    play.told.clear();
    play.put(1, id::scroll);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::aura_bounced));
    BOOST_TEST(play.on() == play.of_two("57330/3 x1: 3"));
    // On its way when the better one came: it comes to nothing, and nothing else is changed.
    BOOST_TEST(play.lay(1, id::scroll) == 0U);
    BOOST_TEST(play.on() == play.of_two("57330/3 x1: 3"));
}

BOOST_DATA_TEST_CASE(what_harms_is_refused_too, each_version, version)
{
    Stacked play{version};
    play.put(1, id::hex_2);
    BOOST_TEST(play.on() == "60510/1 x1: 1");
    play.told.clear();
    play.put(3, id::hex);
    BOOST_TEST(play.refused(3) == play.number(spells::CastResult::aura_bounced));
    play.told.clear();
    play.put(3, id::sure_hex);
    BOOST_TEST(play.refused(3) == -1); // it goes, and comes to nothing
    BOOST_TEST(play.on() == "60510/1 x1: 1");
    // On oneself, without a name.
    play.put(1, id::later, 0);
    play.told.clear();
    play.put(1, id::late, 0);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::aura_bounced));
}

BOOST_DATA_TEST_CASE(what_would_come_to_nothing, each_version, version)
{
    Stacked play{version};
    auto const better = [&](std::uint32_t spell, Guid by) { return world::has_a_better(play.map(2), play.entity(2), *world::spell_of(play.map(2), spell), by); };
    BOOST_TEST(!better(id::fortitude, 1));
    play.put(3, id::fortitude_2);
    BOOST_TEST(better(id::fortitude, 1));
    BOOST_TEST(!better(id::fortitude_2, 1));
    BOOST_TEST(!better(id::fortitude, 99)); // nobody
    // With what its caster's talents make of it: 12 against 8.
    world::learn(play.map(1), play.entity(1), id::fervour);
    BOOST_TEST(!better(id::fortitude, 1));
    play.put(1, id::fortitude);
    BOOST_TEST(play.on() == "1243/1 x1: 1");
    BOOST_TEST(better(id::fortitude_2, 3));
}

BOOST_DATA_TEST_CASE(two_paladins, each_version, version)
{
    Stacked play{version};
    play.put(1, id::might);
    play.put(3, id::kings);
    BOOST_TEST(play.on() == "19740/1 x1: 1, 20217/3 x1: 1"); // one of each
    play.put(1, id::kings); // the same, of another: it takes its place, and that of its own other one
    BOOST_TEST(play.on() == "20217/1 x1: 1");
    play.put(3, id::might);
    BOOST_TEST(play.on() == "20217/1 x1: 1, 19740/3 x1: 1");
}

// Of a family there is one at a time: the one that was there goes first, and leaves its slot. A weaker one goes after.
BOOST_DATA_TEST_CASE(in_which_slot, each_version, version)
{
    Stacked play{version};
    auto const slot = [&](std::uint32_t spell) {
        auto const& all = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
        return int{std::ranges::find(all, spell, &world::Aura::spell)->slot};
    };
    play.lay(1, id::might);
    BOOST_TEST(slot(id::might) == 1);
    play.lay(1, id::kings);
    BOOST_TEST(slot(id::kings) == 1);
    play.lay(1, id::fortitude);
    BOOST_TEST(slot(id::fortitude) == 2);
    play.lay(1, id::fortitude_2);
    BOOST_TEST(slot(id::fortitude_2) == 3);
    play.lay(1, id::scroll);
    BOOST_TEST(slot(id::scroll) == 2);
}

BOOST_DATA_TEST_CASE(two_priests, each_version, version)
{
    Stacked play{version};
    play.put(1, id::renew);
    play.put(3, id::renew);
    // Both heal since the 2.0 alone.
    BOOST_TEST(play.on() == (version == Expansion::classic ? "139/3 x1: 1" : "139/1 x1: 1, 139/3 x1: 1"));
    play.put(1, id::fortitude);
    play.put(3, id::fortitude);
    BOOST_TEST(play.on() == (version == Expansion::classic ? "139/3 x1: 1, 1243/3 x1: 1" : "139/1 x1: 1, 139/3 x1: 1, 1243/3 x1: 1"));
}

BOOST_DATA_TEST_CASE(a_pile_of_several_casters, each_version, version)
{
    Stacked play{version};
    auto const agility = play.stat(1);
    play.put(1, id::pile);
    play.told.clear();
    play.put(3, id::pile);
    BOOST_TEST(play.on() == "60500/1 x2: 1"); // it stays its first one's
    BOOST_TEST(play.stat(1) == agility - 6);
    if (version == Expansion::tbc)
    {
        BOOST_TEST(play.heard(1, Opcode::SMSG_SET_EXTRA_AURA_INFO).size() == 1U);
        BOOST_TEST(play.heard(3, Opcode::SMSG_SET_EXTRA_AURA_INFO).empty());
    }
    play.put(3, id::pile);
    play.put(3, id::pile);
    BOOST_TEST(play.on() == "60500/1 x3: 1");
    play.put(1, id::own_pile);
    play.put(3, id::own_pile);
    play.put(3, id::own_pile);
    BOOST_TEST(play.on() == "60500/1 x3: 1, 60501/1 x1: 1, 60501/3 x2: 1");
}

BOOST_DATA_TEST_CASE(one_more_of_a_pile_in_the_middle_of_a_tick, each_version, version)
{
    Stacked play{version};
    play.lay(1, id::warm_pile);
    play.wait(2000ms);
    play.told.clear();
    play.lay(3, id::warm_pile);
    BOOST_TEST(play.on() == "60502/1 x2: 1");
    play.wait(900ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).empty());
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 1U); // at its hour
    play.wait(2900ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 1U);
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 2U);
}

BOOST_DATA_TEST_CASE(one_that_is_put_out_does_not_tick, each_version, version)
{
    Stacked play{version};
    play.map(2).set(play.entity(2), Field::UNIT_FIELD_HEALTH, 100, {});
    auto const first = play.lay(1, id::warm_place);
    play.wait(1000ms);
    play.lay(3, id::warm_place);
    BOOST_TEST(play.on() == "60503/1 x1: 1, 60503/3 x1: 0");
    play.wait(6000ms); // at 3 s and 6 s; the other would have at 4 s and 7 s
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 2U);
    play.take(first);
    BOOST_TEST(play.on() == "60503/3 x1: 1");
    play.told.clear();
    play.wait(2900ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).empty());
    play.turn(); // at 10 s: it kept its hours
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 1U);
}

BOOST_DATA_TEST_CASE(kept_when_its_player_leaves, each_version, version)
{
    Stacked play{version};
    auto const strength = play.stat(0);
    play.lay(2, id::totem); // its own: one that another lends to it is not kept (AreaAuras.h)
    play.lay(3, id::horn);
    play.lay(1, id::pile);
    play.lay(3, id::pile);
    auto const all = play.on();
    BOOST_TEST(all == play.of_two("8076/2 x1: 0, 57330/3 x1: 3, 60500/1 x2: 1"));
    auto kept = play.state(2);
    std::ranges::reverse(kept.rows.character_aura); // a store gives them in any order
    BOOST_TEST(kept.rows.character_aura_effect.size() == (version == Expansion::wotlk ? 6U : 4U)); // those that are out too, and its stance's
    play.world->remove(2);
    play.turn();
    play.enter(kept);
    BOOST_TEST(play.on() == all);
    BOOST_TEST(play.stat(0) == strength + 15);
    auto const& there = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
    play.take(std::ranges::find(there, id::horn, &world::Aura::spell)->id);
    BOOST_TEST(play.on() == play.of_two("8076/2 x1: 3, 60500/1 x2: 1"));
    BOOST_TEST(play.stat(0) == strength + 10);
}

// Kept by older rules, two that do not go together any more: the last one stays.
BOOST_DATA_TEST_CASE(two_kept_that_do_not_go_together, each_version, version)
{
    Stacked play{version};
    play.lay(1, id::might);
    auto kept = play.state(2);
    auto row = kept.rows.character_aura.back();
    auto effect = kept.rows.character_aura_effect.back();
    row.aura_index = effect.aura_index = 7;
    row.spell_id = static_cast<std::int32_t>(id::kings);
    kept.rows.character_aura.push_back(row);
    kept.rows.character_aura_effect.push_back(effect);
    play.world->remove(2);
    play.enter(kept);
    BOOST_TEST(play.on() == "20217/1 x1: 1");
}

BOOST_DATA_TEST_CASE(the_recovery_of_one_whose_place_is_taken, each_version, version)
{
    Stacked play{version};
    play.cast(1, id::late);
    BOOST_TEST(play.on(1) == "60505/1 x1: 1");
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).empty());
    play.cast(1, id::later);
    BOOST_TEST(play.on(1) == "60506/1 x1: 1");
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).size() == 1U);
}

// A passive that waits for a form puts nothing out meanwhile.
BOOST_DATA_TEST_CASE(a_passive_that_does_not_act_weighs_nothing, each_version, version)
{
    Stacked play{version};
    auto const spirit = play.stat(4);
    world::learn(play.map(2), play.entity(2), id::defensive_stance);
    world::learn(play.map(2), play.entity(2), id::leads_too);
    BOOST_TEST(play.stat(4) == spirit + 4);
    world::learn(play.map(2), play.entity(2), id::leads);
    BOOST_TEST(play.stat(4) == spirit + 9);
    play.cast(2, id::defensive_stance);
    BOOST_TEST(play.stat(4) == spirit + 4);
}

// The clients' own spells, when CM_REAL_CLIENT_DATA says where cm_extract wrote them.
BOOST_DATA_TEST_CASE(real_auras, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    BOOST_TEST_REQUIRE(tables->stacking(version) != nullptr);
    Stacked play{version, tables};
    auto const clear = [&] {
        auto const all = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
        for (auto const& aura : all)
            if (aura.origin == world::Aura::Origin::cast && aura.spell != id::battle_stance)
                play.take(aura.id);
        BOOST_TEST(play.on().empty());
    };
    // The totem of the first rank, and the scroll: 10 against 5.
    play.lay(1, id::totem);
    BOOST_TEST(play.lay(3, id::scroll) == 0U);
    clear();
    if (version == Expansion::wotlk)
    {
        play.lay(1, id::totem);
        play.lay(3, id::horn);
        play.lay(1, id::scroll);
        auto const& all = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
        auto const its = [&](std::uint32_t spell) { return *std::ranges::find(all, spell, &world::Aura::spell); };
        BOOST_TEST(int{its(id::totem).effects} == 4); // its third is of no group
        BOOST_TEST(int{its(id::horn).effects} == 3);
        BOOST_TEST(play.on().find("8118") == std::string::npos);
        clear();
    }
    // Two blessings.
    play.lay(1, id::might);
    play.lay(3, id::kings);
    BOOST_TEST(play.names() == "19740/1, 20217/3");
    clear();
    play.lay(1, id::renew);
    play.lay(3, id::renew);
    BOOST_TEST(play.names() == (version == Expansion::classic ? "139/3" : "139/1, 139/3"));
    clear();
    play.lay(1, id::fortitude_2);
    BOOST_TEST(play.lay(3, id::fortitude) == 0U);
    play.lay(3, id::prayer_of_fortitude);
    BOOST_TEST(play.names() == "21562/3");
    clear();
    // A mage's frost armour, then its ice armour; two warriors that sunder.
    play.lay(1, 168);
    play.lay(1, 7302);
    BOOST_TEST(play.on().starts_with("7302/1"));
    clear();
    std::uint32_t const sunder = version == Expansion::wotlk ? 58567 : 7386;
    play.lay(1, sunder);
    play.lay(3, sunder);
    BOOST_TEST(play.on().starts_with(std::format("{}/1 x2", sunder)));
    clear();
}

BOOST_AUTO_TEST_SUITE_END()
