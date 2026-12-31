// SPDX-License-Identifier: MIT
// The talents of a player: learned, forgotten, kept; its two sets and its glyphs, in 3.3.5a. On two small trees; on those of the real clients
// too, every class, when CM_REAL_CLIENT_DATA says where cm_extract wrote them.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Talents.h"
#include "game/client/packets/World.h"
#include "game/talents/Rules.h"
#include "map/world/AuraRules.h"
#include "map/world/Items.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Talents.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <map>
#include <random>
#include <set>

using namespace cm;
using namespace cm::map::test;
using cm::map::Bytes;
using cm::map::Character;
using cm::map::Magic;
using cm::map::Tables;
namespace world = cm::map::world;

namespace
{

constexpr std::uint8_t mage = 8;

// Talents of a priest.
constexpr std::uint32_t quicker = 10;  // three ranks: its heals, 0.1, 0.2, 0.5 s sooner
constexpr std::uint32_t hardier = 11;  // five: 1 to 5 % more stamina
constexpr std::uint32_t shock = 12;    // a heal at once; asks the second rank of `quicker`
constexpr std::uint32_t teacher = 13;  // teaches two spells
constexpr std::uint32_t stronger = 14; // five: 10 to 50 % more of what its Fortitude and its zeal give
constexpr std::uint32_t strange = 15;  // does nothing yet
constexpr std::uint32_t of_a_mage = 16;
constexpr std::uint32_t frostbite = 17;

namespace spell_id
{
constexpr std::uint32_t quicker_1 = 5001;
constexpr std::uint32_t hardier_1 = 5011;
constexpr std::uint32_t shock_1 = 5021;
constexpr std::uint32_t shock_2 = 5022; // of a trainer
constexpr std::uint32_t shock_3 = 5023;
constexpr std::uint32_t teacher_1 = 5031;
constexpr std::uint32_t taught = 5032;  // a passive
constexpr std::uint32_t taught_2 = 5033; // of a skill of its own
constexpr std::uint32_t stronger_1 = 5041;
constexpr std::uint32_t zeal = 5046; // a passive any priest may have: 20 of spirit
constexpr std::uint32_t strange_1 = 5051;
constexpr std::uint32_t major = 5061; // what a glyph gives: 7 of intellect
constexpr std::uint32_t minor = 5062;
constexpr std::uint32_t put_major = 5071;
constexpr std::uint32_t put_minor = 5072;
constexpr std::uint32_t put_major_2 = 5073;
constexpr std::uint32_t one_more_set = 63624;
constexpr std::uint32_t to_second = 63644;
constexpr std::uint32_t to_first = 63645;
} // namespace spell_id

Magic with_talents(Expansion version)
{
    auto magic = small_magic(version);
    std::vector<gamedata::Spell> all{magic.spells.client.rows().begin(), magic.spells.client.rows().end()};
    all.reserve(all.size() + 64);
    auto const make = [&](std::uint32_t number, std::string_view name, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = all.emplace_back(spell(number, name));
        for (auto const& one : effects)
            add(out, one);
        return out;
    };
    auto const passive = [&](std::uint32_t number, std::string_view name, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = make(number, name, effects);
        out.attributes = 0x40;
        return out;
    };
    auto const changes = [&](gamedata::Spell& one, std::uint32_t bits) {
        one.spell_class_set = 6;
        one.effect_item_type[0] = bits;
        one.effect_spell_class_mask_a = {bits, 0, 0};
    };
    for (std::uint32_t rank = 0; rank < 3; ++rank)
        changes(passive(spell_id::quicker_1 + rank, "Quicker", {{.effect = 6, .target = 1, .amount = std::array{-100, -200, -500}.at(rank), .aura = 107, .misc = 10}}), 0x400);
    for (std::uint32_t rank = 0; rank < 5; ++rank)
    {
        auto const amount = static_cast<std::int32_t>(rank) + 1;
        passive(spell_id::hardier_1 + rank, "Hardier", {{.effect = 6, .target = 1, .amount = amount, .aura = 137, .misc = 2}});
        changes(passive(spell_id::stronger_1 + rank, "Stronger", {{.effect = 6, .target = 1, .amount = 10 * amount, .aura = 108, .misc = 8}}), 8);
    }
    for (std::uint32_t rank = 0; rank < 3; ++rank)
    {
        auto& one = make(spell_id::shock_1 + rank, "Shock", {{.effect = 10, .target = 21, .amount = 100 * static_cast<std::int32_t>(rank + 1)}});
        one.spell_level = static_cast<std::uint16_t>(10 + 10 * rank);
        one.range_index = 5;
        one.spell_class_set = 6;
        one.spell_class_mask = {0x8000, 0, 0};
    }
    make(spell_id::teacher_1, "Teacher", {{.effect = 36, .trigger = spell_id::taught}, {.effect = 36, .trigger = spell_id::taught_2}});
    passive(spell_id::taught, "Taught", {{.effect = 6, .target = 1, .amount = 9, .aura = 29, .misc = 1}});
    make(spell_id::taught_2, "Taught too", {{.effect = 6, .target = 1, .amount = 1, .aura = 29, .misc = 0}});
    auto& zeal = passive(spell_id::zeal, "Zeal", {{.effect = 6, .target = 1, .amount = 20, .aura = 29, .misc = 4}});
    zeal.spell_class_set = 6;
    zeal.spell_class_mask = {8, 0, 0};
    passive(spell_id::strange_1, "Strange", {{.effect = 6, .target = 1, .amount = 1, .aura = 4}});
    passive(spell_id::major, "Glyph of the Major", {{.effect = 6, .target = 1, .amount = 7, .aura = 29, .misc = 3}});
    passive(spell_id::minor, "Glyph of the Minor", {{.effect = 6, .target = 1, .amount = 3, .aura = 29, .misc = 1}});
    for (auto const& [number, glyph] : {std::pair{spell_id::put_major, 1}, std::pair{spell_id::put_minor, 2}, std::pair{spell_id::put_major_2, 3}})
        make(number, "Inscribes", {{.effect = 74, .target = 6, .misc = glyph}}).casting_time_index = 16;
    make(spell_id::one_more_set, "A second set", {{.effect = 161, .target = 1, .amount = 2}});
    make(spell_id::to_second, "To the second", {{.effect = 162, .target = 1, .amount = 2}}).casting_time_index = 16;
    make(spell_id::to_first, "To the first", {{.effect = 162, .target = 1, .amount = 1}}).casting_time_index = 16;
    if (version == Expansion::classic)
        for (auto& one : all)
        {
            one.school = 1;
            one.school_mask = 0;
        }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    std::vector<gamedata::SkillLineAbility> abilities{magic.spells.abilities.rows().begin(), magic.spells.abilities.rows().end()};
    abilities.push_back({.id = 90, .skill = 56, .spell = spell_id::shock_1, .next_rank = spell_id::shock_2});
    abilities.push_back({.id = 91, .skill = 56, .spell = spell_id::shock_2, .next_rank = spell_id::shock_3});
    abilities.push_back({.id = 92, .skill = 56, .spell = spell_id::shock_3});
    abilities.push_back({.id = 93, .skill = 118, .spell = spell_id::taught_2});
    magic.spells.abilities = gamedata::Table<gamedata::SkillLineAbility>{std::move(abilities)};
    magic.spells.index();
    // A skill of its class that nothing gives but a talent: in 3.3.5a it comes and goes with it, before it is there from the first day.
    std::vector<gamedata::SkillLine> lines{magic.skills.lines.rows().begin(), magic.skills.lines.rows().end()};
    lines.push_back({.id = 118, .category = 7, .name = {}});
    magic.skills.lines = gamedata::Table<gamedata::SkillLine>{std::move(lines)};
    std::vector<gamedata::SkillRaceClassInfo> rules{magic.skills.rules.rows().begin(), magic.skills.rules.rows().end()};
    rules.push_back({.id = 90, .skill = 118, .class_mask = 1U << (priest - 1), .flags = 0x410});
    magic.skills.rules = gamedata::Table<gamedata::SkillRaceClassInfo>{std::move(rules)};

    auto& trees = magic.talents;
    trees.version = version;
    trees.trees = gamedata::Table<talents::Tree>{{{.id = 1, .classes = 1U << (priest - 1)}, {.id = 2, .classes = 1U << (mage - 1)}}};
    using S = std::array<std::uint32_t, 9>;
    trees.talents = gamedata::Table<talents::Talent>{{
        {.id = quicker, .tree = 1, .spells = S{5001, 5002, 5003}},
        {.id = hardier, .tree = 1, .spells = S{5011, 5012, 5013, 5014, 5015}},
        {.id = shock, .tree = 1, .tier = 1, .spells = S{spell_id::shock_1}, .needs = {quicker}, .needs_rank = {1}, .flags = 1},
        {.id = teacher, .tree = 1, .tier = 1, .spells = S{spell_id::teacher_1}},
        {.id = stronger, .tree = 1, .tier = 1, .spells = S{5041, 5042, 5043, 5044, 5045}},
        {.id = strange, .tree = 1, .spells = S{spell_id::strange_1}},
        {.id = of_a_mage, .tree = 2, .spells = S{id::sprint}},
        {.id = frostbite, .tree = 2, .tier = 9, .spells = S{id::evocation}},
    }};
    if (version == Expansion::wotlk)
    {
        trees.glyphs = gamedata::Table<talents::Glyph>{{{.id = 1, .spell = spell_id::major}, {.id = 2, .spell = spell_id::minor, .kind = 1}, {.id = 3, .spell = spell_id::taught}}};
        trees.glyph_sockets = gamedata::Table<talents::Socket>{{{.id = 21, .kind = 0, .place = 1}, {.id = 22, .kind = 1, .place = 2}, {.id = 23, .kind = 1, .place = 3},
            {.id = 24, .kind = 0, .place = 4}, {.id = 25, .kind = 1, .place = 5}, {.id = 26, .kind = 0, .place = 6}}};
    }
    trees.index();
    return magic;
}

// The numbers of the spells it knows, those set aside with a minus; its skills; all its fields but where it is and what it has left; what
// changes its spells; its auras.
struct State
{
    std::set<std::int64_t> spells;
    std::set<std::string> skills;
    std::map<std::uint16_t, std::uint32_t> fields;
    std::set<std::string> modifiers;
    std::multiset<std::string> auras;
    friend bool operator==(State const&, State const&) = default;
};

class Priest : public Play
{
public:
    explicit Priest(Expansion given, std::uint8_t level = 20, std::vector<std::uint32_t> const& spells = {id::lesser_heal, id::fortitude, spell_id::zeal})
        : Play(given)
    {
        shared_tables->set_magic(version, with_talents(version));
        open();
        enter(one(priest, spells, level));
        turn();
        told.clear();
    }
    // With the skills and the spells of its class, as any character has.
    static Character one(std::uint8_t class_id, std::vector<std::uint32_t> const& spells, std::uint8_t level)
    {
        auto out = character(1, class_id, spells, level);
        out.rows.character_sheet->spells_given = false;
        return out;
    }
    void learn(std::uint32_t talent, std::uint32_t rank) { say(1, Opcode::CMSG_LEARN_TALENT, client::write_learn_talent({talent, rank})); }
    void learn_up_to(std::uint32_t talent, std::uint32_t rank)
    {
        for (std::uint32_t i = 0; i <= rank; ++i)
            learn(talent, i);
    }
    [[nodiscard]] Character& own() { return map(1).registry().get<Character>(entity(1)); }
    [[nodiscard]] std::string ranks(std::int16_t set = 0)
    {
        std::map<std::int32_t, int> all;
        for (auto const& row : own().rows.character_talent)
            if (row.spec == set)
                all[row.talent_id] = row.talent_rank;
        std::string out;
        for (auto const& [talent, rank] : all)
            out += std::format("{}{}:{}", out.empty() ? "" : " ", talent, rank);
        return out;
    }
    [[nodiscard]] bool knows(std::uint32_t spell) { return world::knows(map(1), entity(1), spell); }
    [[nodiscard]] std::uint32_t points() { return field(1, Field::PLAYER_CHARACTER_POINTS1); }
    [[nodiscard]] State state_now()
    {
        State out;
        for (auto const& row : own().rows.character_spell)
            out.spells.insert(row.disabled ? -std::int64_t{row.spell_id} : row.active ? row.spell_id : row.spell_id + 1'000'000);
        for (auto const& row : own().rows.character_skill)
            out.skills.insert(std::format("{}:{}/{}", row.skill_id, row.skill_value, row.skill_max));
        for (auto const& one : map(1).fields(entity(1)).all(true))
            out.fields[one.index] = one.value;
        for (auto const& one : world::modifiers_of(map(1), entity(1))->totals())
            out.modifiers.insert(std::format("{} {} {} {}", one.bit, one.op, one.percent, one.value));
        for (auto const& one : map(1).registry().get<world::Auras>(entity(1)).all)
            out.auras.insert(std::format("{} {} {} {}", one.spell, one.amounts[0], one.amounts[1], one.amounts[2]));
        return out;
    }
    // The last total its client was told for a bit and an operation.
    [[nodiscard]] std::optional<std::int32_t> told_modifier(Opcode opcode, std::uint8_t bit, std::uint8_t op)
    {
        std::optional<std::int32_t> out;
        for (auto const& body : heard(1, opcode))
            if (body.at(0) == bit && body.at(1) == op)
                out = static_cast<std::int32_t>(body.at(2) | body.at(3) << 8 | body.at(4) << 16 | body.at(5) << 24);
        return out;
    }
    void come_back()
    {
        auto kept = state(1);
        world->remove(1);
        told.clear();
        enter(std::move(kept));
        turn();
    }
};

void same(State const& a, State const& b)
{
    BOOST_TEST(a.spells == b.spells, boost::test_tools::per_element());
    BOOST_TEST(a.skills == b.skills, boost::test_tools::per_element());
    BOOST_TEST(a.modifiers == b.modifiers, boost::test_tools::per_element());
    BOOST_TEST(a.auras == b.auras, boost::test_tools::per_element());
    for (auto const& [index, value] : a.fields)
        BOOST_TEST((b.fields.contains(index) && b.fields.at(index) == value), "field " << index << ": " << value << ", then " << (b.fields.contains(index) ? b.fields.at(index) : 0));
    BOOST_TEST((a == b));
}

// Those set aside left out.
State without_ranks(State state)
{
    std::erase_if(state.spells, [](std::int64_t spell) { return spell < 0; });
    return state;
}

std::string if_wotlk(Expansion version, std::string text)
{
    return version == Expansion::wotlk ? text : std::string{};
}

} // namespace

