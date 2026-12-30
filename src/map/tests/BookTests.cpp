// SPDX-License-Identifier: MIT
// What a player knows, its bar, its home: given once, changed, kept, told at each arrival.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Auras.h"
#include "map/world/Book.h"
#include "map/world/Travel.h"

#include <cstring>
#include <format>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
namespace gen = link::msg::gen;
namespace type = client::action_type;

namespace
{

// The spells of SMSG_INITIAL_SPELLS, and how many recoveries follow.
struct BookTold
{
    std::vector<std::uint32_t> spells;
    std::uint16_t cooldowns = 0;
};
BookTold book_of(Bytes const& body, Expansion version)
{
    BookTold out;
    std::size_t at = 1;
    auto const u16 = [&] {
        auto const value = static_cast<std::uint16_t>(body.at(at) | body.at(at + 1) << 8);
        at += 2;
        return value;
    };
    auto const count = u16();
    for (int i = 0; i < count; ++i)
    {
        std::uint32_t spell = u16();
        if (version == Expansion::wotlk)
            spell |= std::uint32_t{u16()} << 16U;
        u16();
        out.spells.push_back(spell);
    }
    out.cooldowns = u16();
    return out;
}

std::uint32_t button_of(Bytes const& body, Expansion version, std::size_t button)
{
    std::uint32_t out = 0;
    std::memcpy(&out, body.data() + (version == Expansion::wotlk ? 1 : 0) + 4 * button, 4);
    return out;
}

std::string skills(Character const& who)
{
    std::string out;
    for (auto const& row : who.rows.character_skill)
        out += std::format("{}:{}/{} ", row.skill_id, row.skill_value, row.skill_max);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(book)

BOOST_DATA_TEST_CASE(a_new_character_is_given_what_it_is_born_with_once, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {}, 1);
    who.rows.character_sheet->spells_given = false;
    play.enter(who);
    auto const first = play.state(1);
    BOOST_TEST(first.rows.character_sheet->spells_given);
    BOOST_TEST(skills(first) == "26:5/5 95:1/5 162:1/5 ");
    auto const told = book_of(play.heard(1, Opcode::SMSG_INITIAL_SPELLS).at(0), version);
    BOOST_TEST(told.spells == (std::vector<std::uint32_t>{id::strike, id::battle_stance}), boost::test_tools::per_element());
    // Its client shows its skills: the number, then what they are worth.
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 0) == 26U);
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 1) == 0x00050005U);
    BOOST_TEST(play.word(1, Field::PLAYER_SKILL_INFO_1_1, 4) == 0x00050001U);
    BOOST_TEST(play.field(1, Field::PLAYER_CHARACTER_POINTS2) == 2U);

    // Not a second time, whatever it did of them.
    play.type(1, ".unlearn 78");
    auto again = play.state(1);
    play.world->remove(1);
    play.enter(again);
    BOOST_TEST(play.state(1).rows.character_spell.size() == 1U);
}

BOOST_DATA_TEST_CASE(a_new_character_finds_its_bar_filled_once, each_version, version)
{
    Play play{version};
    auto who = Play::character(1, warrior, {}, 1);
    who.rows.character_sheet->spells_given = false;
    play.enter(who);
    // 78, that it knows, twice, and an item; not 99999, that it does not know.
    auto const buttons = [&] {
        std::string out;
        auto bar = play.state(1).rows.character_action;
        std::ranges::sort(bar, {}, &gen::CharacterActionRow::button);
        for (auto const& one : bar)
            out += std::format("{}:{}/{} ", one.button, one.action_id, one.action_type);
        return out;
    };
    BOOST_TEST(buttons() == "0:78/0 72:78/0 83:117/128 ");
    auto const told = play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(0);
    std::size_t const head = version == Expansion::wotlk ? 1 : 0;
    BOOST_TEST(told.at(head) == 78);
    BOOST_TEST(told.at(head + (83 * 4)) == 117);
    BOOST_TEST(told.at(head + (83 * 4) + 3) == 128);

    // Emptied by its player, it stays so.
    auto again = play.state(1);
    again.rows.character_action.clear();
    play.world->remove(1);
    play.enter(again);
    BOOST_TEST(buttons().empty());
}

