// SPDX-License-Identifier: MIT
#include "SomeSpells.h"
#include "extract/manifest/Manifest.h"
#include "game/spells/ProcTable.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <string>
#include <vector>

using namespace cm::spells;
using namespace cm::spells::test;
using cm::gamedata::Spell;
using cm::link::Expansion;

namespace
{

cm::gamedata::SpellData with(std::vector<Spell> spells, Expansion version = Expansion::wotlk)
{
    auto data = some_data(version);
    data.client = cm::gamedata::Table<Spell>{std::move(spells)};
    return data;
}

Spell listening(std::uint32_t id, std::uint16_t type, std::uint32_t events, std::int32_t casts = 0)
{
    return made([&](Spell& spell) {
        spell.id = id;
        spell.effect_aura[0] = type;
        spell.proc_type_mask = events;
        spell.proc_chance = 100;
        spell.effect_trigger_spell[0] = casts;
    });
}

} // namespace

BOOST_AUTO_TEST_CASE(what_the_client_says_alone)
{
    auto on_enemy = made([](Spell& spell) { spell.id = 20; spell.effect[0] = 2; spell.implicit_target_a[0] = 6; });
    auto on_self = made([](Spell& spell) { spell.id = 21; spell.effect[0] = 6; spell.implicit_target_a[0] = 1; });
    auto on_friend = made([](Spell& spell) { spell.id = 22; spell.effect[0] = 10; spell.implicit_target_a[0] = 21; });
    auto more_swings = made([](Spell& spell) { spell.id = 23; spell.effect[0] = 19; spell.implicit_target_a[0] = 1; });
    auto vengeance = listening(1, 42, 0x14, 21);
    vengeance.attributes_ex_c = 0x00080000;
    vengeance.proc_chance = 40;
    vengeance.spell_class_set = 10;
    vengeance.effect_spell_class_mask_a = {1, 2, 3};
    auto charged = listening(6, 51, 0x8);
    charged.proc_charges = 5;
    auto fear = listening(7, 7, 0xa22a8);
    auto modifier = listening(8, 107, 0x10000);
    modifier.proc_charges = 1;
    auto beside = listening(9, 42, 0x4000, 21);
    beside.effect_aura[1] = 112;
    auto const data = with({vengeance, listening(2, 42, 0x4, 20), listening(3, 42, 0x4000, 22), listening(4, 42, 0x4, 999), listening(5, 4, 0x4), charged, fear,
                            modifier, beside, listening(10, 43, 0x8), listening(11, 42, 0x4, 23), listening(12, 42, 0, 21), listening(13, 13, 0x4), listening(14, 112, 0x4),
                            listening(15, 231, 0x4, 21), on_enemy, on_self, on_friend, more_swings});
    ProcTable const table{data, ClassMasks{Expansion::wotlk}, ProcNotes{Expansion::wotlk}};

    auto const first = table.of(1);
    BOOST_TEST_REQUIRE(first.size() == 1U);
    BOOST_TEST(first[0].aura->id == 1U);
    BOOST_TEST(first[0].cast == 21U);
    BOOST_TEST(first[0].events == 0x14U);
    BOOST_TEST(first[0].chance == 40'000U);
    BOOST_TEST(first[0].ppm == 0U);
    BOOST_TEST(first[0].rest_ms == 0U);
    BOOST_TEST((first[0].act == ProcAct::cast && first[0].to == ProcTo::self && first[0].of == ProcOf::nothing));
    BOOST_TEST((first[0].flags & ProcLine::instant) != 0);
    BOOST_TEST((first[0].bits == ClassMask{1, 2, 3} && first[0].family == 10));
    BOOST_TEST((table.of(2)[0].to == ProcTo::other && (table.of(2)[0].flags & ProcLine::instant) == 0));
    BOOST_TEST((table.of(3)[0].to == ProcTo::side));
    BOOST_TEST((table.of(6)[0].act == ProcAct::spend));
    BOOST_TEST((table.of(7)[0].act == ProcAct::breaks));
    BOOST_TEST(table.of(8).empty()); // the spell that used it spends it
    BOOST_TEST(table.of(9).size() == 1U);
    BOOST_TEST((table.of(10)[0].act == ProcAct::strike && table.of(10)[0].of == ProcOf::amount && table.of(10)[0].to == ProcTo::other));
    BOOST_TEST((table.of(11)[0].flags & ProcLine::extra_swings) != 0);
    BOOST_TEST(table.of(12).empty());
    BOOST_TEST(table.of(13).empty());
    BOOST_TEST((table.of(15)[0].of == ProcOf::amount));
    BOOST_TEST(table.of(999).empty());
    // A spell the client has not, an effect without a word, a rule of the program: nothing goes off, and they are named.
    BOOST_TEST(table.of(4).empty());
    BOOST_TEST(table.of(5).empty());
    BOOST_TEST((std::vector<std::uint32_t>{table.scripts().begin(), table.scripts().end()} == std::vector<std::uint32_t>{4, 5, 14}));
    BOOST_TEST(table.summary().noted == 0U);
    BOOST_TEST(table.told().find("only what the client says") != std::string::npos);
    BOOST_TEST(ProcTable{}.told().find("not there") != std::string::npos);
    BOOST_TEST(ProcTable{}.of(1).empty());
}

BOOST_AUTO_TEST_CASE(what_is_written_goes_over_the_client)
{
    auto const to_self = made([](Spell& spell) { spell.id = 21; spell.implicit_target_a[0] = 1; });
    auto two = listening(3, 42, 0x4, 21);
    two.effect_aura[1] = 42;
    two.effect_trigger_spell[1] = 21;
    auto const data = with({listening(1, 42, 0x4, 21), listening(2, 4, 0x14), two, listening(4, 42, 0x4, 21), listening(5, 4, 0x10), to_self}, Expansion::tbc);
    ProcNotes notes{Expansion::tbc};
    BOOST_TEST_REQUIRE(notes
                           .add("# what we know\n"
                                "tbc 1 0 ppm=2.5 chance=33.25 rest=3500 on=crit,block school=1c mech=840 events=ffc0 bits=3:4001000a0000 from=other shared=1 once=1\n"
                                "tbc,wotlk 2 0 cast=21 of=damage part=12 over=6 most=50 to=caster\n"
                                "vanilla 3 0 rest=1\n"
                                "* 3 1 rest=9 # the second one only\n"
                                "tbc 4 0 do=script\n"
                                "tbc 5 0 do=renew cast_bits=8:40000 to=self\n"
                                "tbc 77 0 rest=1\n"
                                "tbc enchant 21 ppm=1.6\n")
                           .has_value());
    // The second one, over the first, word by word.
    BOOST_TEST(notes.add("tbc 1 0 rest=10000 bits=3:123456789abcdef012345678\ntbc 3 1 rest=0").has_value());
    ProcTable const table{data, ClassMasks{Expansion::tbc}, notes};
    auto const& line = table.of(1)[0];
    BOOST_TEST(line.ppm == 2500U);
    BOOST_TEST(line.chance == 33'250U);
    BOOST_TEST(line.rest_ms == 10'000U);
    BOOST_TEST(line.on == (proc_on::crit | proc_on::block));
    BOOST_TEST(line.schools == 0x1c);
    BOOST_TEST(line.mechanics == 0x840U);
    BOOST_TEST(line.events == 0xffc0U);
    BOOST_TEST((line.family == 3 && line.bits == ClassMask{0x12345678, 0x9abcdef0, 0x12345678}));
    BOOST_TEST((line.from == ProcFrom::other));
    BOOST_TEST(line.flags == (ProcLine::shared | ProcLine::once));
    auto const& ours = table.of(2)[0];
    BOOST_TEST((ours.act == ProcAct::cast && ours.cast == 21U && ours.of == ProcOf::damage && ours.to == ProcTo::caster));
    BOOST_TEST((ours.part == 12 && ours.over == 6 && ours.most == 50));
    BOOST_TEST(table.of(3)[0].rest_ms == 0U);
    BOOST_TEST(table.of(3)[1].rest_ms == 0U);
    BOOST_TEST(table.of(3)[1].effect == 1);
    BOOST_TEST(table.of(4).empty());
    BOOST_TEST(table.scripts().size() == 1U);
    BOOST_TEST((table.of(5)[0].act == ProcAct::renew && table.renewed_by(table.of(5)[0]) == ProcNote::Bits{.family = 8, .mask = {0x40000, 0, 0}}));
    BOOST_TEST((table.renewed_by(line) == ProcNote::Bits{}));
    BOOST_TEST(table.summary().noted == 4U);
    BOOST_TEST(table.summary().unknown == 1U);
    BOOST_TEST(table.told().find("1 lines written") != std::string::npos);
    BOOST_TEST(notes.enchantment_ppm(21).value() == 1.6);
    BOOST_TEST(!notes.enchantment_ppm(1).has_value());
}

BOOST_AUTO_TEST_CASE(a_wrong_line_is_named_and_nothing_is_taken)
{
    ProcNotes notes{Expansion::tbc};
    BOOST_TEST(notes.add("tbc 1 0 rest=5").has_value());
    for (std::string_view const wrong :
         {"tbc 1", "tbc 1 0", "tbc 1 3 rest=1", "tbc x 0 rest=1", "bc 1 0 rest=1", "tbc 1 0 rest", "tbc 1 0 rest=", "tbc 1 0 rest=-1", "tbc 1 0 rest=1x", "tbc 1 0 rest=99999999999",
          "tbc 1 0 rset=1", "tbc 1 0 on=hit,", "tbc 1 0 on=hti", "tbc 1 0 on=", "tbc 1 0 bits=3", "tbc 1 0 bits=3:", "tbc 1 0 bits=0:0", "tbc 1 0 bits=300:1",
          "tbc 1 0 bits=3:1234567890123456789012345", "tbc 1 0 bits=3:12g", "tbc 1 0 ppm=1.2.3", "tbc 1 0 ppm=1e3", "tbc 1 0 ppm=.", "tbc 1 0 ppm=5000", "tbc 1 0 school=80",
          "tbc 1 0 over=0", "tbc 1 0 most=101", "tbc 1 0 once=2", "tbc 1 0 do=dance", "tbc 1 0 of=gold", "tbc 1 0 to=all", "tbc 1 0 do=renew", "tbc enchant 1 rest=5",
          "tbc enchant 1 ppm=1 rest=5", "tbc enchant 1", "wotlk 1 0 rset=1"})
    {
        auto const done = notes.add("tbc 1 0 rest=6\n" + std::string{wrong});
        BOOST_TEST_REQUIRE(!done.has_value(), wrong);
        BOOST_TEST(done.error().starts_with("line 2: "));
    }
    BOOST_TEST(notes.of(1, 0)->rest_ms.value() == 5U); // as before
    BOOST_TEST(notes.of(1, 1) == nullptr);
    BOOST_TEST(!notes.add_from("there is no such file").has_value());
}

BOOST_AUTO_TEST_CASE(those_that_come_with_the_server)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto const notes = ProcNotes::own(version);
        BOOST_TEST(notes.all().size() > 300U);
        BOOST_TEST(notes.enchantment_ppm(20007).value() == 1); // Crusader
        BOOST_TEST((notes.of(12848, 0)->of == ProcOf::damage && notes.of(12848, 0)->part == 20)); // Ignite
        if (version != Expansion::wotlk)
            continue;
        BOOST_TEST(notes.of(51130, 0)->ppm.value() == 5000U); // Killing Machine
        BOOST_TEST(!notes.of(51130, 0)->on.has_value());      // critical or not
        BOOST_TEST(notes.enchantment_ppm(53365).value() == 2);
        BOOST_TEST(notes.enchantment_ppm(28093).value() == 1);
    }
}

// Every aura of the real clients, when CM_REAL_CLIENT_DATA says where they are.
BOOST_AUTO_TEST_CASE(real_auras_that_listen)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            continue;
        auto client = cm::gamedata::ClientData::open(root, version);
        BOOST_TEST_REQUIRE(client.has_value());
        auto const data = cm::gamedata::SpellData::read(*client);
        BOOST_TEST_REQUIRE(data.has_value());
        ProcTable const table{*data, ClassMasks{version}, ProcNotes::own(version)};
        BOOST_TEST_MESSAGE(cm::link::to_string(version) << ": " << table.told());
        // Without our own lines it is made all the same, and says so.
        ProcTable const alone{*data, ClassMasks{version}, ProcNotes{version}};
        BOOST_TEST(alone.summary().noted == 0U);
        BOOST_TEST(alone.summary().scripts > table.summary().scripts);
        BOOST_TEST_MESSAGE("  alone: " << alone.told());
        BOOST_TEST(table.summary().unknown == 0U);
        BOOST_TEST(table.summary().spells > (version == Expansion::classic ? 900U : version == Expansion::tbc ? 1200U : 1900U));
        auto const wrath = table.of(12322); // Unbridled Wrath
        BOOST_TEST_REQUIRE(wrath.size() == 1U);
        BOOST_TEST((wrath[0].cast == 12964U && (wrath[0].flags & ProcLine::instant) == 0 && wrath[0].to == ProcTo::self));
        auto const vengeance = table.of(20049);
        BOOST_TEST_REQUIRE(vengeance.size() == 1U);
        BOOST_TEST(((vengeance[0].flags & ProcLine::instant) != 0) == (version != Expansion::classic)); // so says each client
        BOOST_TEST((vengeance[0].to == ProcTo::self));
        auto const shield = table.of(324); // Lightning Shield
        BOOST_TEST_REQUIRE(shield.size() == 1U);
        BOOST_TEST((shield[0].cast == 26364U && shield[0].to == ProcTo::other));
    }
}
