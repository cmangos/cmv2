// SPDX-License-Identifier: MIT
#include "game/spells/ClassMasks.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::link::Expansion;

BOOST_AUTO_TEST_CASE(which_spells_an_effect_changes)
{
    cm::gamedata::Spell spell;
    spell.id = 12519;
    spell.effect_item_type = {0, 0x20, 0};
    spell.effect_spell_class_mask_a = {1, 2, 3};
    spell.effect_spell_class_mask_c = {4, 5, 6};
    std::string_view const text = "# ours\ntbc 12519 0 4001000a0000 # its frost\n\nvanilla 12519 0 a0000\nvanilla,tbc 7 1 1\n";

    ClassMasks tbc{Expansion::tbc};
    BOOST_TEST((tbc.of(spell, 0) == ClassMask{}));
    BOOST_TEST(tbc.add(text).has_value());
    BOOST_TEST((tbc.of(spell, 0) == ClassMask{0x000a0000, 0x4001, 0}));
    BOOST_TEST((tbc.of(spell, 1) == ClassMask{0x20, 0, 0})); // the client's own
    ClassMasks vanilla{Expansion::classic};
    BOOST_TEST(vanilla.add(text).has_value());
    BOOST_TEST((vanilla.of(spell, 0) == ClassMask{0xa0000, 0, 0}));
    ClassMasks wotlk{Expansion::wotlk}; // it has them all
    BOOST_TEST(wotlk.add("* 12519 0 1").has_value());
    BOOST_TEST((wotlk.of(spell, 0) == ClassMask{1, 2, 3}));
    BOOST_TEST((wotlk.of(spell, 1) == ClassMask{}));
    BOOST_TEST((wotlk.of(spell, 2) == ClassMask{4, 5, 6}));
}

BOOST_AUTO_TEST_CASE(a_line_that_is_wrong_is_named)
{
    ClassMasks masks{Expansion::tbc};
    BOOST_TEST(masks.add("tbc 1 0 ff").has_value());
    for (std::string_view const wrong : {"tbc 1 3 ff", "tbc 1 0 0", "tbc 1 0", "tbc 1 0 xyz", "tbc 1 0 ff ff", "bc 1 0 ff", "tbc 1 0 1ffffffffffffffff"})
    {
        auto const done = masks.add("tbc 1 0 aa\n" + std::string{wrong});
        BOOST_TEST_REQUIRE(!done.has_value(), wrong);
        BOOST_TEST(done.error().starts_with("line 2: "));
    }
    cm::gamedata::Spell spell;
    spell.id = 1;
    BOOST_TEST((masks.of(spell, 0) == ClassMask{0xff, 0, 0})); // as before
    BOOST_TEST(!masks.add_from("there is no such file").has_value());
}

// Not as a modifier does: by the family of the aura, whoever has it, and with the spells that no modifier touches.
BOOST_AUTO_TEST_CASE(whether_an_aura_is_for_a_spell)
{
    cm::gamedata::Spell aura;
    aura.id = 7;
    aura.spell_class_set = 8;
    aura.effect_aura = {109, 112, 0};
    aura.effect_item_type = {0x2, 0, 0};
    aura.effect_spell_class_mask_a = {0x2, 0, 0};
    aura.effect_spell_class_mask_b = {0, 0, 0x10};
    cm::gamedata::Spell strike;
    strike.spell_class_set = 8;
    strike.spell_class_mask = {0x6, 0x100, 0x10};
    strike.attributes_ex_c = attribute_ex_c::no_modifiers;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ClassMasks masks{version};
        BOOST_TEST(masks.aims_at(aura, 0, strike));
        BOOST_TEST(masks.aims_at(aura, 1, strike) == (version == Expansion::wotlk));
        BOOST_TEST(!masks.aims_at(aura, 2, strike));
        BOOST_TEST(masks.add("vanilla,tbc 7 1 10000000000").has_value());
        BOOST_TEST(masks.aims_at(aura, 1, strike)); // the second word
        auto other = strike;
        other.spell_class_set = 9;
        BOOST_TEST(!masks.aims_at(aura, 0, other));
        other = strike;
        other.spell_class_mask = {0x4, 0, 0};
        BOOST_TEST(!masks.aims_at(aura, 0, other));
        auto nobody = aura;
        nobody.spell_class_set = 0;
        other = strike;
        other.spell_class_set = 0;
        BOOST_TEST(!masks.aims_at(nobody, 0, other));
    }
}
