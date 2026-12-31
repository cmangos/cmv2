// SPDX-License-Identifier: MIT
#include "SomeSpells.h"
#include "game/spells/Attributes.h"
#include "game/spells/Procs.h"

#include <boost/test/unit_test.hpp>

#include <string_view>
#include <vector>

using namespace cm::spells;
using namespace cm::spells::test;
using cm::gamedata::Spell;
using cm::link::Expansion;

namespace
{

constexpr std::uint64_t me = 1;
constexpr std::uint64_t foe = 2;
constexpr std::uint64_t someone = 3;

// Auras of which each casts 900 on oneself, at every blow given or taken, always; a test changes what it is about.
struct Bench
{
    Expansion version = Expansion::wotlk;
    std::vector<Spell> spells{made([](Spell& spell) { spell.id = 900; spell.implicit_target_a[0] = 1; })};
    ProcNotes notes{Expansion::wotlk};
    cm::gamedata::SpellData data;
    ProcTable table;
    Procs procs;
    ProcBearer self{.id = me, .health = 10'000, .mana = 5'000, .attack_power = 1'000};
    ProcOther other{.id = foe, .health = 20'000, .mana = 4'000};
    double roll = 0;
    int thrown = 0;
    std::uint64_t now = 1'000'000;

    explicit Bench(Expansion of = Expansion::wotlk) : version{of}, notes{of} {}

    Spell& aura(std::uint32_t id, std::uint32_t events = 0x1C)
    {
        spells.push_back(made([&](Spell& spell) {
            spell.id = id;
            spell.effect_aura[0] = 42;
            spell.effect_trigger_spell[0] = 900;
            spell.proc_type_mask = events;
            spell.proc_chance = 100;
        }));
        return spells.back();
    }
    void write(std::string_view text) { BOOST_TEST_REQUIRE(notes.add(text).has_value()); }
    void read()
    {
        data = some_data(version);
        data.client = cm::gamedata::Table<Spell>{spells};
        table = ProcTable{data, ClassMasks{version}, notes};
    }
    void put(std::uint8_t place, std::uint32_t id, std::int32_t amount = 0, std::uint16_t charges = 0, std::uint64_t caster = me)
    {
        procs.put({.place = place, .lines = table.of(id), .charges = charges, .caster = caster, .amounts = {amount, amount, amount}});
    }
    std::vector<Proc> happen(ProcEvent const& event, ProcSide side = ProcSide::done)
    {
        std::vector<Proc> out;
        thrown = 0;
        procs.happen(version, side, event, self, other, now, [&] { ++thrown; return roll; }, out);
        return out;
    }
    std::size_t count(ProcEvent const& event, ProcSide side = ProcSide::done)
    {
        now += 60'000;
        return happen(event, side).size();
    }
};

ProcEvent const swing{.damage = 100};

Spell spell_of(std::uint8_t defense, std::uint8_t family = 0, ClassMask mask = {})
{
    return made([&](Spell& spell) {
        spell.id = 5000;
        spell.defense_type = defense;
        spell.spell_class_set = family;
        spell.spell_class_mask = mask;
        spell.equipped_item_class = -1;
    });
}

} // namespace

BOOST_AUTO_TEST_CASE(which_events_it_is)
{
    using namespace proc_event;
    auto const done = [](ProcEvent const& event, Expansion version = Expansion::wotlk) { return events_of(event, ProcSide::done, version); };
    auto const taken = [](ProcEvent const& event) { return events_of(event, ProcSide::taken, Expansion::wotlk); };
    BOOST_TEST(done(swing) == (deal_swing | main_hand));
    BOOST_TEST(done(swing, Expansion::classic) == deal_swing);
    BOOST_TEST(done({.hand = ProcEvent::Hand::off}, Expansion::tbc) == (deal_swing | off_hand));
    BOOST_TEST(taken(swing) == (take_swing | take_damage));
    BOOST_TEST(taken({.absorbed = 50}) == take_swing); // nothing was lost

    auto const melee = spell_of(2);
    auto const ranged = spell_of(3);
    auto magic = spell_of(1);
    BOOST_TEST(done({.spell = &melee}) == (deal_melee_ability | main_hand));
    BOOST_TEST(taken({.spell = &melee}) == take_melee_ability);
    BOOST_TEST(done({.spell = &ranged}) == deal_ranged_ability);
    auto shot = ranged;
    shot.attributes_ex_b = attribute_ex_b::auto_repeat;
    BOOST_TEST(done({.spell = &shot}) == deal_shot);
    shot.defense_type = 1; // a wand
    BOOST_TEST(taken({.spell = &shot}) == take_shot);
    BOOST_TEST(done({.spell = &magic}) == deal_harmful_spell);
    BOOST_TEST(taken({.helpful = true, .spell = &magic}) == take_helpful_spell);
    BOOST_TEST(done({.kind = ProcEvent::Kind::tick, .spell = &magic}) == deal_tick);
    BOOST_TEST(taken({.kind = ProcEvent::Kind::tick, .spell = &magic, .damage = 5}) == (take_tick | take_damage));
    magic.attributes = attribute::ability;
    BOOST_TEST(done({.spell = &magic}) == deal_harmful_ability);
    BOOST_TEST(taken({.helpful = true, .spell = &magic}) == take_helpful_ability);
    auto heroic = melee;
    heroic.attributes = attribute::next_swing;
    BOOST_TEST(done({.spell = &heroic}) == (deal_melee_ability | deal_swing | main_hand));
    BOOST_TEST(taken({.spell = &heroic}) == (take_melee_ability | take_swing));
    auto const frost_trap = spell_of(1, 9, {0x10, 0, 0});
    BOOST_TEST(done({.spell = &frost_trap}) == (deal_harmful_spell | trap));
    auto quiet = magic;
    quiet.attributes_ex_c = 0x00010000; // it sets nothing off for who casts it
    BOOST_TEST(done({.spell = &quiet}) == 0U);
    BOOST_TEST(taken({.spell = &quiet}) == take_harmful_ability);
    BOOST_TEST(done({.kind = ProcEvent::Kind::kill}) == kill);
    BOOST_TEST(taken({.kind = ProcEvent::Kind::death}) == death);
    BOOST_TEST(done({.kind = ProcEvent::Kind::heartbeat}) == heartbeat);
}

// As they were counted in what the official servers sent.
BOOST_AUTO_TEST_CASE(those_that_were_measured)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        Bench bench{version};
        auto& vengeance = bench.aura(20049, 0x11154);
        vengeance.attributes_ex_c = 0x00080000;
        bench.aura(12322, 0x4).proc_chance = 40; // Unbridled Wrath
        auto& wisdom = bench.aura(20186, 0x222A8);
        wisdom.effect_aura[0] = version == Expansion::wotlk ? 4 : 42;
        bench.spells.push_back(made([](Spell& spell) { spell.id = 20268; spell.implicit_target_a[0] = 1; }));
        bench.spells.push_back(made([](Spell& spell) { spell.id = 51124; spell.implicit_target_a[0] = 1; }));
        auto& machine = bench.aura(51130, 0x4);
        machine.effect_trigger_spell[0] = 51124;
        machine.proc_chance = 100;
        bench.notes = ProcNotes::own(version);
        bench.read();
        bench.put(1, 20049);
        bench.put(2, 12322);

