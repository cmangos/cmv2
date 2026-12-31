// SPDX-License-Identifier: MIT
// What two players saw go wrong in a duel with the real clients, by the rows of these clients, when CM_REAL_CLIENT_DATA says where cm_extract wrote them.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Auras.h"
#include "map/world/AuraRules.h"
#include "map/world/ComboPoints.h"
#include "map/world/Happenings.h"
#include "map/world/Recoveries.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <mutex>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace cm::map::test::real_duel
{

inline constexpr std::uint8_t paladin = 2;
inline constexpr std::uint8_t rogue = 4;
inline constexpr std::uint8_t death_knight = 6;
inline constexpr std::uint8_t druid = 11;

inline constexpr std::uint32_t cat_form = 768;
inline constexpr std::uint32_t frenzied_regeneration = 22842;
inline constexpr std::uint32_t dispel_magic = 988;
inline constexpr std::uint32_t renew = 139;
inline constexpr std::uint32_t divine_shield = 642;
inline constexpr std::uint32_t blessing_of_might = 19740;
inline constexpr std::uint32_t frostbite = 12494;
inline constexpr std::uint32_t slice_and_dice = 5171;
inline constexpr std::uint32_t sinister_strike = 1752;
inline constexpr std::uint32_t unbreakable_armor = 51271;
inline constexpr std::uint32_t fortitude = 1243;

inline std::shared_ptr<Tables> real_tables(Expansion version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return nullptr;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    return tables;
}

// 1 and 2 fight, 3 looks on. All that 1 needs, it has.
class RealDuel
{
public:
    RealDuel(Expansion version, std::shared_ptr<Tables> const& tables, std::uint8_t class_of_1, std::vector<std::uint32_t> spells, std::uint8_t class_of_2 = priest) : play(version)
    {
        play.shared_tables = tables;
        play.log.add_function({.pattern = "%v", .channels = {}, .call = [this](cm::log::Level, std::string_view line) {
            std::scoped_lock const lock{guard};
            said += line;
        }});
        tables->set_item_cards(version, gamedata::ItemCards::parse("900000\tHeld\t\titem_class=2 item_subclass=7 inventory_type=13 max_durability=100 delay_ms=2000\n").value());
        play.open();
        spells.push_back(id::duel);
        std::uint8_t const level = version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80;
        auto who = Play::character(1, class_of_1, spells, level);
        who.rows.character_sheet->outfit_given = true;
        link::msg::gen::ItemRow row;
        row.item_id = 1000;
        row.slot = 15;
        row.entry = 900'000;
        row.stack_count = 1;
        row.durability = 100;
        who.rows.item.push_back(row);
        play.enter(std::move(who));
        play.enter(2, class_of_2, {}, level, home_x + 3);
        play.enter(3, priest, {}, level, home_x + 6);
        play.turn();
        play.cast(1, id::duel, 2);
        play.turn();
        auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        play.wait(3100ms);
        BOOST_TEST_REQUIRE(world::may_strike(map(), play.entity(1), play.entity(2)));
        world::cooldowns_of(map(), play.entity(1)).clear_all();
        play.told.clear();
    }
    world::MapCopy& map() { return play.map(1); }
    // Something it has already, for a minute.
    void has(Guid who, std::uint32_t spell, Guid by, bool harmful = false)
    {
        auto const& its = *world::spell_of(map(), spell);
        world::put_aura(map(), play.entity(who), {.spell = its, .caster = by, .level = 60, .effects = world::aura_effects(its), .harmful = harmful, .lasts = 60s});
        world::settle(map(), play.entity(who));
    }
    [[nodiscard]] world::Aura const* aura(Guid who, std::uint32_t spell)
    {
        auto const& all = map().registry().get<world::Auras>(play.entity(who)).all;
        auto const at = std::ranges::find(all, spell, &world::Aura::spell);
        return at == all.end() ? nullptr : &*at;
    }
    // Of this spell, what 3 was told.
    [[nodiscard]] std::vector<client::SpellGo> gone(std::uint32_t spell) const
    {
        std::vector<client::SpellGo> out;
        for (auto const& body : play.heard(3, Opcode::SMSG_SPELL_GO))
            if (auto its = client::read_spell_go(body).value(); its.head.spell == spell)
                out.push_back(std::move(its));
        return out;
    }
    [[nodiscard]] std::string log()
    {
        play.log.flush();
        std::scoped_lock const lock{guard};
        return said;
    }

private:
    std::mutex guard; // before the log, that writes from a thread of its own
    std::string said;

public:
    Play play;
};

} // namespace cm::map::test::real_duel