BOOST_AUTO_TEST_SUITE(talents_of_a_player)

BOOST_DATA_TEST_CASE(learned_one_after_the_other, each_version, version)
{
    Priest play{version, 11};
    BOOST_TEST(play.points() == 2U);
    BOOST_TEST((world::modifiers_of(play.map(1), play.entity(1))->version() == version));
    play.learn(quicker, 0);
    BOOST_TEST((world::modifiers_of(play.map(1), play.entity(1))->version() == version));
    BOOST_TEST(play.points() == 1U);
    BOOST_TEST(play.ranks() == "10:0");
    BOOST_TEST(play.knows(spell_id::quicker_1));
    // The order of the official servers: what changes its spells, the spell, all its talents.
    BOOST_TEST(play.names(1) == "SMSG_SET_FLAT_SPELL_MODIFIER SMSG_LEARNED_SPELL" + if_wotlk(version, " SMSG_TALENT_UPDATE"));
    BOOST_TEST(play.told_modifier(Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, 10, 10).value() == -100);

    play.told.clear();
    play.learn(quicker, 1);
    BOOST_TEST(play.points() == 0U);
    BOOST_TEST(play.ranks() == "10:1");
    BOOST_TEST(!play.knows(spell_id::quicker_1));
    BOOST_TEST(play.knows(spell_id::quicker_1 + 1));
    BOOST_TEST(play.names(1) == "SMSG_REMOVED_SPELL SMSG_SET_FLAT_SPELL_MODIFIER SMSG_LEARNED_SPELL" + if_wotlk(version, " SMSG_TALENT_UPDATE"));
    BOOST_TEST(play.told_modifier(Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, 10, 10).value() == -200);

    // No point left: nothing changes; 3.3.5a's client is told what it has all the same.
    play.told.clear();
    auto const before = play.state_now();
    play.learn(quicker, 2);
    play.learn(hardier, 0);
    same(before, play.state_now());
    BOOST_TEST(play.names(1) == if_wotlk(version, "SMSG_TALENT_UPDATE SMSG_TALENT_UPDATE"));

    // It counts: the bar of its heal is shorter.
    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_START).size() == 1U);
    play.wait(1200ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
    play.wait(100ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(what_a_client_may_not_have, each_version, version)
{
    Priest play{version, 9};
    BOOST_TEST(play.points() == 0U);
    play.learn(quicker, 0);
    BOOST_TEST(play.ranks().empty());

    play.type(1, ".level 40");
    BOOST_TEST(play.points() == 31U);
    play.learn(of_a_mage, 0);
    play.learn(999, 0);
    play.learn(quicker, 3);
    play.learn(quicker, 5);
    play.learn(quicker, 256);
    play.learn(quicker, 0xFFFFFFFF);
    play.learn(shock, 0);   // nothing above it
    play.learn(teacher, 0);
    BOOST_TEST(play.ranks().empty());
    play.learn_up_to(hardier, 4);
    play.learn(shock, 0); // it asks another
    BOOST_TEST(play.ranks() == "11:4");
    play.learn(quicker, 1); // two at once
    play.learn(shock, 0);
    BOOST_TEST(play.ranks() == "10:1 11:4 12:0");
    BOOST_TEST(play.points() == 23U);
    // Cut, or too long.
    for (auto const size : {0U, 7U, 9U})
        play.say(1, Opcode::CMSG_LEARN_TALENT, Bytes(size, 0));
    BOOST_TEST(play.ranks() == "10:1 11:4 12:0");
}

BOOST_DATA_TEST_CASE(forgotten_it_is_as_it_was, each_version, version)
{
    Priest play{version, 40};
    auto const before = play.state_now();
    BOOST_TEST(play.points() == 31U);
    BOOST_TEST(world::skill_value(play.map(1), play.entity(1), 118).has_value() == (version != Expansion::wotlk));
    play.learn_up_to(quicker, 2);
    play.learn_up_to(hardier, 4);
    play.learn(teacher, 0);
    play.learn_up_to(stronger, 4);
    play.learn(shock, 0);
    play.learn(strange, 0);
    BOOST_TEST(play.points() == 31U - 16U);
    BOOST_TEST(play.knows(spell_id::taught));
    BOOST_TEST(play.knows(spell_id::taught_2));
    BOOST_TEST(world::skill_value(play.map(1), play.entity(1), 118).has_value());
    auto const with = play.state_now();
    BOOST_TEST(!(with == before));
    // What a talent changes of the amount of a passive it knew already: 20 of spirit, and a half more.
    BOOST_TEST(with.auras.contains("5046 30 0 0"));
    BOOST_TEST(before.auras.contains("5046 20 0 0"));

    play.type(1, ".resettalents");
    same(before, play.state_now());
    BOOST_TEST(play.ranks().empty());
    BOOST_TEST(play.told_modifier(Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, 10, 10).value() == 0);
    BOOST_TEST(play.told_modifier(Opcode::SMSG_SET_PCT_SPELL_MODIFIER, 3, 8).value() == 0);
    BOOST_TEST(play.lines(1).back() == "You have 31 points for your talents.");

    // In another order, the same.
    play.learn_up_to(hardier, 4);
    play.learn(teacher, 0);
    play.learn_up_to(stronger, 4);
    play.learn_up_to(quicker, 2);
    play.learn(strange, 0);
    play.learn(shock, 0);
    same(with, play.state_now());
}

BOOST_DATA_TEST_CASE(a_rank_of_a_trainer_waits_for_its_talent, each_version, version)
{
    Priest play{version, 40};
    play.learn_up_to(hardier, 4);
    play.learn(quicker, 1);
    auto const without = play.state_now();
    play.learn(shock, 0);
    play.type(1, std::format(".learn {}", spell_id::shock_2));
    play.type(1, std::format(".learn {}", spell_id::shock_3));
    BOOST_TEST(!play.knows(spell_id::shock_1)); // the better one took its place
    BOOST_TEST(play.knows(spell_id::shock_3));
    auto const with = play.state_now();

    play.told.clear();
    play.type(1, ".resettalents");
    BOOST_TEST(!play.knows(spell_id::shock_3));
    BOOST_TEST(!play.knows(spell_id::shock_2));
    // Its client is told of the one in its book; those before it were gone from there.
    std::set<std::uint32_t> removed;
    for (auto const& body : play.heard(1, Opcode::SMSG_REMOVED_SPELL))
        removed.insert(static_cast<std::uint32_t>(body.at(0) | body.at(1) << 8));
    BOOST_TEST(removed.contains(spell_id::shock_3));
    BOOST_TEST(!removed.contains(spell_id::shock_1));
    BOOST_TEST(!removed.contains(spell_id::shock_2));
    if (version != Expansion::classic)
        BOOST_TEST(play.heard(1, Opcode::SMSG_SEND_UNLEARN_SPELLS).back().at(0) == 2); // both, set aside
    play.cast(1, spell_id::shock_3, 1);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::not_known));

    play.come_back(); // it is kept so
    play.learn_up_to(hardier, 4);
    play.learn(quicker, 1);
    BOOST_TEST(!play.knows(spell_id::shock_3));
    same(without_ranks(without), without_ranks(play.state_now()));
    play.learn(shock, 0);
    same(with, play.state_now());
    play.told.clear();
    play.cast(1, spell_id::shock_3, 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(what_it_put_on_itself_ends_with_the_talent, each_version, version)
{
    // Of a mage, whose talent is a spell that lasts.
    Priest play{version, 40, {}};
    play.enter(2, mage, {}, 40);
    play.enter(3, mage, {}, 40);
    play.turn();
    play.say(2, Opcode::CMSG_LEARN_TALENT, client::write_learn_talent({of_a_mage, 0}));
    play.cast(2, id::sprint);
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::sprint));
    play.type(2, ".resettalents");
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::sprint));
}

