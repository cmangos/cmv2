// SPDX-License-Identifier: MIT
// Potions and scrolls with the spells of the clients, when CM_REAL_CLIENT_DATA says where cm_extract wrote them. The cards are ours: the client has none.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Inventory.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint8_t own = 255;
constexpr std::uint32_t minor_healing = 439; // 70 to 90
constexpr std::uint32_t minor_mana = 437;    // 140 to 180
constexpr std::uint32_t of_stamina = 8099;   // a scroll, on a friend
constexpr std::uint32_t of_intellect = 8096;
constexpr char const* cards = "118\tMinor Healing Potion\t\tstackable=5 spell_1=439 spell_charges_1=-1 spell_category_1=4 spell_category_cooldown_ms_1=120000\n"
                              "2455\tMinor Mana Potion\t\tstackable=5 spell_1=437 spell_charges_1=-1 spell_category_1=4 spell_category_cooldown_ms_1=120000\n"
                              "1180\tScroll of Stamina\t\tstackable=5 spell_1=8099 spell_charges_1=-1\n"
                              "955\tScroll of Intellect\t\tstackable=5 spell_1=8096 spell_charges_1=-1\n";

} // namespace

BOOST_AUTO_TEST_SUITE(items_of_the_clients)

BOOST_DATA_TEST_CASE(potions_and_scrolls, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
    Play play{version};
    play.shared_tables = tables;
    play.open();
    auto who = Play::character(1, priest, {}, 20);
    who.rows.character_sheet->outfit_given = true;
    for (auto const& [slot, entry] : {std::pair{23, 118}, std::pair{24, 2455}, std::pair{25, 1180}, std::pair{26, 955}})
    {
        link::msg::gen::ItemRow row;
        row.item_id = 1000 + slot;
        row.slot = static_cast<decltype(row.slot)>(slot);
        row.entry = entry;
        row.stack_count = 3;
        who.rows.item.push_back(row);
    }
    play.enter(std::move(who));
    play.enter(2, priest, {}, 20, home_x + 5);
    play.turn(2);
    auto const use = [&](std::uint8_t slot, std::uint32_t spell, Guid on = 0) {
        client::ItemUse out;
        out.bag = own;
        out.slot = slot;
        for (auto const& item : play.map(1).registry().get<world::Inventory>(play.entity(1)).items)
            if (item.bag == 0 && item.slot == slot)
                out.item = item.guid;
        out.cast.count = 1;
        out.cast.spell = version == Expansion::wotlk ? spell : 0;
        if (on != 0)
        {
            out.cast.targets.mask = client::target_flag::unit;
            out.cast.targets.object = on;
        }
        play.told.clear();
        play.say(1, Opcode::CMSG_USE_ITEM, client::write_use_item(out));
        return play.refused(1);
    };
    auto const left = [&](std::size_t which) { return play.state(1).rows.item.at(which).stack_count; };
    auto const empty = [&] {
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 20, {});
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 20, {});
    };
    using spells::CastResult;
    BOOST_TEST(use(23, minor_healing) == play.number(CastResult::already_at_full_health));
    empty();
    BOOST_TEST(use(23, minor_healing) == -1);
    auto const health = play.field(1, Field::UNIT_FIELD_HEALTH);
    BOOST_TEST((health >= 90U && health <= 110U), health);
    BOOST_TEST(left(0) == 2);
    BOOST_TEST(use(24, minor_mana) == play.number(CastResult::item_not_ready)); // the same two minutes
    BOOST_TEST(left(1) == 3);
    play.wait(121s);
    empty();
    // In a fight: once, in 3.3.5a, however long it lasts.
    auto const fight = [&](int seconds) {
        for (; seconds > 0; --seconds)
        {
            world::fight(play.map(1), play.entity(1), play.entity(2));
            play.wait(1s);
        }
    };
    fight(1);
    BOOST_TEST(use(24, minor_mana) == -1);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) >= 160U);
    fight(125);
    empty();
    BOOST_TEST(use(23, minor_healing) == (version == Expansion::wotlk ? play.number(CastResult::item_not_ready) : -1));
    // Scrolls, on oneself and on another, the two of them at once.
    BOOST_TEST(use(25, of_stamina, 1) == -1);
    BOOST_TEST(use(26, of_intellect, 1) == -1);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), of_stamina));
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), of_intellect));
    BOOST_TEST(use(25, of_stamina, 2) == -1);
    play.turn();
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), of_stamina));
    BOOST_TEST(left(2) == 1);
    BOOST_TEST(left(3) == 2);
}

BOOST_AUTO_TEST_SUITE_END()