        // Vengeance, of a critical strike only: before the blow is told; Unbridled Wrath, after.
        auto const crit = bench.happen({.on = proc_on::crit, .damage = 100});
        BOOST_TEST_REQUIRE(crit.size() == 2U);
        BOOST_TEST((crit[0].place == 2 && !crit[0].instant && crit[0].cast == 900U && crit[0].to == ProcTo::self));
        BOOST_TEST((crit[1].place == 1 && crit[1].instant));
        bench.now += 60'000;
        auto const hit = bench.happen(swing);
        BOOST_TEST_REQUIRE(hit.size() == 1U);
        BOOST_TEST(hit[0].place == 2);

        if (version != Expansion::wotlk)
            continue;
        // Judgement of Wisdom, on who is struck: a part of the mana of who strikes, for it.
        bench.procs.clear();
        bench.put(40, 20186, 1, 0, someone);
        auto const blessed = bench.happen(swing, ProcSide::taken);
        BOOST_TEST_REQUIRE(blessed.size() == 1U);
        BOOST_TEST((blessed[0].to == ProcTo::other && !blessed[0].instant && blessed[0].cast == 20268U));
        BOOST_TEST(blessed[0].amount.value() == 80);
        bench.other.mana = 0; // it has none
        BOOST_TEST(bench.happen(swing, ProcSide::taken).empty());
        // Killing Machine: five times a minute, critical or not.
        bench.procs.clear();
        bench.put(1, 51130);
        bench.self.weapon_ms = {3'600, 1'800, 0}; // 30 % and 15 %
        for (auto const on : {proc_on::hit, proc_on::crit})
        {
            bench.roll = 0.299;
            BOOST_TEST(bench.happen({.on = on, .damage = 100}).size() == 1U);
            BOOST_TEST(bench.happen({.hand = ProcEvent::Hand::off, .on = on, .damage = 100}).empty());
            bench.roll = 0.301;
            BOOST_TEST(bench.happen({.on = on, .damage = 100}).empty());
            bench.roll = 0.149;
            BOOST_TEST(bench.happen({.hand = ProcEvent::Hand::off, .on = on, .damage = 100}).size() == 1U);
        }
    }
}