BOOST_DATA_TEST_CASE(it_is_kept, each_version, version)
{
    Priest play{version, 40};
    play.learn_up_to(quicker, 2);
    play.learn_up_to(hardier, 3);
    play.learn_up_to(stronger, 2);
    play.learn(teacher, 0);
    auto const before = play.state_now();
    auto const kept = play.state(1);
    BOOST_TEST(kept.rows.character_talent.size() == 4U);
    for (auto const& row : kept.rows.character_talent)
        BOOST_TEST(row.fits(static_cast<std::uint8_t>(1U << static_cast<unsigned>(version))) == -1);
    BOOST_TEST(kept.rows.character_glyph.empty());
    BOOST_TEST(kept.rows.character_sheet->fits(static_cast<std::uint8_t>(1U << static_cast<unsigned>(version))) == -1);
    play.come_back();
    same(before, play.state_now());
    if (version == Expansion::wotlk)
    {
        auto const told = play.heard(1, Opcode::SMSG_TALENT_UPDATE).at(0);
        BOOST_TEST(told.at(1) == play.points());
        BOOST_TEST(told.at(5) == 1); // set
        BOOST_TEST(told.at(7) == 4); // talents
    }
    BOOST_TEST(play.told_modifier(Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, 10, 10).value() == -500);
}