// The rules of its realm, as they are when it comes; who plays already is told at once what its level takes now.
BOOST_DATA_TEST_CASE(a_realm_may_have_other_rules, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {}, 10);
    auto const original = play.field(1, Field::PLAYER_NEXT_LEVEL_XP);
    BOOST_TEST(original == rules::original_game(version).base->experience(10));
    auto const game = std::to_string(static_cast<int>(version));
    std::vector<rules::Change> const changed{{.cell = {"experience", game + "/10", "experience"}, .realm = 0, .how = rules::How::multiplies, .value = 0.5, .by = {}, .at = 0},
        {.cell = {"start_button", game + "/1/1/20", "is_item"}, .realm = 0, .how = rules::How::sets, .value = 0, .by = {}, .at = 0},
        {.cell = {"start_button", game + "/1/1/20", "action"}, .realm = 0, .how = rules::How::sets, .value = 78, .by = {}, .at = 0}};
    play.world->set_game(std::make_shared<rules::Game const>(rules::game_of(rules::the_originals(), changed, 1, version)));
    play.turn();
    BOOST_TEST(play.field(1, Field::PLAYER_NEXT_LEVEL_XP) == (original + 1) / 2);
    auto who = Play::character(2, warrior, {}, 1);
    who.rows.character_sheet->spells_given = false;
    play.enter(who);
    auto const bar = play.state(2).rows.character_action;
    BOOST_TEST(std::ranges::contains(bar, std::int16_t{20}, &gen::CharacterActionRow::button));
    BOOST_TEST(play.state(2).rows.character_sheet->home_x.value() != -8900); // of the game, no longer of the tables of the test
}

BOOST_DATA_TEST_CASE(what_it_knows_is_told_before_it_is_made, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::lesser_heal, id::plate, 70'000}); // the last is past what the older clients count
    BOOST_TEST(book_of(play.heard(1, Opcode::SMSG_INITIAL_SPELLS).at(0), version).spells.size() == (version == Expansion::wotlk ? 3U : 2U));
    auto const find = [&](Opcode opcode) { return std::ranges::find(play.told, opcode, &Told::opcode) - play.told.begin(); };
    BOOST_TEST(find(Opcode::SMSG_SET_PROFICIENCY) < find(Opcode::SMSG_INITIAL_SPELLS));
    BOOST_TEST(find(Opcode::SMSG_INITIAL_SPELLS) < find(Opcode::SMSG_ACTION_BUTTONS));
    BOOST_TEST(find(Opcode::SMSG_ACTION_BUTTONS) < find(Opcode::SMSG_UPDATE_OBJECT));
    BOOST_TEST((play.heard(1, Opcode::SMSG_SET_PROFICIENCY) == std::vector<Bytes>{{4, 0x10, 0, 0, 0}}));
    BOOST_TEST(play.heard(1, Opcode::SMSG_LEARNED_SPELL).empty());
}

BOOST_DATA_TEST_CASE(a_spell_learnt_and_forgotten, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::lesser_heal});
    play.turn();
    play.told.clear();
    play.type(1, ".learn 1243");
    auto const learnt = play.heard(1, Opcode::SMSG_LEARNED_SPELL);
    BOOST_TEST_REQUIRE(learnt.size() == 1U);
    BOOST_TEST((learnt[0] == (version == Expansion::wotlk ? Bytes{0xDB, 4, 0, 0, 0, 0} : Bytes{0xDB, 4, 0, 0})));
    BOOST_TEST(skills(play.state(1)) == "613:50/50 "); // its skill comes with its first spell
    BOOST_TEST(play.lines(1).back() == "You know Power Word: Fortitude (1243).");
    play.type(1, ".learn 1243");
    BOOST_TEST(play.lines(1).back() == "You know it already.");
    play.type(1, ".learn 4242");
    BOOST_TEST(play.lines(1).back() == "There is no such spell.");
    play.type(1, ".learn");
    play.type(1, ".learn x");
    play.type(1, ".learn 1 2");
    BOOST_TEST(play.lines(1).back() == ".learn the number of a spell");
    BOOST_TEST(play.heard(1, Opcode::SMSG_LEARNED_SPELL).size() == 1U);

    // What lets it wear something is told at once.
    play.type(1, ".learn 750");
    BOOST_TEST(play.heard(1, Opcode::SMSG_SET_PROFICIENCY).size() == 2U);

    play.type(1, ".unlearn 1243");
    BOOST_TEST(play.heard(1, Opcode::SMSG_REMOVED_SPELL).size() == 1U);
    play.type(1, ".unlearn 1243");
    BOOST_TEST(play.lines(1).back() == "You did not know it.");
    BOOST_TEST(play.state(1).rows.character_spell.size() == 2U);
}

