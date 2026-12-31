// SPDX-License-Identifier: MIT
// Which auras go together. First on spells made here, with their real numbers; then on every pair that was seen on the network, when CM_REAL_PAIRS
// says in what file and CM_REAL_CLIENT_DATA where the clients' tables are.
#include "extract/manifest/Manifest.h"
#include "game/spells/Attributes.h"
#include "game/spells/Formulas.h"
#include "game/spells/Stacking.h"
#include "game/spells/tests/SomeSpells.h"
#include "game/talents/Tree.h"

#include <cm/paths/Paths.h>

#include <boost/test/data/test_case.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <ostream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace cm::spells;
using cm::gamedata::Spell;
using cm::gamedata::SpellData;
using cm::link::Expansion;
using Coming = Weighing::Coming;

namespace cm::link
{
static std::ostream& boost_test_print_type(std::ostream& to, Expansion version)
{
    return to << to_string(version);
}
} // namespace cm::link

namespace
{

constexpr std::array each_version{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::array older_versions{Expansion::classic, Expansion::tbc};

constexpr std::uint8_t raid = 65;  // an aura of an area, for a raid
constexpr std::uint8_t group = 35; // for a group
constexpr std::uint64_t ann = 1;
constexpr std::uint64_t bob = 2;

struct Effect
{
    std::uint16_t aura = 0;
    std::int32_t misc = 0;
    std::uint8_t effect = 6;
};
Spell aura(std::uint32_t id, std::vector<Effect> const& effects, void (*with)(Spell&) = [](Spell&) {})
{
    Spell spell;
    spell.id = id;
    for (std::size_t i = 0; i < effects.size(); ++i)
    {
        spell.effect.at(i) = effects[i].effect;
        spell.effect_aura.at(i) = effects[i].aura;
        spell.effect_misc_value.at(i) = effects[i].misc;
    }
    with(spell);
    return spell;
}

// Someone, and what comes on it.
class Someone
{
public:
    Someone(Expansion version, std::vector<Spell> spells, std::string_view text, std::vector<std::pair<std::uint32_t, std::uint32_t>> const& ranks = {},
        std::vector<std::array<std::uint32_t, 9>> const& talents = {})
        : m_stacking{made(version, std::move(spells), text, ranks, talents)}
    {
    }

    Coming put(std::uint32_t spell, std::uint64_t caster, std::array<std::int32_t, 3> amounts = {1, 1, 1})
    {
        Laid laid{.is = m_stacking.find(spell), .caster = caster, .amounts = amounts, .slot = free_slot()};
        auto const out = m_weighing.put(m_stacking, m_there, laid);
        if (out == Coming::refused)
            return out;
        if (auto const at = m_weighing.instead_of(); at != Weighing::none)
        {
            laid.slot = m_there[at].slot;
            laid.caster = m_there[at].caster;
        }
        std::vector<Laid> left;
        for (std::size_t i = 0; i < m_there.size(); ++i)
            if (!m_weighing.leaves(i) && i != m_weighing.instead_of())
                left.push_back(m_there[i]);
        left.push_back(laid);
        std::map<std::uint16_t, std::uint8_t> acting{{laid.slot, m_weighing.acting_of_the_coming()}};
        for (std::size_t i = 0; i < m_there.size(); ++i)
            if (!m_weighing.leaves(i))
                acting[m_there[i].slot] = m_weighing.acting(i);
        m_there = std::move(left);
        look();
        for (std::size_t i = 0; i < m_there.size(); ++i) // the answer, and what is seen afterwards
            BOOST_TEST(int{m_acting[i]} == int{acting.at(m_there[i].slot)});
        return out;
    }
    void leave(std::uint32_t spell, std::uint64_t caster)
    {
        std::erase_if(m_there, [&](Laid const& it) { return it.is->id == spell && it.caster == caster; });
        look();
    }
    // Its effects that act, a bit each; -1: it is not there.
    [[nodiscard]] int acting(std::uint32_t spell, std::uint64_t caster) const
    {
        for (std::size_t i = 0; i < m_there.size(); ++i)
            if (m_there[i].is->id == spell && m_there[i].caster == caster)
                return m_acting[i];
        return -1;
    }
    bool keeps_two(std::uint32_t spell) // of two casters
    {
        BOOST_TEST((put(spell, ann) == Coming::enters));
        BOOST_TEST((put(spell, bob) == Coming::enters));
        return acting(spell, ann) >= 0 && acting(spell, bob) >= 0;
    }
    [[nodiscard]] std::size_t size() const { return m_there.size(); }

private:
    static Stacking made(Expansion version, std::vector<Spell> spells, std::string_view text, std::vector<std::pair<std::uint32_t, std::uint32_t>> const& ranks,
        std::vector<std::array<std::uint32_t, 9>> const& talents)
    {
        SpellData data;
        data.version = version;
        data.client = cm::gamedata::Table<Spell>{std::move(spells)};
        std::vector<cm::gamedata::SkillLineAbility> rows;
        for (auto const& [spell, next] : ranks)
            rows.push_back({.id = static_cast<std::uint32_t>(rows.size() + 1), .spell = spell, .next_rank = next});
        data.abilities = cm::gamedata::Table<cm::gamedata::SkillLineAbility>{std::move(rows)};
        data.index();
        auto out = Stacking::make(data, talents, text);
        BOOST_TEST_REQUIRE(out.has_value(), (out ? "" : out.error()));
        return std::move(*out);
    }
    [[nodiscard]] std::uint16_t free_slot() const
    {
        std::uint16_t slot = 0;
        while (std::ranges::contains(m_there, slot, &Laid::slot))
            ++slot;
        return slot;
    }
    void look()
    {
        m_weighing.look(m_stacking, m_there);
        m_acting.clear();
        for (std::size_t i = 0; i < m_there.size(); ++i)
            m_acting.push_back(m_weighing.acting(i));
    }

    Stacking m_stacking;
    Weighing m_weighing;
    std::vector<Laid> m_there;
    std::vector<std::uint8_t> m_acting;
};

// Strength of earth, a totem's; a horn of winter; a scroll; and a thunder clap, a frost fever, infected wounds.
std::vector<Spell> stats_and_slows()
{
    return {aura(8076, {{29, 0, raid}, {29, 1, raid}, {52, 0, raid}}, [](Spell& s) { s.attributes = attribute::passive; }), aura(57330, {{29, 0}, {29, 1}}),
        aura(8118, {{29, 0}}), aura(6343, {{0, 0, 2}, {138, 0}}), aura(55095, {{3, 0}, {138, 0}}), aura(58181, {{33, 0}, {138, 0}}), aura(1000, {{33, 0}})};
}
constexpr std::string_view stats_and_slows_text = "* group strength 8076:0 57330:0 8118:0\n* group agility 8076:1 57330:1\n* group attack_slow 6343:1 55095:1 58181:1\n";

} // namespace

// 3.3.5a, effect by effect.

BOOST_AUTO_TEST_CASE(of_a_group_only_the_strongest_effect_acts)
{
    Someone one{Expansion::wotlk, stats_and_slows(), stats_and_slows_text};
    BOOST_TEST((one.put(8076, ann, {155, 155, 0}) == Coming::enters));
    BOOST_TEST(one.acting(8076, ann) == 0b111);
    BOOST_TEST((one.put(57330, bob, {200, 150, 0}) == Coming::enters)); // stronger by the one, weaker by the other
    BOOST_TEST(one.acting(8076, ann) == 0b110);
    BOOST_TEST(one.acting(57330, bob) == 0b01);
    BOOST_TEST((one.put(1000, bob) == Coming::enters)); // of no group
    BOOST_TEST(one.acting(1000, bob) == 1);
}

BOOST_AUTO_TEST_CASE(an_aura_of_an_area_is_put_out_and_acts_again)
{
    Someone one{Expansion::wotlk, stats_and_slows(), stats_and_slows_text};
    one.put(8076, ann, {86, 86, 0});
    one.put(57330, bob, {155, 155, 0});
    BOOST_TEST(one.acting(8076, ann) == 0b100); // there, for what is of no group
    one.leave(57330, bob);
    BOOST_TEST(one.acting(8076, ann) == 0b111);
}

BOOST_AUTO_TEST_CASE(one_that_was_cast_leaves_once_all_its_effects_are_beaten)
{
    Someone one{Expansion::wotlk, stats_and_slows(), stats_and_slows_text};
    one.put(55095, ann, {100, -14, 0});                                      // hurts too
    BOOST_TEST((one.put(58181, bob, {-50, -20, 0}) == Coming::enters));      // slows the walk too
    BOOST_TEST(one.acting(55095, ann) == 0b01);
    BOOST_TEST(one.acting(58181, bob) == 0b11);
    one.leave(58181, bob);
    BOOST_TEST(one.acting(55095, ann) == 0b11);
    one.put(6343, bob, {0, -15, 0});
    BOOST_TEST(one.acting(6343, bob) == 0b10);
    BOOST_TEST((one.put(58181, ann, {-50, -20, 0}) == Coming::enters)); // nothing else is left of the clap
    BOOST_TEST(one.acting(6343, bob) == -1);
    BOOST_TEST(one.acting(55095, ann) == 0b01);
}

BOOST_AUTO_TEST_CASE(too_weak_it_is_refused)
{
    Someone one{Expansion::wotlk, stats_and_slows(), stats_and_slows_text};
    one.put(57330, bob, {155, 155, 0});
    BOOST_TEST((one.put(8118, ann, {30, 0, 0}) == Coming::refused));
    one.leave(57330, bob);
    one.put(8076, bob, {86, 86, 0}); // under one of an area too
    BOOST_TEST((one.put(8118, ann, {30, 0, 0}) == Coming::refused));
    BOOST_TEST((one.put(8118, ann, {87, 0, 0}) == Coming::enters));
    BOOST_TEST(one.acting(8076, bob) == 0b110);
    BOOST_TEST(one.size() == 2U);
}

BOOST_AUTO_TEST_CASE(of_two_equal_areas_the_lowest_slot_acts)
{
    // Heroic presence, of two draenei. It is passive, and its casters have it for all their group.
    Someone one{Expansion::wotlk, {aura(6562, {{54, 0, group}, {55, 0, group}}, [](Spell& s) { s.attributes = attribute::passive; }), aura(1000, {{33, 0}})}, ""};
    one.put(1000, ann);     // slot 0
    one.put(6562, ann);     // slot 1
    one.leave(1000, ann);
    BOOST_TEST((one.put(6562, bob) == Coming::enters)); // slot 0: the last come has the lowest
    BOOST_TEST(one.acting(6562, ann) == 0);
    BOOST_TEST(one.acting(6562, bob) == 0b11);
    BOOST_TEST((one.put(6562, 3) == Coming::enters)); // slot 2
    BOOST_TEST(one.acting(6562, 3) == 0);
    BOOST_TEST(one.size() == 3U);
    one.leave(6562, bob);
    BOOST_TEST(one.acting(6562, ann) == 0b11);
    BOOST_TEST(one.acting(6562, 3) == 0);
}

BOOST_AUTO_TEST_CASE(of_two_equal_that_were_cast_the_last_acts)
{
    Someone one{Expansion::wotlk, {aura(47486, {{118, 127}}), aura(49050, {{118, 127}}), aura(57975, {{3, 0}, {118, 127}})},
        "wotlk group healing_cut 47486:0 49050:0 57975:1"};
    one.put(57975, ann, {100, -50, 0}); // a poison, that hurts too
    one.put(47486, ann, {-50, 0, 0});
    BOOST_TEST(one.acting(57975, ann) == 0b01);
    BOOST_TEST((one.put(49050, bob, {-50, 0, 0}) == Coming::enters));
    BOOST_TEST(one.acting(47486, ann) == -1);
    BOOST_TEST(one.acting(49050, bob) == 1);
    BOOST_TEST((one.put(47486, ann, {-50, 0, 0}) == Coming::enters)); // and the other way
    BOOST_TEST(one.size() == 2U);
}

// Before it, whole.

BOOST_DATA_TEST_CASE(an_aura_acts_whole_or_not_at_all, older_versions, version)
{
    Someone one{version, {aura(465, {{22, 1, group}}), aura(643, {{22, 1, group}, {99, 0, group}}), aura(12294, {{118, 127}}), aura(13218, {{3, 0}, {118, 127}})},
        "* group healing_cut 12294:0 13218:1", {{465, 643}}};
    one.put(465, ann, {55, 0, 0});
    BOOST_TEST((one.put(643, bob, {160, 5, 0}) == Coming::enters)); // two paladins' devotion
    BOOST_TEST(one.acting(465, ann) == 0);
    BOOST_TEST(one.acting(643, bob) == 0b11);
    one.leave(643, bob);
    BOOST_TEST(one.acting(465, ann) == 1);

    BOOST_TEST((one.put(13218, ann, {20, -10, 0}) == Coming::enters));
    BOOST_TEST((one.put(12294, bob, {-50, 0, 0}) == Coming::enters)); // the wound goes, whatever else it does
    BOOST_TEST(one.acting(13218, ann) == -1);
    BOOST_TEST((one.put(13218, ann, {20, -10, 0}) == Coming::refused));
}

// In all versions: lines, families, one spell.

BOOST_DATA_TEST_CASE(of_a_line_the_stronger_takes_the_place, each_version, version)
{
    auto const fortitude = [](std::uint32_t id) { return aura(id, {{29, 2}}); };
    Someone one{version, {fortitude(1243), fortitude(1244), fortitude(21562), fortitude(8099)}, "* line 1243 21562", {{1243, 1244}}};
    BOOST_TEST((one.put(1243, ann, {3, 0, 0}) == Coming::enters));
    BOOST_TEST((one.put(1244, bob, {8, 0, 0}) == Coming::enters));
    BOOST_TEST(one.size() == 1U);
    BOOST_TEST((one.put(1243, ann, {3, 0, 0}) == Coming::refused));
    BOOST_TEST((one.put(1243, bob, {3, 0, 0}) == Coming::refused)); // one's own too
    BOOST_TEST((one.put(21562, ann, {8, 0, 0}) == Coming::enters)); // for a group: equal, the last come
    BOOST_TEST(one.acting(21562, ann) == 1);
    BOOST_TEST(one.size() == 1U);
    BOOST_TEST((one.put(1244, bob, {9, 0, 0}) == Coming::enters)); // better by a talent, not by its rank
    BOOST_TEST((one.put(8099, bob, {3, 0, 0}) == Coming::enters)); // of no line, and nothing says more
    BOOST_TEST(one.size() == 2U);
}

BOOST_DATA_TEST_CASE(a_smaller_rank_that_is_as_strong_takes_the_place, each_version, version)
{
    // A mortal strike of a small rank: it cuts as much.
    Someone one{version, {aura(12294, {{118, 127}}), aura(21551, {{118, 127}})}, "", {}, {{12294, 21551}}};
    one.put(21551, ann, {-50, 0, 0});
    BOOST_TEST((one.put(12294, bob, {-50, 0, 0}) == Coming::enters));
    BOOST_TEST(one.acting(21551, ann) == -1);
}

BOOST_AUTO_TEST_CASE(what_only_shares_bits_goes_together)
{
    // Frost fever and blood plague of one death knight, both hurt in time; an arcane shot's neighbour. No line, no family: they stay.
    Someone one{Expansion::wotlk, {aura(55095, {{3, 0}, {138, 0}}), aura(55078, {{3, 0}, {4, 0}})}, ""};
    one.put(55095, ann);
    one.put(55078, ann);
    BOOST_TEST(one.size() == 2U);
}

BOOST_DATA_TEST_CASE(families_of_one_caster_and_of_all, each_version, version)
{
    Someone one{version, {aura(20217, {{137, -1}}), aura(19740, {{99, 0}}), aura(168, {{22, 1}}), aura(6117, {{22, 126}}), aura(1000, {{29, 0}})},
        "* family blessing caster 20217 19740\n* family armour target 168 6117"};
    one.put(20217, ann);
    BOOST_TEST((one.put(19740, bob) == Coming::enters)); // two paladins: both
    BOOST_TEST(one.size() == 2U);
    BOOST_TEST((one.put(19740, ann) == Coming::enters)); // the same line as bob's, equal: his leaves too, with her own kings
    BOOST_TEST(one.size() == 1U);
    one.put(168, ann);
    one.put(6117, bob);
    BOOST_TEST(one.acting(168, ann) == -1);
    BOOST_TEST(one.size() == 2U);
}

BOOST_DATA_TEST_CASE(forms_and_mounts_are_known_without_the_text, each_version, version)
{
    Someone one{version, {aura(768, {{36, 1}}), aura(5487, {{36, 5}}), aura(458, {{78, 1}}), aura(470, {{78, 2}})}, ""};
    one.put(768, ann);
    one.put(5487, ann);
    one.put(458, ann);
    one.put(470, bob);
    BOOST_TEST(one.size() == 2U);
    BOOST_TEST(one.acting(5487, ann) == 1);
    BOOST_TEST(one.acting(470, bob) == 1);
}

BOOST_DATA_TEST_CASE(a_flask_is_of_both_families, each_version, version)
{
    Someone one{version, {aura(28490, {{29, 0}}), aura(28514, {{22, 1}}), aura(28518, {{34, 0}})},
        "* family battle target 28490 28518\n* family guardian target 28514 28518"};
    one.put(28490, ann);
    one.put(28514, ann);
    BOOST_TEST(one.size() == 2U);
    one.put(28518, ann);
    BOOST_TEST(one.size() == 1U);
    one.put(28490, ann);
    BOOST_TEST(one.size() == 1U);
}

BOOST_DATA_TEST_CASE(the_same_spell_of_another, each_version, version)
{
    Someone one{version,
        {aura(348, {{3, 0}}), aura(774, {{8, 0}}), aura(1022, {{39, 1}}), aura(853, {{12, 0}}), aura(7386, {{101, 1}}, [](Spell& s) { s.cumulative_aura = 5; }),
            aura(2818, {{142, 0}},
                [](Spell& s) {
                    s.cumulative_aura = 5;
                    s.attributes_ex_c = 0x80;
                }),
            aura(15407, {{33, 0}}, [](Spell& s) { s.attributes_ex = attribute_ex::channelled; }), aura(53651, {{4, 0}})},
        "* own 53651"};
    BOOST_TEST(one.keeps_two(348)); // hurts in time
    BOOST_TEST(one.keeps_two(774) == (version != Expansion::classic)); // heals in time
    BOOST_TEST(!one.keeps_two(1022));
    BOOST_TEST(one.keeps_two(853));
    BOOST_TEST(one.keeps_two(15407));
    BOOST_TEST(one.keeps_two(53651)); // the text says so
    BOOST_TEST(one.keeps_two(2818));  // the client says so
    BOOST_TEST((one.put(2818, ann) == Coming::joins_a_pile)); // its own pile

    BOOST_TEST((one.put(7386, ann, {-450, 0, 0}) == Coming::enters));
    BOOST_TEST((one.put(7386, bob, {-450, 0, 0}) == Coming::joins_a_pile));
    BOOST_TEST(one.acting(7386, ann) == 1); // the first keeps it
    BOOST_TEST(one.acting(7386, bob) == -1);
    BOOST_TEST((one.put(348, ann) == Coming::begins_again));
}

BOOST_DATA_TEST_CASE(passives_have_no_rival, each_version, version)
{
    auto const passive = [](Spell& s) { s.attributes = attribute::passive; };
    Someone one{version, {aura(1, {{29, 0}}, passive), aura(2, {{29, 0}}, passive), aura(3, {{29, 0}})}, "* line 1 2 3\n* family f target 1 2 3\n* group g 1:0 2:0 3:0"};
    one.put(1, ann, {5, 0, 0});
    one.put(2, ann, {9, 0, 0});
    one.put(3, ann, {7, 0, 0});
    BOOST_TEST(one.size() == 3U);
    BOOST_TEST(one.acting(1, ann) == 1);
    BOOST_TEST(one.acting(3, ann) == 1);
}

BOOST_AUTO_TEST_CASE(areas_that_do_not_hide_each_other)
{
    Someone one{Expansion::wotlk, {aura(63510, {{234, 9, raid}}), aura(8178, {{96, 0, group}}), aura(35696, {{13, 126, 143}})}, ""};
    for (std::uint32_t const spell : {63510U, 8178U, 35696U}) // shorter interruptions; a grounding totem; what a pet gives its owner
    {
        one.put(spell, ann);
        one.put(spell, bob);
        BOOST_TEST(one.acting(spell, ann) == 1);
        BOOST_TEST(one.acting(spell, bob) == 1);
    }
}

BOOST_AUTO_TEST_CASE(what_is_not_known_stays)
{
    SpellData data;
    data.version = Expansion::wotlk;
    data.client = cm::gamedata::Table<Spell>{{aura(1, {{29, 0}}), aura(2, {})}};
    data.index();
    auto const stacking = Stacking::make(data, {}, "* family f target 1 999");
    BOOST_TEST_REQUIRE(stacking.has_value());
    BOOST_TEST(stacking->passed_over() == 1U);
    BOOST_TEST(stacking->find(2) == nullptr); // no aura
    std::vector<Laid> const there{{}, {.is = stacking->find(1), .caster = ann, .amounts = {1, 0, 0}, .slot = 0}};
    Weighing weighing;
    BOOST_TEST((weighing.put(*stacking, there, {}) == Coming::enters));
    BOOST_TEST(!weighing.leaves(0));
    BOOST_TEST(!weighing.leaves(1));
    BOOST_TEST(int{weighing.acting(0)} == 0b111);
}

BOOST_AUTO_TEST_CASE(a_line_of_the_text_that_is_wrong_is_named)
{
    SpellData data;
    data.version = Expansion::tbc;
    data.client = cm::gamedata::Table<Spell>{{aura(1, {{29, 0}, {29, 1}}), aura(2, {{29, 0}})}};
    data.index();
    for (std::string_view const wrong : {"bc line 1 2", "* rank 1 2", "*", "* family f 1 2", "* family", "* family f all 1", "* line", "* line one", "* line -1", "* group g 1",
             "* group g 1:3", "* group g 1:", "* group g :0", "* own 1x", "* group h 1:0", "wotlk line x", "* family a caster 1"})
    {
        auto const made = Stacking::make(data, {}, "# ours\n* group g 1:0\n* family a target 1\n" + std::string{wrong});
        BOOST_TEST_REQUIRE(!made.has_value(), wrong);
        BOOST_TEST(made.error().starts_with("line 4: "), made.error());
    }
    BOOST_TEST(!Stacking::make(data, {}, "* group g 1:0\n* group h 1:1").has_value()); // whole, of two groups
    data.version = Expansion::wotlk;
    BOOST_TEST(Stacking::make(data, {}, "* group g 1:0\n* group h 1:1").has_value());
    std::string many;
    for (int i = 0; i < 63; ++i)
        many += std::format("* family f{} target 1\n", i);
    BOOST_TEST(!Stacking::make(data, {}, many).has_value());
}

// The table that comes with the server.

namespace
{

struct Pair
{
    std::uint32_t one;
    std::size_t effect;
    std::uint32_t other;
    std::size_t its;
};
Stacking of_ours(Expansion version, std::vector<Pair> const& pairs) // spells that do everything
{
    std::map<std::uint32_t, Spell> spells;
    for (auto const& pair : pairs)
        for (auto const id : {pair.one, pair.other})
            spells.emplace(id, aura(id, {{29, 0}, {99, 0}, {22, 1}}));
    SpellData data;
    data.version = version;
    std::vector<Spell> rows;
    for (auto const& [id, spell] : spells)
        rows.push_back(spell);
    data.client = cm::gamedata::Table<Spell>{std::move(rows)};
    data.index();
    auto out = Stacking::make(data, {}, exclusive_auras());
    BOOST_TEST_REQUIRE(out.has_value(), (out ? "" : out.error()));
    return std::move(*out);
}

} // namespace

BOOST_AUTO_TEST_CASE(the_groups_of_our_table)
{
    std::vector<Pair> const together{
        {8162, 0, 57330, 0},   // strength: a totem, a horn of winter
        {8162, 1, 57330, 1},   // agility
        {8118, 0, 57330, 0},   // a scroll of strength
        {48932, 0, 47436, 0},  // attack power: a blessing of might, a battle shout
        {53138, 0, 19506, 1},  // a part of it: an abomination's might, a trueshot aura
        {53138, 0, 30809, 1},  // an unleashed rage
        {58655, 0, 57662, 0},  // the power of spells: a flametongue totem, a totem of wrath
        {58655, 0, 48090, 0},  // a demonic pact
        {63531, 1, 75447, 0},  // damage: a sanctified retribution, a ferocious inspiration
        {31583, 1, 75447, 0},  // an arcane empowerment
        {24932, 0, 29801, 0},  // critical hits: a leader of the pack, a rampage
        {24907, 0, 51470, 0},  // of spells: a moonkin, an elemental oath
        {8515, 0, 55610, 0},   // haste: a windfury totem, icy talons
        {43002, 0, 57567, 0},  // intellect: arcane brilliance, a felhunter
        {48074, 0, 57567, 1},  // spirit
        {48936, 0, 5677, 0},   // mana that comes back: a blessing of wisdom, a mana spring totem
        {34123, 0, 63514, 1},  // healing taken: a tree of life, a devotion aura
        {47440, 0, 47982, 0},  // health: a commanding shout, a blood pact
        {1243, 0, 8099, 0},    // stamina: a word of fortitude, a scroll
        {15359, 0, 16237, 0},  // less physical damage: inspiration, ancestral fortitude
        {30070, 0, 58684, 0},  // more of it: blood frenzy, savage combat
        {47865, 1, 60433, 0},  // more damage of spells: a curse of the elements, earth and moon
        {48566, 1, 46857, 0},  // more bleeding: a mangle, a trauma
        {12579, 0, 17800, 0},  // more critical spells: a winter's chill, a shadow mastery
        {54499, 0, 30708, 0},  // more critical hits: a heart of the crusader, a totem of wrath
        {47486, 0, 49050, 1},  // less healing: a mortal strike, an aimed shot
        {47502, 1, 55095, 1},  // slower blows: a thunder clap, a frost fever
        {58181, 1, 68055, 1},  // infected wounds, judgements of the just
        {48468, 1, 3043, 0},   // fewer hits: an insect swarm, a scorpid sting
        {58567, 0, 8647, 0},   // armour, much of it: a sunder, an expose
        {770, 0, 16857, 0},    // a little of it: a faerie fire, a feral one
        {47437, 0, 48560, 0},  // less attack power: a demoralizing shout, a roar
        {47437, 0, 26017, 0},  // a vindication
    };
    auto const ours = of_ours(Expansion::wotlk, together);
    for (auto const& pair : together)
    {
        auto const its_group = ours.find(pair.one)->groups.at(pair.effect);
        BOOST_TEST((its_group != 0 && its_group == ours.find(pair.other)->groups.at(pair.its)), std::format("{} and {}", pair.one, pair.other));
    }
    // A faerie fire adds to a sunder armour, agility to strength.
    BOOST_TEST(ours.find(770)->groups.at(0) != ours.find(58567)->groups.at(0));
    BOOST_TEST(ours.find(57330)->groups.at(0) != ours.find(57330)->groups.at(1));
}

BOOST_DATA_TEST_CASE(the_families_of_our_table, each_version, version)
{
    std::vector<Pair> const pairs{{20164, 0, 20165, 0}, {19740, 0, 20217, 0}, {465, 0, 7294, 0}, {980, 0, 702, 0}, {1978, 0, 3034, 0}, {13163, 0, 13165, 0}, {1494, 0, 2383, 0}};
    std::vector<Pair> const in_all{{168, 0, 6117, 0}, {324, 0, 8134, 0}, {433, 0, 1127, 0}, {430, 0, 1133, 0}, {19705, 0, 19706, 0}};
    auto const ours = of_ours(version, pairs);
    for (auto const& pair : pairs)
        BOOST_TEST((ours.find(pair.one)->one_of_caster & ours.find(pair.other)->one_of_caster) != 0U, std::format("{} and {}", pair.one, pair.other));
    auto const others = of_ours(version, in_all);
    for (auto const& pair : in_all)
        BOOST_TEST((others.find(pair.one)->one_on_target & others.find(pair.other)->one_on_target) != 0U, std::format("{} and {}", pair.one, pair.other));
    BOOST_TEST((others.find(433)->one_on_target & others.find(430)->one_on_target) == 0U); // one eats and drinks
}

BOOST_DATA_TEST_CASE(ranks_that_only_their_name_ties, each_version, version)
{
    auto const renew = [](std::uint32_t id) {
        return aura(id, {{8, 0}}, [](Spell& s) {
            s.name = "Renew";
            s.rank = "Rank";
            s.spell_class_set = 6;
        });
    };
    auto sleeps = renew(3); // of the same name, but it does something else first
    sleeps.effect_aura = {12, 0, 0};
    auto another = renew(4); // of another class
    another.spell_class_set = 7;
    auto const stoneskin = [](std::uint32_t id) {
        return aura(id, {{22, 1, group}}, [](Spell& s) {
            s.name = "Stoneskin";
            s.spell_class_set = 11;
        });
    };
    // The rows of skills have all but the last three: 5 is some monster's; 6 and 7 are what a totem gives.
    Someone one{version, {renew(1), renew(2), sleeps, another, renew(5), stoneskin(6), stoneskin(7)}, "", {{1, 0}, {2, 0}, {3, 0}, {4, 0}}};
    one.put(1, ann, {9, 0, 0});
    one.put(3, ann, {9, 0, 0});
    one.put(4, ann, {9, 0, 0});
    one.put(5, ann, {9, 0, 0});
    BOOST_TEST(one.size() == 4U);
    BOOST_TEST((one.put(2, ann, {20, 0, 0}) == Coming::enters));
    BOOST_TEST(one.acting(1, ann) == -1);
    BOOST_TEST(one.size() == 4U);
    BOOST_TEST((one.put(1, ann, {9, 0, 0}) == Coming::refused));
    one.put(6, ann, {10, 0, 0});
    one.put(7, bob, {20, 0, 0}); // of two shamans: the better acts
    BOOST_TEST(one.acting(6, ann) == 0);
    BOOST_TEST(one.acting(7, bob) == 1);
}

BOOST_AUTO_TEST_CASE(two_ranks_on_the_ground_are_two_pools)
{
    Someone one{Expansion::wotlk, {aura(42925, {{3, 0, 27}}), aura(42926, {{3, 0, 27}})}, "* line 42925 42926"};
    one.put(42926, ann, {9, 0, 0});
    BOOST_TEST((one.put(42925, ann, {5, 0, 0}) == Coming::enters));
    BOOST_TEST(one.size() == 2U);
}

// The real ones.

namespace
{

struct Real
{
    SpellData data;
    Stacking stacking;
};
std::map<Expansion, Real> real_ones()
{
    std::map<Expansion, Real> out;
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
        return out;
    auto const root = cm::paths::from_utf8(where);
    for (auto const version : each_version)
    {
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            continue;
        auto client = cm::gamedata::ClientData::open(root, version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto data = SpellData::read(*client);
        auto const talents = cm::talents::Data::read(*client);
        BOOST_TEST_REQUIRE((data.has_value() && talents.has_value()));
        std::vector<std::array<std::uint32_t, 9>> ranks;
        for (auto const& talent : talents->talents.rows())
            ranks.push_back(talent.spells);
        auto const start = std::chrono::steady_clock::now();
        auto stacking = Stacking::make(*data, ranks, exclusive_auras());
        auto const took = std::chrono::duration<double, std::milli>{std::chrono::steady_clock::now() - start}.count();
        BOOST_TEST_REQUIRE(stacking.has_value(), (stacking ? "" : stacking.error()));
        std::map<std::uint32_t, std::size_t> lines;
        for (auto const& is : stacking->all())
            ++lines[is.line];
        BOOST_TEST_MESSAGE(std::format("{}: {} auras, {} lines of several, {} groups, {} passed over, {:.1f} ms", cm::link::to_string(version), stacking->all().size(),
            std::ranges::count_if(lines, [](auto const& line) { return line.second > 1; }), stacking->groups(), stacking->passed_over(), took));
        out.emplace(version, Real{std::move(*data), std::move(*stacking)});
    }
    return out;
}

Laid laid(Real const& real, std::uint32_t spell, std::uint64_t caster, std::uint16_t slot)
{
    Laid out{.is = real.stacking.find(spell), .caster = caster, .amounts = {}, .slot = slot};
    auto const& row = *real.data.find(spell);
    for (std::size_t i = 0; i < 3; ++i)
    {
        out.amounts.at(i) = row.effect_base_points.at(i) + 1; // no talent
        if (out.amounts.at(i) == 0 && out.is->groups.at(i) != 0)
            out.amounts.at(i) = 1000; // a talent gives it, and it is worth it
    }
    return out;
}

} // namespace

BOOST_AUTO_TEST_CASE(real_pairs)
{
    auto const* const file = std::getenv("CM_REAL_PAIRS");
    auto const real = real_ones();
    if (file == nullptr || real.empty())
    {
        BOOST_TEST_MESSAGE("CM_REAL_PAIRS or CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    // The game, who comes, who was there, one caster (1) or two, together (0) or not (1), how many times.
    std::ifstream in{cm::paths::from_utf8(file)};
    std::string game;
    std::uint32_t comes = 0;
    std::uint32_t there = 0;
    int one_caster = 0;
    int apart = 0;
    std::uint64_t times = 0;
    struct Count
    {
        std::size_t pairs = 0;
        std::uint64_t times = 0;
    };
    std::map<std::tuple<Expansion, int, bool>, Count> counts;
    bool const detailed = std::getenv("CM_REAL_DETAILS") != nullptr;
    Weighing weighing;
    while (in >> game >> comes >> there >> one_caster >> apart >> times)
    {
        auto const version = cm::link::parse_expansion(game);
        BOOST_TEST_REQUIRE(version.has_value());
        auto const at = real.find(*version);
        if (at == real.end() || at->second.stacking.find(comes) == nullptr || at->second.stacking.find(there) == nullptr)
            continue;
        std::array const present{laid(at->second, there, ann, 0)};
        auto const answer = weighing.put(at->second.stacking, present, laid(at->second, comes, one_caster == 1 ? ann : bob, 1));
        bool const ours = answer != Coming::enters || weighing.leaves(0);
        bool const good = ours == (apart == 1);
        auto& count = counts[{*version, apart, good}];
        ++count.pairs;
        count.times += times;
        if (detailed && !good)
            BOOST_TEST_MESSAGE(std::format("WRONG {} {} {} {} {} {} {} {}", game, apart, times, one_caster, comes, there, at->second.data.find(comes)->name,
                at->second.data.find(there)->name));
    }
    for (auto const& [what, count] : counts)
        BOOST_TEST_MESSAGE(std::format("{}: {} {}: {} pairs, {} times", cm::link::to_string(std::get<0>(what)), std::get<1>(what) == 1 ? "not together" : "together",
            std::get<2>(what) ? "right" : "WRONG", count.pairs, count.times));
    if (real.contains(Expansion::wotlk))
    {
        // What is missing: monsters' spells, one by one, that no table has yet.
        BOOST_TEST((counts[{Expansion::wotlk, 1, true}].pairs >= 1110U));
        BOOST_TEST((counts[{Expansion::wotlk, 0, false}].pairs <= 25U));
    }
}

BOOST_AUTO_TEST_CASE(how_long_it_takes)
{
    auto const real = real_ones();
    if (!real.contains(Expansion::wotlk))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    // Forty auras of a raid: those of the text, of forty casters, as they come.
    auto const& one = real.at(Expansion::wotlk);
    std::vector<Laid> there;
    Weighing weighing;
    for (auto const& is : one.stacking.all())
    {
        if (is.groups == std::array<std::uint16_t, 3>{} || is.id % 7 != 0)
            continue;
        auto const next = laid(one, is.id, there.size() + 10, static_cast<std::uint16_t>(there.size()));
        if (weighing.put(one.stacking, there, next) != Coming::enters)
            continue;
        bool alone = true;
        for (std::size_t i = 0; i < there.size(); ++i)
            alone = alone && !weighing.leaves(i);
        if (alone)
            there.push_back(next);
        if (there.size() == 40)
            break;
    }
    BOOST_TEST_REQUIRE(there.size() == 40U);
    std::vector<Laid> comers;
    for (std::uint32_t const spell : {48161U, 57623U, 58646U, 47440U, 48932U, 25898U, 58567U, 47502U})
        comers.push_back(laid(one, spell, 3, 40));
    constexpr std::size_t rounds = 200000;
    std::size_t refused = 0;
    auto const start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < rounds; ++i)
        refused += weighing.put(one.stacking, there, comers[i % comers.size()]) == Coming::refused ? 1U : 0U;
    auto const took = std::chrono::duration<double, std::nano>{std::chrono::steady_clock::now() - start}.count() / rounds;
    BOOST_TEST_MESSAGE(std::format("one more on forty auras: {:.0f} ns ({} of {} refused)", took, refused, rounds));
    BOOST_TEST(took < 100000.0); // a machine that is busy, a build for the debugger: far above what it takes
}