BOOST_DATA_TEST_CASE(rows_that_are_wrong, each_version, version)
{
    Priest play{version, 20};
    auto who = Play::character(1, priest, {id::lesser_heal, spell_id::hardier_1 + 1, spell_id::quicker_1}, 20);
    play.world->remove(1);
    // None of its class, no such one, no such rank; a rank less than the spell it knows; a spell it does not know.
    for (auto const& [talent, rank] : {std::pair{of_a_mage, 0}, std::pair{999U, 0}, std::pair{shock, 1}, std::pair{hardier, 0}, std::pair{strange, 0}})
        who.rows.character_talent.push_back({.spec = 0, .talent_id = static_cast<std::int32_t>(talent), .talent_rank = static_cast<std::int16_t>(rank)});
    play.enter(who);
    BOOST_TEST(play.ranks() == "10:0 11:1 15:0");
    BOOST_TEST(play.knows(spell_id::strange_1));
    BOOST_TEST(play.knows(spell_id::hardier_1 + 1));
    BOOST_TEST(play.points() == 11U - 4U);

    // More than its level gives: all of them are forgotten.
    play.world->remove(1);
    auto poor = Play::character(1, priest, {spell_id::hardier_1 + 4}, 12);
    poor.rows.character_talent.push_back({.spec = 0, .talent_id = hardier, .talent_rank = 4});
    play.enter(poor);
    BOOST_TEST(play.ranks().empty());
    BOOST_TEST(!play.knows(spell_id::hardier_1 + 4));
    BOOST_TEST(play.points() == 3U);
}