BOOST_AUTO_TEST_CASE(the_last_aura_put_goes_first)
{
    Bench bench;
    for (std::uint32_t const id : {10U, 11U, 12U, 13U})
        bench.aura(id);
    bench.read();
    bench.put(3, 10);
    bench.put(0, 11);
    bench.put(60, 12);
    bench.put(7, 13);
    auto const places = [&] {
        std::vector<int> out;
        for (auto const& proc : bench.happen(swing))
            out.push_back(proc.place);
        return out;
    };
    BOOST_TEST((places() == std::vector{60, 7, 3, 0}));
    BOOST_TEST(bench.thrown == 4); // each one its own
    bench.procs.take(7);
    bench.procs.take(8); // none there
    BOOST_TEST((places() == std::vector{60, 3, 0}));
    bench.put(3, 999); // another came there, that listens to nothing
    BOOST_TEST((places() == std::vector{60, 0}));
    BOOST_TEST(bench.procs.size() == 2U);
}

BOOST_AUTO_TEST_CASE(what_nobody_listens_to_costs_no_dice)
{
    Bench bench;
    bench.aura(10, 0x4);
    bench.aura(11, 0x10000);
    bench.read();
    BOOST_TEST(bench.happen(swing).empty());
    bench.put(1, 10);
    BOOST_TEST(bench.procs.events() == 0x4U);
    BOOST_TEST(bench.happen(swing, ProcSide::taken).empty());
    BOOST_TEST(bench.thrown == 0);
    bench.put(2, 11);
    BOOST_TEST(bench.procs.events() == 0x10004U);
    BOOST_TEST(bench.happen(swing).size() == 1U);
    BOOST_TEST(bench.thrown == 1);
    bench.procs.take(1);
    BOOST_TEST(bench.procs.events() == 0x10000U);
    // An effect that is not on this one does not count.
    bench.procs.put({.place = 3, .lines = bench.table.of(10), .effects = 0b110});
    BOOST_TEST(bench.procs.size() == 1U);
}

BOOST_AUTO_TEST_CASE(how_it_lands)
{
    Bench bench;
    for (std::uint32_t id = 10; id <= 15; ++id)
        bench.aura(id);
    bench.write("wotlk 11 0 on=crit\nwotlk 12 0 on=dodge,parry,block\nwotlk 13 0 on=hit,crit,miss\nwotlk 14 0 on=hit,crit,absorb\nwotlk 15 0 on=empty");
    bench.read();
    auto const goes = [&](std::uint32_t id, ProcEvent const& event) {
        bench.procs.clear();
        bench.put(1, id);
        return bench.count(event) == 1;
    };
    ProcEvent const missed{.on = proc_on::miss};
    ProcEvent const dodged{.on = proc_on::dodge};
    ProcEvent const in_part{.damage = 10, .absorbed = 90, .blocked = 5};
    ProcEvent const absorbed{.absorbed = 100};
    ProcEvent const blocked{.blocked = 100};
    ProcEvent const critical{.on = proc_on::crit, .damage = 200};
    ProcEvent const nothing{};
    //              hit                    critical                missed                dodged                in part               absorbed              blocked
    BOOST_TEST((goes(10, swing) && goes(10, critical) && !goes(10, missed) && !goes(10, dodged) && goes(10, in_part) && !goes(10, absorbed) && !goes(10, blocked)));
    BOOST_TEST((!goes(11, swing) && goes(11, critical) && !goes(11, missed) && !goes(11, dodged) && !goes(11, in_part) && !goes(11, absorbed) && !goes(11, blocked)));
    BOOST_TEST((!goes(12, swing) && !goes(12, critical) && !goes(12, missed) && goes(12, dodged) && goes(12, in_part) && !goes(12, absorbed) && goes(12, blocked)));
    BOOST_TEST((goes(13, swing) && goes(13, critical) && goes(13, missed) && !goes(13, dodged) && goes(13, in_part) && !goes(13, absorbed) && !goes(13, blocked)));
    BOOST_TEST((goes(14, swing) && goes(14, critical) && !goes(14, missed) && !goes(14, dodged) && goes(14, in_part) && goes(14, absorbed) && !goes(14, blocked)));
    // What has no damage at all sets off only those that wait for it, or that choose their spells.
    BOOST_TEST((!goes(10, nothing) && !goes(14, nothing) && goes(15, nothing) && goes(15, swing) && !goes(15, missed) && !goes(15, absorbed)));
}

