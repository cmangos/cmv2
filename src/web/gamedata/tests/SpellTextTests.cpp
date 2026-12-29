// SPDX-License-Identifier: MIT
// The texts here are ours, in the way the client writes them.
#include "web/gamedata/SpellText.h"

#include <boost/test/unit_test.hpp>

#include <string>

using namespace cm::web;

namespace
{

SpellNumbers numbers()
{
    SpellNumbers out;
    out.effects[0] = {.min = 31, .max = 45, .radius = 8.5, .targets = 3, .misc = 5, .per_combo = 1.5};
    out.effects[1] = {.min = 2, .max = 2, .period_ms = 2000, .chain_amplitude = 0.7};
    out.effects[2] = {.min = -50, .max = -50};
    out.duration_ms = 8000;
    out.range = 35;
    out.charges = 4;
    out.chance = 20;
    out.stack = 5;
    out.max_targets = 10;
    out.max_target_level = 60;
    return out;
}

std::string text(std::string const& given)
{
    return spell_text(given, numbers(), [](std::uint32_t id) -> std::optional<SpellNumbers> {
        if (id != 77)
            return std::nullopt;
        SpellNumbers out;
        out.effects[0] = {.min = 1200, .max = 1200};
        out.duration_ms = 90'000;
        return out;
    });
}

} // namespace

BOOST_AUTO_TEST_SUITE(spell_texts)

BOOST_AUTO_TEST_CASE(its_numbers_take_their_place)
{
    BOOST_TEST(text("Burns for $s1 damage, then $o2 over $d.") == "Burns for 31 to 45 damage, then 8 over 8 sec.");
    BOOST_TEST(text("$m1 $M1 $t2 $a1 $x1 $q1 $b1 $f2 $r $n $h $u $i $v") == "31 45 2 8.5 3 5 1.5 0.7 35 4 20 5 10 60");
    BOOST_TEST(text("Slower by $s3%.") == "Slower by 50%."); // never "-50%"
    BOOST_TEST(text("$S1 $D") == "31 to 45 8 sec");
    BOOST_TEST(text("nothing to say") == "nothing to say");
    BOOST_TEST(text("").empty());
}

BOOST_AUTO_TEST_CASE(those_of_another_spell)
{
    BOOST_TEST(text("$77s1 for $77d") == "1200 for 1.5 min");
    BOOST_TEST(text("$/10;77s1, $/1000;s2, $*3;s2") == "120, 0, 6");
    BOOST_TEST(text("$78s1 and on") == "0 and on"); // one that is not there
}

BOOST_AUTO_TEST_CASE(sums)
{
    BOOST_TEST(text("${$m1+2*3}") == "37");
    BOOST_TEST(text("${($m1+$M1)/2}.1 on") == "38 on");
    BOOST_TEST(text("${$m2/8}.2") == "0.25");
    BOOST_TEST(text("${-$m2}") == "2");
    BOOST_TEST(text("${$77s1/$d}") == "150");
    // What depends on who casts it stays written out.
    BOOST_TEST(text("${($m1+0.02*$AP)*4} damage") == "(31+0.02*AP)*4 damage");
    BOOST_TEST(text("${$m1*$<mult>}") == "31*mult");
    for (auto const* wrong : {"${$m1+}", "${(1}", "${1/0}", "${1 2}", "${}"})
        BOOST_TEST(!text(wrong).contains("inf"), wrong);
}

BOOST_AUTO_TEST_CASE(words_that_agree)
{
    BOOST_TEST(text("$n $lcharge:charges;") == "4 charges");
    BOOST_TEST(text("${1} $lcharge:charges;, $ghis:her; own") == "1 charge, his own");
    BOOST_TEST(text("$?s12[with][without] it") == "without it");
    BOOST_TEST(text("$?(s1|a2)[a]?s3[b][for $s2]!") == "for 2!");
    BOOST_TEST(text("$?s12[only with]!") == "only with!");
}

BOOST_AUTO_TEST_CASE(its_colors_are_left_out)
{
    BOOST_TEST(text("|cFFFFFFFFBold|r and|nbelow\r\n|TInterface\\Icons\\X:16|tpicture | alone") == "Bold and\nbelow\npicture | alone");
}

BOOST_AUTO_TEST_CASE(in_the_language_of_the_text)
{
    BOOST_TEST(spell_text("$s1 en $d", numbers(), {}, spell_words("frFR")) == "31 à 45 en 8 s");
    BOOST_TEST(spell_text("$d", {.effects = {}, .duration_ms = -1}, {}, spell_words("enUS")) == "until cancelled");
}

// Whatever is in the file: neither a crash, nor an answer without end.
BOOST_AUTO_TEST_CASE(any_text)
{
    for (auto const* odd : {"$", "$$", "${", "$?", "$?s1[", "$/", "$/10", "$/0;s1", "$/x;s1", "$9999999999999s1", "$<", "$l:;", "$l", "|", "|c", "|T", "$s9", "$z",
             "${$}", "${$<}", "$?[$?[$?[", "$*;s1", "100$"})
        BOOST_TEST(text(odd).size() < 64U, odd);
    std::string deep;
    std::string many;
    for (int i = 0; i < 20'000; ++i)
    {
        deep += "$?a[";
        many += "$77s1 ";
    }
    BOOST_TEST(text(deep).size() < 100'000U);
    BOOST_TEST(text("${" + std::string(50'000, '(') + "}").size() < 100'000U);
    // Well closed, and deeper than any stack.
    std::string nested;
    for (int i = 0; i < 200'000; ++i)
        nested += "$?a[";
    BOOST_TEST(text(nested + "x" + std::string(200'000, ']')).size() < 20'000U);
    BOOST_TEST(text("${" + std::string(200'000, '(') + "1" + std::string(200'000, ')') + "}").size() < 500'000U);
    BOOST_TEST(text(many).size() < 20'000U);
}

BOOST_AUTO_TEST_SUITE_END()