BOOST_DATA_TEST_CASE(a_better_rank_takes_the_place_of_the_one_before, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {id::strike});
    play.told.clear();
    play.type(1, ".learn 284");
    BOOST_TEST(play.heard(1, Opcode::SMSG_SUPERCEDED_SPELL).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LEARNED_SPELL).empty());
    BOOST_TEST(!world::knows(play.map(1), play.entity(1), id::strike));
    // At its next entry, the better one alone is in its book.
    auto const kept = play.state(1);
    BOOST_TEST(kept.rows.character_spell.size() == 2U);
    play.told.clear();
    play.enter(kept);
    BOOST_TEST(book_of(play.heard(1, Opcode::SMSG_INITIAL_SPELLS).at(0), version).spells == std::vector<std::uint32_t>{id::strike_2}, boost::test_tools::per_element());
    play.type(1, ".unlearn 284");
    BOOST_TEST(world::knows(play.map(1), play.entity(1), id::strike));
}

BOOST_DATA_TEST_CASE(without_the_clients_data_nothing_is_given_nor_lost, each_version, version)
{
    Play play{version, Play::With::no_client_data};
    auto who = Play::character(1, warrior, {id::strike, 77777}, 1);
    who.rows.character_sheet->spells_given = false;
    who.rows.character_aura.push_back({.aura_index = 3, .spell_id = 71, .caster_guid = 0, .item_id = {}});
    who.rows.character_aura_effect.push_back({.aura_index = 3, .effect_index = 0, .base_points = 5});
    play.enter(who);
    play.cast(1, id::strike);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
    play.type(1, ".learn 71");
    BOOST_TEST(play.lines(1).back().contains("cm extract"));
    play.turn(30);
    auto const kept = play.state(1);
    BOOST_TEST(!kept.rows.character_sheet->spells_given); // it will be, the day they are there
    BOOST_TEST((kept.rows.character_spell == who.rows.character_spell));
    BOOST_TEST((kept.rows.character_aura == who.rows.character_aura));
    BOOST_TEST((kept.rows.character_aura_effect == who.rows.character_aura_effect));
}

BOOST_DATA_TEST_CASE(its_home_is_where_its_race_begins_until_it_has_another, each_version, version)
{
    Play play{version};
    play.enter(1, priest);
    auto const sheet = play.state(1).rows.character_sheet.value();
    BOOST_TEST(sheet.home_map_id.value() == 0);
    BOOST_TEST(sheet.home_x.value() == -8900);
    BOOST_TEST(sheet.home_zone_id.value() == 9); // the area, not the zone
    float x = 0;
    std::memcpy(&x, play.heard(1, Opcode::SMSG_BINDPOINTUPDATE).at(0).data(), 4);
    BOOST_TEST(x == -8900);
    auto who = Play::character(2, priest);
    who.rows.character_sheet->home_map_id = 0;
    who.rows.character_sheet->home_x = 5;
    who.rows.character_sheet->home_y = 6;
    who.rows.character_sheet->home_z = 7;
    play.enter(who);
    BOOST_TEST(play.state(2).rows.character_sheet->home_x.value() == 5);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(bar)

namespace
{

Character with_a_bar()
{
    auto who = Play::character(1, warrior, {id::strike, id::battle_stance});
    who.rows.character_action = {{.spec = 0, .button = 0, .action_id = id::strike, .action_type = type::spell},
        {.spec = 0, .button = 11, .action_id = 117, .action_type = type::item}, {.spec = 1, .button = 3, .action_id = id::strike, .action_type = type::spell}};
    who.rows.character_spell.push_back({.spell_id = id::strike_2, .active = true, .disabled = true});
    return who;
}

void set(Play& play, std::uint8_t button, std::uint32_t action, std::uint8_t kind)
{
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, client::write_set_action_button({.button = button, .action = action, .type = kind}));
}

} // namespace