BOOST_AUTO_TEST_CASE(which_spells)
{
    Bench bench;
    auto& chooses = bench.aura(10, 0x10004);
    chooses.spell_class_set = 3;
    chooses.effect_spell_class_mask_a = {0x20, 0, 0x4};
    bench.aura(11, 0x10004);
    bench.aura(12, 0x10004);
    bench.aura(13, 0x10004);
    bench.write("wotlk 11 0 school=14\nwotlk 12 0 bits=3:0\nwotlk 13 0 mech=840");
    bench.read();
    auto const goes = [&](std::uint32_t id, ProcEvent const& event) {
        bench.procs.clear();
        bench.put(1, id);
        return bench.count(event) == 1;
    };
    auto const frostbolt = spell_of(1, 3, {0x20, 0, 0});
    auto const third_word = spell_of(1, 3, {0, 0, 0x4});
    auto const fireball = spell_of(1, 3, {0x1, 0, 0});
    auto const of_another = spell_of(1, 5, {0x20, 0, 0});
    BOOST_TEST(goes(10, {.spell = &frostbolt, .damage = 1}));
    BOOST_TEST(goes(10, {.spell = &frostbolt})); // it has no damage: it was chosen all the same
    BOOST_TEST(goes(10, {.spell = &third_word, .damage = 1}));
    BOOST_TEST(!goes(10, {.spell = &fireball, .damage = 1}));
    BOOST_TEST(!goes(10, {.spell = &of_another, .damage = 1}));
    BOOST_TEST(goes(10, swing));
    BOOST_TEST(goes(11, {.schools = 0x10, .spell = &frostbolt, .damage = 1}));
    BOOST_TEST(!goes(11, {.schools = 0x20, .spell = &frostbolt, .damage = 1}));
    BOOST_TEST(!goes(11, swing));
    BOOST_TEST(goes(12, {.spell = &fireball, .damage = 1}));
    BOOST_TEST(!goes(12, {.spell = &of_another, .damage = 1}));
    auto stuns = spell_of(1);
    stuns.effect_mechanic[1] = 12;
    BOOST_TEST(goes(13, {.spell = &stuns, .damage = 1}));
    BOOST_TEST(!goes(13, {.spell = &frostbolt, .damage = 1}));
    BOOST_TEST(!goes(13, swing));
}

BOOST_AUTO_TEST_CASE(the_ticks_of_the_right_side)
{
    Bench bench;
    bench.aura(10, 0x40000);
    bench.aura(11, 0x50000);
    bench.aura(12, 0x44000);
    bench.aura(13, 0x80000);
    bench.aura(14, 0x100000); // any damage
    bench.read();
    auto const goes = [&](std::uint32_t id, ProcEvent const& event, ProcSide side = ProcSide::done) {
        bench.procs.clear();
        bench.put(1, id);
        return bench.count(event, side) == 1;
    };
    auto const spell = spell_of(1, 5);
    ProcEvent const harm{.kind = ProcEvent::Kind::tick, .spell = &spell, .damage = 5};
    ProcEvent const heal{.kind = ProcEvent::Kind::tick, .helpful = true, .spell = &spell, .healed = 5};
    BOOST_TEST((goes(10, harm) && goes(10, heal)));
    BOOST_TEST((goes(11, harm) && !goes(11, heal)));
    BOOST_TEST((!goes(12, harm) && goes(12, heal)));
    BOOST_TEST((goes(13, harm, ProcSide::taken) && !goes(13, heal, ProcSide::taken)));
    BOOST_TEST((goes(14, harm, ProcSide::taken) && !goes(14, heal, ProcSide::taken)));
}

BOOST_AUTO_TEST_CASE(what_goes_off_sets_nothing_off)
{
    Bench bench;
    bench.aura(10, 0x10004);
    bench.aura(11, 0x10004).attributes_ex_c = 0x04000000; // by those too
    bench.spells.push_back(made([](Spell& spell) { spell.id = 901; spell.effect[0] = 19; spell.implicit_target_a[0] = 1; }));
    bench.aura(12, 0x10004).effect_trigger_spell[0] = 901; // more swings
    bench.read();
    bench.put(1, 10);
    auto spell = spell_of(1);
    ProcEvent const other_proc{.by_a_proc = true, .spell = &spell, .damage = 5};
    BOOST_TEST(bench.happen(other_proc).empty());
    BOOST_TEST(bench.thrown == 0);
    spell.attributes_ex_c = 0x00000200; // that one counts as cast by oneself: a shot of Arcane Missiles
    BOOST_TEST(bench.happen(other_proc).size() == 1U);
    spell.attributes_ex_c = 0;
    bench.put(2, 11);
    auto const some = bench.happen(other_proc);
    BOOST_TEST_REQUIRE(some.size() == 1U);
    BOOST_TEST(some[0].place == 2);
    // A swing that an aura gave is a swing; but it never gives more of them.
    bench.procs.clear();
    bench.put(1, 10);
    bench.put(2, 12);
    BOOST_TEST(bench.happen(swing).size() == 2U);
    auto const given = bench.happen({.by_a_proc = true, .damage = 100});
    BOOST_TEST_REQUIRE(given.size() == 1U);
    BOOST_TEST(given[0].place == 1);
    // The ticks of what an aura put are ticks.
    bench.aura(13, 0x40000);
    bench.read();
    bench.procs.clear();
    bench.put(1, 13);
    BOOST_TEST(bench.happen({.kind = ProcEvent::Kind::tick, .by_a_proc = true, .spell = &spell, .damage = 5}).size() == 1U);
}

