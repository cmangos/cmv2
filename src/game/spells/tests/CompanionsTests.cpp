// SPDX-License-Identifier: MIT
// What comes with a spell: the text that says it, on rows written here.
#include "game/spells/Companions.h"

#include <boost/test/unit_test.hpp>

using namespace cm;
using spells::Companions;

namespace
{

gamedata::SpellData some(link::Expansion version)
{
    std::vector<gamedata::Spell> all;
    for (std::uint32_t const number : {1U, 2U, 3U, 11U, 12U})
    {
        gamedata::Spell one;
        one.id = number;
        if (number == 1 && version == link::Expansion::tbc)
            one.exclude_caster_aura_state = 17;
        if (number == 2 && version == link::Expansion::tbc)
            one.exclude_target_aura_state = 19;
        all.push_back(one);
    }
    gamedata::SpellData out;
    out.version = version;
    out.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    return out;
}

std::string with(Companions const& its, std::uint32_t spell)
{
    std::string out;
    for (auto const& one : its.of(spell))
        out += std::string{"<>="}.at(static_cast<std::size_t>(one.when)) + std::to_string(one.spell);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(companions)

BOOST_AUTO_TEST_CASE(what_comes_with_them)
{
    constexpr auto text = "# a remark\n"
                          "* after 11 12 with 1 9 # no spell has the number 9\n"
                          "tbc before 12 with 2\n"
                          "wotlk itself 11 9 with 2\n"
                          "wotlk mark 77 is 11 9 12\n";
    auto const in_tbc = Companions::make(some(link::Expansion::tbc), text);
    BOOST_TEST_REQUIRE(in_tbc.has_value(), in_tbc.error());
    BOOST_TEST(with(*in_tbc, 1) == ">11>12");
    BOOST_TEST(with(*in_tbc, 2) == "<12");
    BOOST_TEST(with(*in_tbc, 3).empty());
    BOOST_TEST(in_tbc->states_of(11) == 0x10000U);
    BOOST_TEST(in_tbc->states_of(12) == 0x50000U);
    BOOST_TEST(in_tbc->states() == 0x50000U);
    BOOST_TEST(in_tbc->meant_by(77).empty());
    auto const in_wotlk = Companions::make(some(link::Expansion::wotlk), text);
    BOOST_TEST_REQUIRE(in_wotlk.has_value(), in_wotlk.error());
    BOOST_TEST(with(*in_wotlk, 2) == "=11");
    BOOST_TEST(in_wotlk->states() == 0U);
    BOOST_TEST(in_wotlk->meant_by(77).size() == 2U);
}

BOOST_AUTO_TEST_CASE(a_mistake_is_told)
{
    for (auto const* const wrong : {"vanila after 1 with 2", "* behind 1 with 2", "* after 1 2", "* after with 2", "* after 1 with", "* after 1 with x", "* after 1 with 2 with 3", "* mark 1 with 2"})
    {
        auto const read = Companions::make(some(link::Expansion::tbc), std::string{"\n"} + wrong);
        BOOST_TEST(!read.has_value(), wrong);
        if (!read)
            BOOST_TEST(read.error().starts_with("line 2: "), read.error());
    }
}

BOOST_AUTO_TEST_SUITE_END()