BOOST_DATA_TEST_CASE(another_level, each_version, version)
{
    Priest play{version, 20};
    play.learn_up_to(hardier, 4);
    play.told.clear();
    play.type(1, ".level 21");
    BOOST_TEST(play.points() == 7U);
    BOOST_TEST(play.ranks() == "11:4");
    if (version == Expansion::wotlk)
        BOOST_TEST(play.heard(1, Opcode::SMSG_TALENT_UPDATE).back().at(1) == 7);
    play.type(1, ".level 14"); // five points: just enough
    BOOST_TEST(play.points() == 0U);
    BOOST_TEST(play.ranks() == "11:4");
    play.type(1, ".level 13");
    BOOST_TEST(play.points() == 4U);
    BOOST_TEST(play.ranks().empty());
    BOOST_TEST(!play.knows(spell_id::hardier_1 + 4));
}

BOOST_DATA_TEST_CASE(a_game_master_learns_and_forgets_the_spell_of_a_talent, each_version, version)
{
    Priest play{version, 20};
    play.type(1, std::format(".learn {}", spell_id::shock_1)); // whatever it asks
    BOOST_TEST(play.ranks() == "12:0");
    BOOST_TEST(play.points() == 10U);
    play.type(1, std::format(".learn {}", spell_id::shock_1));
    BOOST_TEST(play.lines(1).back() == "You know it already.");
    play.type(1, std::format(".unlearn {}", spell_id::shock_1));
    BOOST_TEST(play.ranks().empty());
    BOOST_TEST(play.points() == 11U);
    BOOST_TEST(!play.knows(spell_id::shock_1));
}

BOOST_DATA_TEST_CASE(thousands_of_requests_at_random, each_version, version)
{
    std::mt19937 dice{20261230}; // NOLINT(bugprone-random-generator-seed): the same each time
    auto const roll = [&](std::uint32_t most) { return static_cast<std::uint32_t>(dice() % most); };
    Priest play{version, 30};
    auto const& trees = play.shared_tables->magic(version)->talents;
    play.type(1, ".resettalents");
    auto before = play.state_now();
    for (int i = 0; i < 4000; ++i)
    {
        play.told.clear();
        play.learn(roll(20), roll(7));
        // Whatever was asked: its points hold, each talent has what it asks, its book is what its talents say.
        std::vector<talents::Rank> all;
        for (auto const& row : play.own().rows.character_talent)
            all.push_back({static_cast<std::uint32_t>(row.talent_id), static_cast<std::uint8_t>(row.talent_rank)});
        BOOST_TEST_REQUIRE(talents::spent(all) + play.points() == 21U);
        for (auto const& one : all)
        {
            auto others = all;
            std::erase(others, one);
            BOOST_TEST_REQUIRE((talents::check(trees, priest, others, 21, one, [](std::uint32_t) { return true; }) == talents::Refusal::none));
            BOOST_TEST_REQUIRE(play.knows(trees.spell_of(one)));
        }
        std::size_t known = 0;
        for (auto const& row : play.own().rows.character_spell)
            known += trees.rank_of(static_cast<std::uint32_t>(row.spell_id), priest) ? 1 : 0;
        BOOST_TEST_REQUIRE(known == all.size());
        if (roll(60) == 0)
        {
            play.type(1, ".resettalents");
            BOOST_TEST_REQUIRE((play.state_now() == before));
        }
        if (roll(200) == 0)
        {
            auto const now = play.state_now();
            play.come_back();
            BOOST_TEST_REQUIRE((play.state_now() == now));
        }
    }
}