BOOST_AUTO_TEST_CASE(it_rests)
{
    Bench bench;
    bench.aura(10);
    bench.aura(11).attributes_ex_b = 0x00800000; // a miss begins its rest too
    bench.write("wotlk 10 0 rest=3500 chance=50\nwotlk 11 0 rest=3500 chance=50");
    bench.read();
    bench.put(1, 10);
    bench.roll = 0.5;
    BOOST_TEST(bench.happen(swing).empty());
    bench.roll = 0.499;
    BOOST_TEST(bench.happen(swing).size() == 1U); // a miss costs nothing
    bench.now += 3'499;
    BOOST_TEST(bench.happen(swing).empty());
    BOOST_TEST(bench.thrown == 0);
    bench.put(1, 10); // the same aura again: its rest goes on
    BOOST_TEST(bench.happen(swing).empty());
    bench.now += 1;
    BOOST_TEST(bench.happen(swing).size() == 1U);
    bench.put(1, 11); // another one at that place has its own
    bench.roll = 0.9;
    BOOST_TEST(bench.happen(swing).empty());
    BOOST_TEST(bench.thrown == 1);
    bench.roll = 0;
    BOOST_TEST(bench.happen(swing).empty());
    BOOST_TEST(bench.thrown == 0);
    bench.now += 3'500;
    BOOST_TEST(bench.happen(swing).size() == 1U);
}

// Arcane Concentration and the five missiles of a channel.
BOOST_AUTO_TEST_CASE(a_channel_has_one_chance)
{
    Bench bench;
    for (std::uint32_t const id : {10U, 11U, 12U})
        bench.aura(id, 0x10000).attributes_ex_b = 0x00800000;
    bench.spells.back().attributes_ex_b = 0;
    bench.write("wotlk 10 0 chance=10\nwotlk 11 0 chance=10 rest=1000\nwotlk 12 0 chance=10");
    bench.read();
    auto const missile = spell_of(1);
    auto const shot = [&](std::uint32_t cast) { return ProcEvent{.shares = 5, .spell = &missile, .cast = cast, .damage = 5}; };
    // Without a rest, each has its share of the chance.
    bench.put(1, 10);
    bench.roll = 0.021;
    BOOST_TEST(bench.happen(shot(1)).empty());
    BOOST_TEST(bench.thrown == 1);
    bench.roll = 0.019;
    BOOST_TEST(bench.happen(shot(1)).size() == 1U);
    // With one, the first of them throws for all, though it has rested since.
    bench.put(1, 11);
    bench.roll = 0.5;
    BOOST_TEST(bench.happen(shot(2)).empty());
    BOOST_TEST(bench.thrown == 1);
    bench.now += 2'000;
    bench.roll = 0;
    BOOST_TEST(bench.happen(shot(2)).empty());
    BOOST_TEST(bench.thrown == 0);
    BOOST_TEST(bench.happen(shot(3)).size() == 1U);
    // Any other aura: each shot has the whole chance.
    bench.put(1, 12);
    bench.roll = 0.099;
    BOOST_TEST(bench.happen(shot(4)).size() == 1U);
    BOOST_TEST(bench.happen(shot(4)).size() == 1U);
}