using namespace cm::map::test::real_duel;

BOOST_AUTO_TEST_SUITE(real_duels)

// The third thing this form does names no spell: nothing comes of it.
BOOST_DATA_TEST_CASE(a_druid_becomes_a_cat, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    RealDuel duel{version, tables, druid, {cat_form, frenzied_regeneration}};
    auto& play = duel.play;
    play.cast(1, cat_form);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, duel.log());
    BOOST_TEST(int{world::power_kind(duel.map(), play.entity(1))} == 3);
    auto const* const form = duel.aura(1, cat_form);
    BOOST_TEST_REQUIRE(form != nullptr);
    BOOST_TEST(int{form->laid} == 7); // its client is told of the three
    BOOST_TEST(form->periods == (std::array<std::uint32_t, 3>{}), boost::test_tools::per_element()); // nothing to do every five seconds
    // What gives life for rage, a second at a time, names none either, but holds how much: a script does it. Never as if it were nothing.
    duel.map().registry().get<world::Auras>(play.entity(1)).form = 5;
    duel.map().set(play.entity(1), Field::UNIT_FIELD_POWER2, 1000, {});
    play.wait(2s);
    play.told.clear();
    play.cast(1, frenzied_regeneration);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
    BOOST_TEST(duel.log().contains("the spell 22842 (Frenzied Regeneration) is refused"));
    BOOST_TEST(duel.aura(1, frenzied_regeneration) == nullptr);
}

// 3.3.5a's client reads the runes within what follows the power that is left, and nowhere else.
BOOST_AUTO_TEST_CASE(the_runes_are_told_with_the_power)
{
    auto const tables = real_tables(Expansion::wotlk);
    if (!tables)
        return;
    RealDuel duel{Expansion::wotlk, tables, death_knight, {unbreakable_armor}};
    duel.play.cast(1, unbreakable_armor);
    BOOST_TEST_REQUIRE(duel.play.refused(1) == -1, duel.log());
    auto const gone = duel.gone(unbreakable_armor);
    BOOST_TEST_REQUIRE(gone.size() == 1U);
    BOOST_TEST_REQUIRE(gone[0].runes.has_value());
    BOOST_TEST(int{gone[0].runes->before} == 63);
    BOOST_TEST(int{gone[0].runes->after} != 63);
    BOOST_TEST((gone[0].head.flags & 0x200800U) == 0x200800U);
    BOOST_TEST(gone[0].power_left.value_or(1) == 0U);
}