BOOST_DATA_TEST_CASE(a_button_changed_is_kept_and_told_at_the_next_entry, each_version, version)
{
    Play play{version};
    play.enter(with_a_bar());
    set(play, 5, id::strike, type::spell);
    set(play, 6, 12, type::macro);
    set(play, 7, 1, type::character_macro);
    set(play, 11, 4540, type::item);
    set(play, 0, 0, type::spell); // emptied
    auto const kept = play.state(1);
    play.told.clear();
    play.enter(kept);
    auto const bar = play.heard(1, Opcode::SMSG_ACTION_BUTTONS).at(0);
    BOOST_TEST(button_of(bar, version, 0) == 0U);
    BOOST_TEST(button_of(bar, version, 5) == id::strike);
    BOOST_TEST(button_of(bar, version, 6) == (12U | 0x40U << 24U));
    BOOST_TEST(button_of(bar, version, 7) == (1U | 0x41U << 24U));
    BOOST_TEST(button_of(bar, version, 11) == (4540U | 0x80U << 24U));
    BOOST_TEST(button_of(bar, version, 3) == 0U); // of its other talents, and kept
    BOOST_TEST(std::ranges::any_of(play.state(1).rows.character_action, [](auto const& row) { return row.spec == 1 && row.button == 3; }));
}

BOOST_DATA_TEST_CASE(what_no_honest_client_sends_changes_nothing, each_version, version)
{
    Play play{version};
    play.enter(with_a_bar());
    auto const before = play.state(1).rows.character_action;
    set(play, 144, id::strike, type::spell); // past any bar
    set(play, 255, 0, type::spell);
    set(play, 1, id::strike, 0x10); // no such type
    set(play, 1, 0, type::item);
    set(play, 1, id::fireball, type::spell); // not known
    set(play, 1, id::strike_2, type::spell); // put aside
    set(play, 0, 0xFFFFFF, type::spell);
    set(play, 2, 0, type::spell); // empty already
    set(play, 11, 117, type::item); // as it is
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON);
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, {1, 78, 0, 0});
    play.say(1, Opcode::CMSG_SET_ACTION_BUTTON, Bytes(4000, 0));
    for (auto const& body : {Bytes{}, Bytes{0x10}, Bytes{0xFF}, Bytes{1, 1}})
        play.say(1, Opcode::CMSG_SET_ACTIONBAR_TOGGLES, body);
    BOOST_TEST((play.state(1).rows.character_action == before));
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_BYTES) == 0U);
}

BOOST_DATA_TEST_CASE(a_flood_of_changes_is_one_row_a_button, each_version, version)
{
    Play play{version};
    play.enter(with_a_bar());
    for (std::uint32_t round = 1; round <= 20; ++round)
        for (std::uint32_t button = 0; button < 256; ++button)
            set(play, static_cast<std::uint8_t>(button), round, type::item);
    auto const bar = play.state(1).rows.character_action;
    BOOST_TEST(bar.size() == client::action_bar_size() + 1); // and that of its other talents
    BOOST_TEST(std::ranges::count(bar, 20, &gen::CharacterActionRow::action_id) == static_cast<std::ptrdiff_t>(client::action_bar_size()));
}

BOOST_DATA_TEST_CASE(the_extra_bars_shown_are_kept_and_shown_again, each_version, version)
{
    Play play{version};
    play.enter(with_a_bar());
    play.say(1, Opcode::CMSG_SET_ACTIONBAR_TOGGLES, {0x0D});
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_BYTES) == 0x000D0000U);
    play.enter(play.state(1));
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_BYTES) == 0x000D0000U);
    play.say(1, Opcode::CMSG_SET_ACTIONBAR_TOGGLES, {0});
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_BYTES) == 0U);
    BOOST_TEST(int{play.state(1).rows.character_sheet->action_bars_shown} == 0);
}

BOOST_AUTO_TEST_SUITE_END()