BOOST_AUTO_TEST_CASE(the_charges)
{
    Bench bench;
    bench.aura(10).proc_charges = 2;
    auto& burns = bench.aura(11);
    burns.proc_charges = 2;
    burns.attributes = 0x00000001;
    auto& inner_fire = bench.aura(12, 0x8);
    inner_fire.effect_aura = {22, 99, 0};
    inner_fire.proc_charges = 20;
    bench.write("wotlk 10 0 chance=50\nwotlk 11 0 chance=50");
    bench.read();
    bench.put(1, 10, 0, 2);
    bench.roll = 0.9;
    BOOST_TEST(bench.happen(swing).empty());
    BOOST_TEST(bench.procs.charges(1) == 2);
    bench.roll = 0;
    BOOST_TEST(bench.happen(swing)[0].spends);
    BOOST_TEST(bench.procs.charges(1) == 1);
    BOOST_TEST(bench.happen(swing)[0].spends);
    BOOST_TEST(bench.procs.charges(1) == 0);
    BOOST_TEST(bench.happen(swing).empty()); // though nobody took it away yet
    BOOST_TEST(bench.procs.events() == 0U);
    bench.put(1, 10, 0, 1);
    BOOST_TEST(bench.happen(swing).size() == 1U);

    bench.put(1, 11, 0, 2);
    bench.roll = 0.9;
    auto const burned = bench.happen(swing);
    BOOST_TEST_REQUIRE(burned.size() == 1U);
    BOOST_TEST((burned[0].spends && burned[0].act == ProcAct::spend && burned[0].line == nullptr && burned[0].place == 1));
    BOOST_TEST(bench.procs.charges(1) == 1);

    bench.roll = 0;
    bench.put(1, 12, 0, 20);
    auto const spent = bench.happen(swing, ProcSide::taken); // two effects, one charge, said once
    BOOST_TEST_REQUIRE(spent.size() == 1U);
    BOOST_TEST((spent[0].act == ProcAct::spend && spent[0].spends && !spent[0].amount));
    BOOST_TEST(bench.happen({.on = proc_on::parry}, ProcSide::taken).empty());
    BOOST_TEST(bench.happen({.absorbed = 100}, ProcSide::taken).empty());
    BOOST_TEST(bench.procs.charges(1) == 19);
    BOOST_TEST(bench.procs.charges(2) == 0);
}

BOOST_AUTO_TEST_CASE(several_effects_share_the_dice)
{
    Bench bench;
    auto& two = bench.aura(10);
    two.effect_aura[1] = 42;
    two.effect_trigger_spell[1] = 900;
    two.proc_charges = 3;
    bench.write("wotlk 10 0 chance=60\nwotlk 10 1 chance=30");
    bench.read();
    bench.put(1, 10, 0, 3);
    bench.roll = 0.2;
    auto const both = bench.happen(swing);
    BOOST_TEST_REQUIRE(both.size() == 2U);
    BOOST_TEST((both[0].spends && !both[1].spends && both[1].line->effect == 1));
    BOOST_TEST(bench.thrown == 1);
    BOOST_TEST(bench.procs.charges(1) == 2);
    bench.roll = 0.5;
    BOOST_TEST(bench.happen(swing).size() == 1U);
}

