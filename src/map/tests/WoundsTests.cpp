// SPDX-License-Identifier: MIT
// An aura that makes who put it harm its bearer more, with some of its spells: in 3.3.5a alone. On small tables; and a hunter's Serpent Sting, of the real
// client, with CM_REAL_CLIENT_DATA.
#include "map/tests/FightPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/SpellDamage.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t wound = 62200; // a fifth more, of the spells of its family that have the bit 2
constexpr std::uint32_t lash = 62201;  // one of them: 100
constexpr std::uint32_t other = 62202; // not one of them

Magic with_wounds()
{
    constexpr std::uint8_t an_enemy = 6;
    auto magic = small_magic(Expansion::wotlk);
    magic.masks = spells::ClassMasks{Expansion::wotlk};
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::uint32_t bits, Effect const& effect) -> gamedata::Spell& {
        auto& out = all.emplace_back(spell(number, "Of The Test"));
        add(out, effect);
        out.spell_class_set = 11;
        out.spell_class_mask = {bits, 0, 0};
        out.defense_type = 1;
        out.range_index = 5;
        out.duration_index = 30;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    make(wound, 1, {.effect = 6, .target = an_enemy, .amount = 20, .aura = 271, .misc = 127}).effect_spell_class_mask_a = {2, 0, 0};
    make(lash, 2, {.effect = 2, .target = an_enemy, .amount = 100});
    make(other, 4, {.effect = 2, .target = an_enemy, .amount = 100});
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

} // namespace

BOOST_AUTO_TEST_SUITE(wounds)

BOOST_AUTO_TEST_CASE(they_are_deeper_for_who_made_them)
{
    Fight play{Expansion::wotlk, 60};
    play.shared_tables->set_magic(Expansion::wotlk, with_wounds());
    for (Guid const one : {1, 2})
        for (auto const spell : {wound, lash, other})
            world::learn(play.map(one), play.entity(one), spell);
    auto const costs = [&](Guid by, std::uint32_t spell) {
        play.told.clear();
        play.cast(by, spell, 3 - by);
        play.turn();
        auto const all = play.damages(3);
        BOOST_TEST_REQUIRE(all.size() == 1U, play.refused(by));
        return all[0].damage;
    };
    BOOST_TEST(costs(1, lash) == 100U);
    play.cast(1, wound, 2);
    play.turn();
    BOOST_TEST_REQUIRE(world::has_aura(play.map(2), play.entity(2), wound), play.refused(1));
    BOOST_TEST(costs(1, lash) == 120U);
    BOOST_TEST(costs(1, other) == 100U);
    BOOST_TEST(costs(2, lash) == 100U); // it has none of them on the first
    play.cast(2, wound, 1);
    play.turn();
    BOOST_TEST(costs(2, lash) == 120U);
    // By another than who strikes.
    BOOST_TEST(world::damage_taken_from(play.map(2), play.entity(3), play.entity(2), *world::spell_of(play.map(2), lash)) == 1.0);
}

BOOST_AUTO_TEST_CASE(a_serpent_sting)
{
    constexpr std::uint8_t hunter = 3;
    constexpr std::uint32_t sting = 49001; // 242 each 3 s for 15 s, and a fifth of the ranged attack power over them
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), Expansion::wotlk, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    Play play{Expansion::wotlk};
    play.shared_tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    play.shared_tables->set_item_cards(Expansion::wotlk, gamedata::ItemCards::parse("301\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 max_durability=20 delay_ms=2000\n"
                                                                                 "302\tAn arrow\t\titem_class=6 item_subclass=2 inventory_type=24 stackable=1000\n").value());
    play.open();
    auto who = Play::character(1, hunter, {sting, id::duel}, 80);
    who.rows.character_sheet->outfit_given = true;
    who.rows.character_sheet->ammo_entry = 302;
    for (auto const& [slot, entry] : {std::pair{17, 301}, std::pair{24, 302}})
    {
        link::msg::gen::ItemRow row;
        row.item_id = 1000 + slot;
        row.slot = static_cast<decltype(row.slot)>(slot);
        row.entry = entry;
        row.stack_count = 1;
        row.durability = 20;
        who.rows.item.push_back(row);
    }
    play.enter(std::move(who));
    play.enter(2, priest, {}, 80, home_x + 12);
    play.turn(2);
    play.cast(1, id::duel, 2);
    play.turn();
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    play.wait(3100ms);
    auto const power = play.field(1, Field::UNIT_FIELD_RANGED_ATTACK_POWER);
    BOOST_TEST(power > 50U);
    play.told.clear();
    play.cast(1, sting, 2);
    BOOST_TEST_REQUIRE(play.refused(1) == -1);
    play.wait(17s);
    auto const ticks = play.heard(2, Opcode::SMSG_PERIODICAURALOG);
    BOOST_TEST_REQUIRE(ticks.size() == 5U);
    for (auto const& one : ticks)
    {
        auto const damage = client::read_periodic_damage_log(one).value().damage.damage;
        BOOST_TEST(damage == 242 + static_cast<std::uint32_t>(0.04 * power), damage << ", " << power);
    }
}

BOOST_AUTO_TEST_SUITE_END()