// What is for anyone harms an enemy: it does not go through what keeps him from harm, it may miss, and they fight.
BOOST_DATA_TEST_CASE(a_dispel_on_an_enemy, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    bool const wotlk = version == Expansion::wotlk;
    RealDuel duel{version, tables, priest, {dispel_magic, renew}, paladin};
    auto& play = duel.play;
    auto const with_mana = [&] {
        duel.map().set(play.entity(1), Field::UNIT_FIELD_POWER1, 3000, {});
        world::cooldowns_of(duel.map(), play.entity(1)).clear_all();
        play.told.clear();
    };
    std::vector<bool> harmful;
    auto const receipt = world::listen<world::SpellGone>(duel.map(), [&](world::MapCopy&, world::SpellGone const& it) { harmful.push_back(it.harmful); });
    // On a friend: it helps, whatever the dice say.
    duel.has(3, fortitude, 1);
    duel.has(3, 589, 2, true); // Shadow Word: Pain
    with_mana();
    play.dice(1, {0.0F, 0.0F, 0.0F});
    play.cast(1, dispel_magic, 3);
    play.turn(2);
    BOOST_TEST(play.refused(1) == -1, duel.log());
    BOOST_TEST(duel.aura(3, 589) == nullptr);
    BOOST_TEST(duel.aura(3, fortitude) != nullptr);
    BOOST_TEST(!world::in_combat(duel.map(), play.entity(1)));
    with_mana();
    play.cast(1, renew, 3);
    play.turn(2);
    BOOST_TEST(play.refused(1) == -1, duel.log());
    BOOST_TEST(duel.aura(3, renew) != nullptr);
    BOOST_TEST(!world::in_combat(duel.map(), play.entity(1)));
    BOOST_TEST(!harmful.empty());
    BOOST_TEST(!std::ranges::contains(harmful, true));

    // The bubble holds.
    harmful.clear();
    duel.has(2, blessing_of_might, 2);
    duel.has(2, divine_shield, 2);
    with_mana();
    play.cast(1, dispel_magic, 2);
    play.turn(2);
    BOOST_TEST(duel.aura(2, blessing_of_might) != nullptr);
    BOOST_TEST(duel.aura(2, divine_shield) != nullptr);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLDISPELLOG).empty());
    auto gone = duel.gone(dispel_magic);
    BOOST_TEST_REQUIRE(gone.size() == 1U, "refused: " << play.refused(1));
    BOOST_TEST_REQUIRE(gone[0].misses.size() == 1U);
    BOOST_TEST((gone[0].misses[0].why == client::Miss::immune));
    BOOST_TEST(harmful == std::vector{true}, boost::test_tools::per_element());

    // Without it: it may miss, and else takes one away.
    world::remove_auras_of(duel.map(), play.entity(2), divine_shield);
    world::settle(duel.map(), play.entity(2));
    with_mana();
    play.dice(1, {0.0F});
    play.cast(1, dispel_magic, 2);
    play.turn(2);
    gone = duel.gone(dispel_magic);
    BOOST_TEST_REQUIRE(gone.size() == 1U, "refused: " << play.refused(1));
    BOOST_TEST_REQUIRE(gone[0].misses.size() == 1U);
    BOOST_TEST((gone[0].misses[0].why == (wotlk ? client::Miss::missed : client::Miss::resisted)));
    BOOST_TEST(duel.aura(2, blessing_of_might) != nullptr);
    with_mana();
    play.cast(1, dispel_magic, 2);
    play.turn(2);
    BOOST_TEST(duel.aura(2, blessing_of_might) == nullptr);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLDISPELLOG).size() == 1U);
    BOOST_TEST(world::in_combat(duel.map(), play.entity(1)));
    BOOST_TEST(world::in_combat(duel.map(), play.entity(2)));
}

// Shown as harm, or as help: by those of its effects that are on this one, and by who cast it when they are for anyone.
BOOST_DATA_TEST_CASE(what_is_shown_as_harm, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    auto const& spells = tables->magic(version)->spells;
    auto const harms = [&](std::uint32_t spell, std::uint8_t effects, bool an_enemy = false) { return world::aura_harms(*spells.find(spell), effects, an_enemy); };
    constexpr std::uint32_t beast_lore = 1462;
    constexpr std::uint32_t arcane_missiles = 5143;
    constexpr std::uint32_t consecration = 26573;
    BOOST_TEST(harms(beast_lore, 1, true));
    BOOST_TEST(!harms(beast_lore, 1));
    BOOST_TEST(!harms(arcane_missiles, version == Expansion::classic ? 1 : 2)); // what its caster has of it
    BOOST_TEST(harms(consecration, 1));     // what is on the ground
    BOOST_TEST(harms(589, 1));              // Shadow Word: Pain
    BOOST_TEST(!harms(renew, 1, true));
    BOOST_TEST(!harms(12289, 1)); // Improved Hamstring: a passive is its own
    BOOST_TEST(harms(frostbite, 1));
    BOOST_TEST(world::harms(*spells.find(dispel_magic), true));
    BOOST_TEST(!world::harms(*spells.find(dispel_magic), false));
    BOOST_TEST(!world::harms(*spells.find(renew), true));
    BOOST_TEST(world::harms(*spells.find(slice_and_dice), true)); // sent on an enemy all the same
}