BOOST_AUTO_TEST_CASE(how_likely)
{
    Bench bench;
    bench.aura(10, 0x5551C);
    bench.write("wotlk 10 0 ppm=2 chance=10");
    bench.read();
    auto line = bench.table.of(10)[0];
    bench.self.weapon_ms = {2'600, 1'500, 3'000};
    auto const near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    BOOST_TEST(near(chance_of(line, ProcSide::done, swing, bench.self), 2.6 * 2 / 60));
    BOOST_TEST(near(chance_of(line, ProcSide::done, {.hand = ProcEvent::Hand::off}, bench.self), 0.05));
    BOOST_TEST(near(chance_of(line, ProcSide::done, {.hand = ProcEvent::Hand::ranged}, bench.self), 0.1));
    bench.self.weapon_ms[0] = 3'800;
    BOOST_TEST(near(chance_of(line, ProcSide::done, swing, bench.self), 3.8 * 2 / 60));
    BOOST_TEST(near(chance_of(line, ProcSide::taken, swing, bench.self), 0.1)); // the weapon is not its own
    // A chance for the whole channel, or for each of its shots.
    ProcEvent const one_of_five{.shares = 5};
    line.ppm = 0;
    BOOST_TEST(near(chance_of(line, ProcSide::done, one_of_five, bench.self), 0.1));
    line.flags |= ProcLine::shared;
    BOOST_TEST(near(chance_of(line, ProcSide::done, one_of_five, bench.self), 0.02));
    BOOST_TEST(near(per_minute(1, 3'600), 0.06));
}

BOOST_AUTO_TEST_CASE(who_did_it_and_in_what_state)
{
    Bench bench;
    bench.aura(10, 0xA0000);
    bench.aura(11).attributes_ex_c = 0x08000000; // only on who put it
    bench.aura(12).attributes_ex_c = 0x00200000; // only outdoors
    bench.aura(13).attributes_ex_d = 0x00080000; // even sitting
    auto& sword = bench.aura(14, 0xC);
    sword.equipped_item_class = 2;
    sword.equipped_item_subclass = 1 << 7;
    auto& shield = bench.aura(15, 0x4);
    shield.equipped_item_class = 4;
    shield.equipped_item_subclass = 1 << 6;
    auto& any = bench.aura(16);
    any.equipped_item_class = 2;
    any.equipped_item_subclass = 1 << 7;
    any.attributes_ex_c = 0x00000002;
    bench.aura(17);
    bench.aura(18, 0x2);
    bench.write("wotlk 10 0 from=caster\nwotlk 17 0 from=other");
    bench.read();
    auto const goes = [&](std::uint32_t id, ProcEvent const& event = swing, ProcSide side = ProcSide::done, std::uint64_t caster = me) {
        bench.procs.clear();
        bench.put(1, id, 0, 0, caster);
        return bench.count(event, side) == 1;
    };
    auto const pain = spell_of(1, 6);
    ProcEvent const tick{.kind = ProcEvent::Kind::tick, .spell = &pain, .damage = 5};
    BOOST_TEST((goes(10, tick, ProcSide::taken, foe) && !goes(10, tick, ProcSide::taken, someone)));
    BOOST_TEST((goes(11) && !goes(11, swing, ProcSide::done, foe)));
    BOOST_TEST(goes(12));
    bench.self.outdoors = false;
    BOOST_TEST((!goes(12) && goes(11)));
    bench.self.sitting = true;
    BOOST_TEST((!goes(11) && goes(13)));
    bench.self.sitting = false;
    // What must be worn, for one's own blows.
    BOOST_TEST((!goes(14) && goes(14, swing, ProcSide::taken) && !goes(15) && goes(16)));
    std::vector<Equipped> worn{{.slot = 15, .item_class = 2, .subclass = 7}, {.slot = 16, .item_class = 4, .subclass = 6}};
    bench.self.worn = worn;
    BOOST_TEST((goes(14) && !goes(14, {.hand = ProcEvent::Hand::off, .damage = 1}) && goes(15)));
    worn[0].subclass = 4;
    BOOST_TEST(!goes(14));
    bench.self.player = false;
    BOOST_TEST(goes(14));
    bench.self.player = true;
    // A kill that gives nothing is none, in a duel first of all.
    BOOST_TEST((goes(18, {.kind = ProcEvent::Kind::kill, .rewarding = true}) && !goes(18, {.kind = ProcEvent::Kind::kill})));
    BOOST_TEST(goes(17));
    bench.other.id = me;
    BOOST_TEST(!goes(17));
}

BOOST_AUTO_TEST_CASE(what_a_spell_forbids)
{
    Bench bench;
    bench.aura(10, 0x20000);
    bench.aura(11, 0x20000).attributes_ex_g = 0x40000000;
    bench.aura(12, 0x10010).attributes_ex_f = 0x00000080; // it stands for the one of a weapon
    bench.aura(13, 0x80000);
    bench.read();
    auto const goes = [&](std::uint32_t id, Spell const& spell, ProcSide side) {
        bench.procs.clear();
        bench.put(1, id);
        return bench.count({.spell = &spell, .damage = 5}, side) == 1;
    };
    auto spell = spell_of(1);
    BOOST_TEST(goes(10, spell, ProcSide::taken));
    spell.attributes_ex_c = 0x00020000;
    BOOST_TEST((!goes(10, spell, ProcSide::taken) && goes(11, spell, ProcSide::taken)));
    BOOST_TEST(goes(12, spell, ProcSide::done));
    spell.attributes_ex_d = 0x00800000;
    BOOST_TEST(!goes(12, spell, ProcSide::done));
    // What puts the aura does not set it off; its own ticks do.
    auto itself = spell_of(1);
    itself.id = 10;
    BOOST_TEST(!goes(10, itself, ProcSide::taken));
    itself.id = 13;
    bench.put(1, 13);
    BOOST_TEST(bench.happen({.kind = ProcEvent::Kind::tick, .spell = &itself, .damage = 5}, ProcSide::taken).size() == 1U);
}

BOOST_AUTO_TEST_CASE(how_much)
{
    Bench bench;
    for (std::uint32_t id = 10; id <= 24; ++id)
        bench.aura(id);
    bench.write("wotlk 10 0 of=damage part=20\nwotlk 11 0 of=struck most=50\nwotlk 12 0 of=healed over=3\nwotlk 13 0 of=gained\nwotlk 14 0 of=cost part=40\nwotlk 15 0 of=health\n"
                "wotlk 16 0 of=mana\nwotlk 17 0 of=attack\nwotlk 18 0 of=weapon part=60 over=6\nwotlk 19 0 of=other_health\nwotlk 20 0 of=other_mana part=2\nwotlk 21 0 of=amount\n"
                "wotlk 22 0 of=damage once=1 part=10\n");
    bench.read();
    bench.self.weapon_damage = {500, 200, 0};
    auto const comes_to = [&](std::uint32_t id, std::int32_t amount, ProcEvent const& event) -> std::int32_t {
        bench.procs.clear();
        bench.put(1, id, amount);
        auto const out = bench.happen(event);
        return out.empty() || !out[0].amount ? -1 : *out[0].amount;
    };
    BOOST_TEST(comes_to(10, 1, {.damage = 1'234}) == 246);
    BOOST_TEST(comes_to(11, 30, {.damage = 100, .absorbed = 200}) == 90);
    BOOST_TEST(comes_to(11, 100, {.damage = 9'000}) == 5'000); // no more than the half of its health
    auto const heal = spell_of(1);
    BOOST_TEST(comes_to(12, 15, {.spell = &heal, .healed = 1'000, .gained = 100}) == -1); // it listens to blows
    BOOST_TEST(comes_to(12, 15, {.healed = 1'000, .gained = 100}) == 50);
    BOOST_TEST(comes_to(13, 10, {.healed = 1'000, .gained = 100}) == 10);
    BOOST_TEST(comes_to(13, 10, {.healed = 1'000}) == -1); // all of it was too much
    BOOST_TEST(comes_to(14, 100, {.damage = 1, .cost = 300}) == 120);
    BOOST_TEST(comes_to(15, 4, swing) == 400);
    BOOST_TEST(comes_to(16, 2, swing) == 100);
    BOOST_TEST(comes_to(17, 25, swing) == 250);
    BOOST_TEST(comes_to(18, 1, swing) == 50);
    BOOST_TEST(comes_to(18, 1, {.hand = ProcEvent::Hand::off, .damage = 1}) == 20);
    BOOST_TEST(comes_to(19, 2, swing) == 400);
    BOOST_TEST(comes_to(20, 1, swing) == 80);
    BOOST_TEST(comes_to(21, -7, swing) == -7);
    BOOST_TEST(comes_to(23, 5, swing) == -1); // no amount: the spell as it is
    bench.self.mana = 0;
    BOOST_TEST(comes_to(16, 2, swing) == -1);
    BOOST_TEST(bench.thrown == 0);
    // Once for a cast, however many it strikes.
    bench.procs.clear();
    bench.put(1, 22);
    BOOST_TEST(bench.happen({.cast = 7, .damage = 100}).size() == 1U);
    BOOST_TEST(bench.happen({.cast = 7, .damage = 100}).empty());
    BOOST_TEST(bench.happen({.cast = 8, .damage = 100}).size() == 1U);
    BOOST_TEST(bench.happen({.damage = 100}).size() == 1U);
    BOOST_TEST(bench.happen({.damage = 100}).size() == 1U);
}

BOOST_AUTO_TEST_CASE(for_whom)
{
    Bench bench;
    bench.spells.push_back(made([](Spell& spell) { spell.id = 902; spell.effect[0] = 10; spell.implicit_target_a[0] = 21; }));
    bench.aura(10, 0x4004).effect_trigger_spell[0] = 902;
    bench.read();
    bench.put(1, 10);
    auto const heal = spell_of(1);
    BOOST_TEST((bench.happen({.helpful = true, .spell = &heal, .healed = 5})[0].to == ProcTo::other)); // who was healed
    BOOST_TEST((bench.happen(swing)[0].to == ProcTo::self));
}

BOOST_AUTO_TEST_CASE(the_end_of_a_cast)
{
    Bench bench{Expansion::classic};
    bench.aura(10, 0x10000);
    bench.aura(11, 0x10000);
    bench.write("vanilla 11 0 on=cast");
    bench.read();
    bench.put(1, 10);
    bench.put(2, 11);
    auto const spell = spell_of(1);
    auto const left = bench.happen({.kind = ProcEvent::Kind::cast, .spell = &spell});
    BOOST_TEST_REQUIRE(left.size() == 1U);
    BOOST_TEST(left[0].place == 2);
    auto const lands = bench.happen({.spell = &spell, .damage = 5});
    BOOST_TEST_REQUIRE(lands.size() == 1U);
    BOOST_TEST(lands[0].place == 1);
}

BOOST_AUTO_TEST_CASE(the_enchantment_of_a_weapon)
{
    BOOST_TEST(may_set_off_enchantments(swing));
    BOOST_TEST(may_set_off_enchantments({.absorbed = 100}));
    BOOST_TEST(!may_set_off_enchantments({.on = proc_on::miss}));
    auto ability = spell_of(2);
    BOOST_TEST(!may_set_off_enchantments({.spell = &ability, .damage = 5}));
    ability.equipped_item_class = 2;
    BOOST_TEST(may_set_off_enchantments({.spell = &ability, .damage = 5}));
    BOOST_TEST(!may_set_off_enchantments({.kind = ProcEvent::Kind::tick, .spell = &ability, .damage = 5}));
    ability.attributes_ex_d = 0x00800000;
    BOOST_TEST(!may_set_off_enchantments({.spell = &ability, .damage = 5}));
}