BOOST_AUTO_TEST_CASE(those_tried_first)
{
    Priest play{Expansion::wotlk, 20};
    // Each once, at the last rank it wants; one that is refused does not stop the others.
    std::vector<client::TalentWanted> const wanted{{hardier, 4}, {of_a_mage, 0}, {quicker, 1}, {shock, 0}, {stronger, 4}, {teacher, 0}};
    play.say(1, Opcode::CMSG_LEARN_TALENT_GROUP, client::write_learn_talents(wanted));
    BOOST_TEST(play.ranks() == "10:1 11:4 12:0 13:0"); // `stronger` costs five, three were left
    BOOST_TEST(play.points() == 2U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_TALENT_UPDATE).size() == 1U);
    play.say(1, Opcode::CMSG_LEARN_TALENT_GROUP, Bytes{9, 0, 0, 0});
    BOOST_TEST(play.points() == 2U);
}

// --- 3.3.5a: two sets, glyphs ---

BOOST_AUTO_TEST_CASE(two_sets_of_talents)
{
    Priest play{Expansion::wotlk, 45};
    BOOST_TEST(play.knows(spell_id::to_second));
    BOOST_TEST(play.knows(spell_id::to_first));
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, {3, 0x02, 0x08, 0, 0});
    play.learn_up_to(hardier, 4);
    play.learn_up_to(stronger, 1);
    auto const first = play.state_now();
    play.told.clear();
    play.cast(1, spell_id::to_second); // it has but one
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));

    play.type(1, ".talentsets 2");
    auto const told = play.heard(1, Opcode::SMSG_TALENT_UPDATE).back();
    BOOST_TEST(told.at(5) == 2);
    BOOST_TEST(told.at(6) == 0);
    same(first, play.state_now());

    play.told.clear();
    play.cast(1, spell_id::to_second);
    play.wait(1600ms);
    BOOST_TEST(play.own().rows.character_sheet->active_spec == 1);
    BOOST_TEST(play.points() == 36U);
    BOOST_TEST(play.names(1) == "SMSG_SPELL_START SMSG_ACTION_BUTTONS SMSG_REMOVED_SPELL SMSG_REMOVED_SPELL SMSG_SET_PCT_SPELL_MODIFIER SMSG_TALENT_UPDATE "
                                "SMSG_ACTION_BUTTONS SMSG_SPELL_GO");
    BOOST_TEST(play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(0) == Bytes{2});
    auto const bar = play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(1);
    BOOST_TEST(bar.at(0) == 1);
    BOOST_TEST(bar.at(1 + 12) == 0x02); // the bar of the first, to begin with
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) < 100U);

    play.learn_up_to(quicker, 2);
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, {3, 0, 0, 0, 0});
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, {4, 0x02, 0x08, 0, 0});
    BOOST_TEST(play.ranks(0) == "11:4 14:1");
    BOOST_TEST(play.ranks(1) == "10:2");
    auto second = play.state_now();
    play.come_back();
    auto again = play.state_now();
    again.fields = second.fields; // what comes back in time
    same(second, again);

    play.told.clear();
    play.cast(1, spell_id::to_first);
    play.wait(1600ms);
    auto back = play.state_now();
    auto const power = client::slot(Field::UNIT_FIELD_POWER1)->position;
    BOOST_TEST(back.fields[power] < first.fields.at(power)); // it begins again from nothing
    back.fields[power] = first.fields.at(power);
    same(first, back);
    BOOST_TEST(play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(1).at(1 + 12) == 0x02);
    BOOST_TEST(play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(1).at(1 + 16) == 0);

    // Only those of the set in use are forgotten.
    play.type(1, ".resettalents");
    BOOST_TEST(play.ranks(0).empty());
    BOOST_TEST(play.ranks(1) == "10:2");
    play.type(1, ".talentsets 1");
    BOOST_TEST(play.ranks(1).empty());
    for (auto const& row : play.own().rows.character_action)
        BOOST_TEST(row.spec == 0);
}

BOOST_AUTO_TEST_CASE(the_spells_that_go_from_one_to_the_other)
{
    Priest play{Expansion::wotlk, 39};
    BOOST_TEST(!play.knows(spell_id::to_second));
    play.type(1, ".level 40");
    BOOST_TEST(play.knows(spell_id::to_second));
    BOOST_TEST(play.knows(spell_id::to_first));
    play.type(1, ".level 39");
    BOOST_TEST(!play.knows(spell_id::to_second));
    // A game master may be taught the spell of a trainer.
    play.type(1, std::format(".learn {}", spell_id::one_more_set));
    play.cast(1, spell_id::one_more_set);
    BOOST_TEST(play.own().rows.character_sheet->spec_count == 2);
}