// Its first effect, on whom it is cast, lays nothing: what it gives to its caster is no harm.
BOOST_DATA_TEST_CASE(slice_and_dice_helps_its_caster, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    RealDuel duel{version, tables, rogue, {slice_and_dice}};
    auto& play = duel.play;
    duel.map().set(play.entity(1), Field::UNIT_FIELD_POWER4, 100, {});
    world::win_combo_points(duel.map(), play.entity(1), play.entity(2), 3, *world::spell_of(duel.map(), slice_and_dice));
    play.cast(1, slice_and_dice, 2);
    play.turn(2);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, duel.log());
    auto const* const its = duel.aura(1, slice_and_dice);
    BOOST_TEST_REQUIRE(its != nullptr);
    BOOST_TEST(!its->harmful);
    BOOST_TEST(int{its->slot} < int{client::buff_slots()});
    if (version == Expansion::wotlk)
    {
        auto const told = play.heard(3, Opcode::SMSG_AURA_UPDATE);
        BOOST_TEST_REQUIRE(!told.empty());
        BOOST_TEST((int{told.back().at(7)} & 0x90) == 0x10); // a packed GUID of one byte, its slot, its spell, then its flags
    }
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, slice_and_dice);
    BOOST_TEST(duel.aura(1, slice_and_dice) == nullptr);
}

// 3.3.5a's energy runs all the time, and is told as it is when it is spent. Before, twenty at once.
BOOST_DATA_TEST_CASE(energy_as_it_is_when_it_is_spent, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    bool const wotlk = version == Expansion::wotlk;
    RealDuel duel{version, tables, rogue, {sinister_strike}};
    auto& play = duel.play;
    auto const energy = [&] { return world::power_now(duel.map(), play.entity(1), 3); };
    auto const set = [&](std::uint32_t value) { world::change_power(duel.map(), play.entity(1), 3, std::int64_t{value} - energy()); };
    set(0);
    for (int turns = 0; turns < 25 && play.field(1, Field::UNIT_FIELD_POWER4) == 0; ++turns) // until it has just come back
        play.turn();
    BOOST_TEST_REQUIRE(play.field(1, Field::UNIT_FIELD_POWER4) != 0U);
    set(20);
    play.told.clear();
    play.wait(1500ms);
    BOOST_TEST(energy() == (wotlk ? 35U : 20U));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER4) == 20U); // nobody is told of it yet
    BOOST_TEST(play.heard(1, Opcode::SMSG_POWER_UPDATE).empty());
    play.turn(5);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER4) == 40U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_POWER_UPDATE).empty());
    // Forty five of a strike: what is there pays for it a second later.
    play.wait(1s);
    play.cast(1, sinister_strike, 2);
    auto const refused = play.refused(1);
    if (!wotlk)
    {
        BOOST_TEST(refused == play.number(spells::CastResult::no_power));
        return;
    }
    BOOST_TEST_REQUIRE(refused == -1, duel.log());
    auto const gone = duel.gone(sinister_strike);
    BOOST_TEST_REQUIRE(gone.size() == 1U);
    BOOST_TEST(gone[0].power_left.value_or(99) == 5U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER4) == 5U);
    // The end of the two seconds gives the rest of them, not all twenty.
    play.wait(1s);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER4) == 15U);
}