BOOST_DATA_TEST_CASE(none_of_it_before_3_3_5a, boost::unit_test::data::make(std::array{Expansion::classic, Expansion::tbc}), version)
{
    Priest play{version, 60};
    play.type(1, ".talentsets 2");
    BOOST_TEST(play.lines(1).back() == "There is but one set of talents in this version.");
    BOOST_TEST(play.own().rows.character_sheet->spec_count == 1);
    BOOST_TEST(!play.knows(spell_id::to_second));
    world::put_glyph(play.map(1), play.entity(1), 1, 0);
    world::give_sets(play.map(1), play.entity(1), 2);
    world::use_set(play.map(1), play.entity(1), 1);
    BOOST_TEST(play.own().rows.character_glyph.empty());
    BOOST_TEST(play.own().rows.character_sheet->fits(static_cast<std::uint8_t>(1U << static_cast<unsigned>(version))) == -1);
}

namespace
{

constexpr char const* glyph_items = "500\tA major glyph\t\titem_class=16 item_subclass=5 stackable=20 spell_1=5071 spell_charges_1=-1\n"
                                    "501\tA minor glyph\t\titem_class=16 item_subclass=5 stackable=20 spell_1=5072 spell_charges_1=-1\n"
                                    "502\tAnother\t\titem_class=16 item_subclass=5 stackable=20 spell_1=5073 spell_charges_1=-1\n";

class Scribe : public Priest
{
public:
    explicit Scribe(std::uint8_t level) : Priest(Expansion::wotlk, level)
    {
        world->remove(1);
        shared_tables->set_item_cards(version, gamedata::ItemCards::parse(glyph_items).value());
        open();
        auto who = Play::character(1, priest, {id::lesser_heal}, level);
        who.rows.character_sheet->outfit_given = true;
        for (std::int32_t i = 0; i < 3; ++i)
        {
            link::msg::gen::ItemRow row;
            row.item_id = 1000 + i;
            row.slot = static_cast<std::int16_t>(23 + i);
            row.entry = 500 + i;
            row.stack_count = 2;
            who.rows.item.push_back(row);
        }
        enter(who);
        turn();
    }
    void use(std::uint8_t which, std::uint32_t socket)
    {
        client::ItemUse use;
        use.bag = 255;
        use.slot = static_cast<std::uint8_t>(23 + which);
        for (auto const& item : map(1).registry().get<world::Inventory>(entity(1)).items)
            if (item.bag == 0 && item.slot == use.slot)
                use.item = item.guid;
        use.glyph = socket;
        use.cast.count = 1;
        use.cast.spell = 5071U + which;
        told.clear();
        say(1, Opcode::CMSG_USE_ITEM, client::write_use_item(use));
    }
    [[nodiscard]] int count(std::uint8_t which)
    {
        for (auto const& row : own().rows.item)
            if (row.item_id == 1000 + which)
                return row.stack_count;
        return 0;
    }
};

} // namespace

BOOST_AUTO_TEST_CASE(a_glyph_in_its_socket)
{
    Scribe play{80};
    BOOST_TEST(play.field(1, Field::PLAYER_GLYPHS_ENABLED) == 63U);
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPH_SLOTS_1, 0) == 21U);
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPH_SLOTS_1, 5) == 26U);
    auto const before = play.state_now();
    auto const intellect = play.field(1, Field::UNIT_FIELD_STAT3);

    play.use(0, 3);
    play.turn();
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPHS_1, 3) == 0U); // it takes its time
    play.wait(1600ms);
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPHS_1, 3) == 1U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT3) == intellect + 7);
    BOOST_TEST(play.count(0) == 1); // one of the two
    BOOST_TEST(play.knows(spell_id::major)); // as the official servers: a spell of its book
    auto const told = play.heard(1, Opcode::SMSG_TALENT_UPDATE).back();
    BOOST_TEST(told.at(8) == 6);
    BOOST_TEST(told.at(9 + 6) == 1);

    // Not the same twice; not in a socket of another kind, nor in none.
    play.use(0, 0);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::unique_glyph));
    play.use(2, 1);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::invalid_glyph));
    play.use(1, 0);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::invalid_glyph));
    play.use(1, 6);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::glyph_socket_locked));
    play.use(1, 0xFFFFFFFF);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::glyph_socket_locked));
    BOOST_TEST(play.count(1) == 2);

    // Another in its place; kept; taken out.
    play.use(2, 3);
    play.wait(1600ms);
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPHS_1, 3) == 3U);
    BOOST_TEST(!play.knows(spell_id::major));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT3) == intellect);
    auto with = play.state_now();
    play.come_back();
    auto kept = play.state_now();
    auto const inventory = client::slot(Field::PLAYER_FIELD_INV_SLOT_HEAD)->position;
    for (auto* const one : {&with, &kept}) // its items have new GUIDs
        std::erase_if(one->fields, [&](auto const& field) { return field.first >= inventory && field.first < inventory + 2 * 39; });
    same(with, kept);
    BOOST_TEST(play.knows(spell_id::taught));
    play.say(1, Opcode::CMSG_REMOVE_GLYPH, client::write_remove_glyph(9));
    play.say(1, Opcode::CMSG_REMOVE_GLYPH, client::write_remove_glyph(0)); // empty
    BOOST_TEST(play.knows(spell_id::taught));
    play.say(1, Opcode::CMSG_REMOVE_GLYPH, client::write_remove_glyph(3));
    auto after = play.state_now();
    for (auto const& [index, value] : before.fields)
        if (index < inventory || index >= inventory + 2 * 39)
            BOOST_TEST(after.fields[index] == value);
    BOOST_TEST((after.spells == before.spells));
}

BOOST_AUTO_TEST_CASE(the_sockets_open_with_the_level)
{
    Scribe play{29};
    play.use(0, 3); // from the thirtieth
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::glyph_socket_locked));
    play.type(1, ".level 30");
    BOOST_TEST(play.field(1, Field::PLAYER_GLYPHS_ENABLED) == 11U);
    play.use(0, 3);
    play.wait(1600ms);
    BOOST_TEST(play.knows(spell_id::major));
    play.type(1, ".level 29"); // closed again: what was in it is gone
    BOOST_TEST(!play.knows(spell_id::major));
    BOOST_TEST(play.own().rows.character_glyph.empty());
}

BOOST_AUTO_TEST_CASE(the_glyphs_are_of_a_set)
{
    Scribe play{80};
    play.type(1, ".talentsets 2");
    play.use(0, 0);
    play.wait(1600ms);
    BOOST_TEST(play.knows(spell_id::major));
    world::use_set(play.map(1), play.entity(1), 1);
    BOOST_TEST(!play.knows(spell_id::major));
    BOOST_TEST(play.word(1, Field::PLAYER_FIELD_GLYPHS_1, 0) == 0U);
    play.use(0, 0); // the same one, in the other set
    play.wait(1600ms);
    BOOST_TEST(play.knows(spell_id::major));
    BOOST_TEST(play.own().rows.character_glyph.size() == 2U);
    BOOST_TEST(play.count(0) == 0);
    play.type(1, ".resettalents"); // they stay
    BOOST_TEST(play.knows(spell_id::major));
}

BOOST_DATA_TEST_CASE(without_the_client_s_data, each_version, version)
{
    Play play{version, Play::With::no_client_data};
    auto who = Play::character(1, priest, {}, 20);
    who.rows.character_talent.push_back({.spec = 0, .talent_id = 11, .talent_rank = 4});
    play.enter(who);
    play.turn();
    BOOST_TEST(play.field(1, Field::PLAYER_CHARACTER_POINTS1) == 6U);
    play.say(1, Opcode::CMSG_LEARN_TALENT, client::write_learn_talent({11, 0}));
    play.say(1, Opcode::CMSG_REMOVE_GLYPH, client::write_remove_glyph(0));
    play.type(1, ".resettalents");
    BOOST_TEST(play.lines(1).back() == "The talents are in the client's data, which are not here: cm extract.");
    BOOST_TEST(play.state(1).rows.character_talent.size() == 1U); // kept as they came
}

// The trees of the real clients: every class of each version learns all it can of each of its trees, comes back with it, and forgets it.
BOOST_DATA_TEST_CASE(real_trees, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = Tables::read(paths::from_utf8(where));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    auto const& trees = tables->magic(version)->talents;
    auto const last = gamedata::last_level(version);
    std::mt19937 dice{1}; // NOLINT(bugprone-random-generator-seed)
    std::size_t learned = 0;
    std::string said; // before the log, that writes in it from a thread of its own
    Priest play{version};
    play.world->remove(1);
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    auto const listener = play.log.add_function({.call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.open();
    for (std::uint8_t class_id = 1; class_id <= 11; ++class_id)
    {
        std::vector<talents::Talent const*> its;
        for (auto const& talent : trees.talents.rows())
            if (trees.is_for(talent, class_id))
                its.push_back(&talent);
        if (its.empty())
            continue;
        for (int build = 0; build < 12; ++build)
        {
            auto who = Play::character(1, class_id, {}, last);
            who.identity.race = std::array<std::uint8_t, 12>{0, 1, 1, 3, 1, 1, 1, 2, 1, 1, 0, 4}.at(class_id);
            who.rows.character_sheet->spells_given = false;
            play.enter(who);
            play.turn();
            auto const before = play.state_now();
            auto const favourite = its.at(dice() % its.size())->tree;
            for (int i = 0; i < 6000 && play.points() != 0; ++i)
            {
                auto const& one = *its.at(dice() % its.size());
                if (one.tree != favourite && i < 4000)
                    continue;
                play.told.clear();
                play.learn(one.id, static_cast<std::uint32_t>(dice() % 5));
            }
            BOOST_TEST(play.points() == 0U);
            learned += play.own().rows.character_talent.size();
            auto const with = play.state_now();
            play.come_back();
            auto const back = play.state_now();
            BOOST_TEST((back.spells == with.spells), "class " << int{class_id});
            BOOST_TEST((back.modifiers == with.modifiers), "class " << int{class_id});
            BOOST_TEST((back.auras == with.auras), "class " << int{class_id});
            BOOST_TEST((back.fields == with.fields), "class " << int{class_id});
            for (auto const& one : world::modifiers_of(play.map(1), play.entity(1))->totals())
                BOOST_TEST((one.bit < spells::modifier_bits(version) && one.op < spells::modifier_ops(version)));
            play.type(1, ".resettalents");
            auto const after = play.state_now();
            BOOST_TEST((after.spells == before.spells), "class " << int{class_id});
            BOOST_TEST((after.skills == before.skills), "class " << int{class_id});
            BOOST_TEST((after.modifiers == before.modifiers), "class " << int{class_id});
            BOOST_TEST((after.auras == before.auras), "class " << int{class_id});
            for (auto const& [index, value] : before.fields)
                BOOST_TEST((after.fields.contains(index) && after.fields.at(index) == value), "class " << int{class_id} << ", field " << index);
            play.world->remove(1);
        }
    }
    play.log.remove(listener);
    BOOST_TEST_MESSAGE(std::format("{}: {} talents learned and forgotten; {} do nothing yet, or not all", link::to_string(version), learned,
        std::ranges::count(said, '\n')));
    if (std::getenv("CM_REAL_DETAILS") != nullptr)
        BOOST_TEST_MESSAGE(said);
}

BOOST_AUTO_TEST_SUITE_END()