// Its mana too, in 3.3.5a: slower for five seconds after a spell, that end when they end.
BOOST_AUTO_TEST_CASE(mana_as_it_is_when_it_is_spent)
{
    auto const tables = real_tables(Expansion::wotlk);
    if (!tables)
        return;
    RealDuel duel{Expansion::wotlk, tables, priest, {fortitude}};
    auto& play = duel.play;
    auto const mana = [&] { return world::power_now(duel.map(), play.entity(1), 0); };
    auto const a_second = double{world::stats_of(duel.map(), play.entity(1))->mana_regen};
    auto const slowly = double{world::stats_of(duel.map(), play.entity(1))->mana_regen_casting};
    BOOST_TEST_REQUIRE(a_second > 5);
    BOOST_TEST_REQUIRE(slowly < a_second / 2);
    world::change_power(duel.map(), play.entity(1), 0, 2500 - std::int64_t{mana()});
    play.wait(1100ms);
    auto const before = mana();
    BOOST_TEST(std::abs(before - 2500 - 1.1 * a_second) <= 1.01, before);
    play.cast(1, fortitude, 3);
    BOOST_TEST_REQUIRE(play.refused(1) == -1, duel.log());
    auto const left = duel.gone(fortitude).at(0).power_left.value_or(0);
    BOOST_TEST(left == mana());
    BOOST_TEST(left == play.field(1, Field::UNIT_FIELD_POWER1));
    auto const cost = before - left;
    BOOST_TEST(cost > 50U);
    play.wait(5500ms);
    BOOST_TEST(std::abs(mana() - left - (5 * slowly) - (0.5 * a_second)) <= 1.01, mana());
}

// 2.4.3's client keeps the time of an aura it was told of, until it is told that it is over: to who cast it, before it is seen to go.
BOOST_AUTO_TEST_CASE(the_time_of_an_aura_that_is_over)
{
    auto const tables = real_tables(Expansion::tbc);
    if (!tables)
        return;
    RealDuel duel{Expansion::tbc, tables, priest, {fortitude, renew}};
    auto& play = duel.play;
    auto const cast = [&](std::uint32_t spell) {
        duel.map().set(play.entity(1), Field::UNIT_FIELD_POWER1, 3000, {});
        play.wait(1600ms);
        play.told.clear();
        play.cast(1, spell, 3);
        play.turn();
        BOOST_TEST(play.refused(1) == -1, duel.log());
    };
    // Of these, what this one was told, in their order; its fields too.
    auto const story = [&](Guid who) {
        std::string out;
        for (auto const& one : play.told)
            if (one.session == 100 + who && (one.opcode == Opcode::SMSG_CLEAR_EXTRA_AURA_INFO || one.opcode == Opcode::SMSG_SET_EXTRA_AURA_INFO ||
                                                one.opcode == Opcode::SMSG_SET_EXTRA_AURA_INFO_NEED_UPDATE || one.opcode == Opcode::SMSG_SPELL_GO || one.opcode == Opcode::SMSG_UPDATE_OBJECT))
                out += std::string{client::to_string(one.opcode).substr(5)} + " ";
        return out;
    };
    cast(renew);
    BOOST_TEST(!story(1).contains("CLEAR"));
    BOOST_TEST(story(1).contains("SET_EXTRA_AURA_INFO "));
    cast(renew); // again, while it is there
    BOOST_TEST(story(1).contains("CLEAR_EXTRA_AURA_INFO SET_EXTRA_AURA_INFO "));
    BOOST_TEST(!story(1).contains("NEED_UPDATE"));
    play.told.clear();
    play.cancel(3, Opcode::CMSG_CANCEL_AURA, renew);
    play.turn();
    BOOST_TEST(story(1) == "CLEAR_EXTRA_AURA_INFO UPDATE_OBJECT ");
    BOOST_TEST((play.heard(1, Opcode::SMSG_CLEAR_EXTRA_AURA_INFO).at(0) == client::write_clear_extra_aura_info(3, renew)));
    BOOST_TEST(!story(3).contains("CLEAR")); // it did not cast it
}

BOOST_AUTO_TEST_SUITE_END()
