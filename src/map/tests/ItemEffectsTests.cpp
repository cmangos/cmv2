// SPDX-License-Identifier: MIT
// What its items do to who has them: its characteristics follow what it wears, and come back exactly as they were; its hearthstone takes it home.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Inventory.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"

#include <bit>
#include <map>

using namespace cm;
using namespace cm::map::test;
using cm::map::Bytes;
using cm::map::Character;
using items::InventoryError;

namespace
{

constexpr std::uint8_t own = 255;
constexpr char const* cards = "100\tA sword\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=1800 damage_min_1=5 damage_max_1=9 max_durability=20\n"
                              "101\tA hauberk\t\titem_class=4 item_subclass=1 inventory_type=5 armor=40 stat_type_1=7 stat_value_1=6 stat_type_2=4 stat_value_2=5 max_durability=30\n"
                              "102\tA ring\t\titem_class=4 inventory_type=11 spell_1=20262 spell_trigger_1=1\n"
                              "103\tAn heirloom\t\titem_class=4 item_subclass=1 inventory_type=3 armor=1 scaling_stat_distribution=1 scaling_stat_value=1\n"
                              "6948\tHearthstone\t\titem_class=15 max_count=1 spell_1=8690\n"
                              "200\tA potion\t\tstackable=5 spell_1=60004 spell_charges_1=-1\n"
                              "201\tA trinket\t\titem_class=4 inventory_type=12 spell_1=2983 spell_cooldown_ms_1=60000\n"
                              "202\tWhat burns\t\titem_class=15 spell_1=133\n"
                              "204\tRed\t\tstackable=5 spell_1=61403 spell_charges_1=-1 spell_category_1=4 spell_category_cooldown_ms_1=120000 spell_cooldown_ms_1=0\n"
                              "205\tBlue\t\tstackable=5 spell_1=61404 spell_charges_1=-1 spell_category_1=4 spell_category_cooldown_ms_1=120000 spell_cooldown_ms_1=0\n"
                              "206\tThrice\t\titem_class=15 spell_1=60004 spell_charges_1=-3\n"
                              "207\tTwice, and it stays\t\titem_class=15 spell_1=60004 spell_charges_1=2\n"
                              "208\tA scroll\t\titem_class=9 bonding=3 stackable=5 spell_1=1243 spell_charges_1=-1\n"
                              "209\tA slow one\t\titem_class=15 stackable=5 spell_1=8690 spell_charges_1=-1\n"
                              "210\tIts own once used\t\titem_class=15 bonding=3 spell_1=60004\n"
                              "203\tFor the great\t\titem_class=15 spell_1=60004 required_level=60\n";

link::msg::gen::ItemRow row(std::int64_t number, std::uint8_t slot, std::int32_t entry, std::int32_t durability = 20)
{
    link::msg::gen::ItemRow out;
    out.item_id = number;
    out.slot = slot;
    out.entry = entry;
    out.durability = durability;
    return out;
}

struct Wearing
{
    explicit Wearing(Expansion version, std::vector<std::pair<std::uint8_t, std::int32_t>> const& items, std::uint8_t class_id = warrior) : play(version)
    {
        play.shared_tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
        auto who = Play::character(1, class_id);
        who.rows.character_sheet->outfit_given = true;
        for (auto const& [slot, entry] : items)
            who.rows.item.push_back(row(1000 + std::ssize(who.rows.item), slot, entry));
        play.enter(who);
        play.turn();
    }
    // Every field of the player that says what it is worth: not where its items are, nor what is seen of them.
    [[nodiscard]] std::map<std::uint16_t, std::uint32_t> worth()
    {
        std::map<std::uint16_t, std::uint32_t> out;
        auto const slots = client::slot(Field::PLAYER_FIELD_INV_SLOT_HEAD).value().position;
        auto const seen = client::slot(play.version == Expansion::wotlk ? Field::PLAYER_VISIBLE_ITEM_1_ENTRYID : Field::PLAYER_VISIBLE_ITEM_1_CREATOR).value().position;
        for (auto const& one : play.map(1).fields(play.entity(1)).all(true))
            if (one.index < seen || one.index >= slots + 2 * 39)
                out[one.index] = one.value;
        return out;
    }
    void equip(std::uint8_t slot) { play.say(1, Opcode::CMSG_AUTOEQUIP_ITEM, {own, slot}); }
    void take_off(std::uint8_t slot) { play.say(1, Opcode::CMSG_AUTOSTORE_BAG_ITEM, {own, slot, own}); }
    [[nodiscard]] float real(Field field) { return std::bit_cast<float>(play.field(1, field)); }
    void use(std::uint8_t slot, std::uint32_t spell, cm::map::Guid on = 0)
    {
        client::ItemUse use;
        use.bag = own;
        use.slot = slot;
        for (auto const& item : play.map(1).registry().get<cm::map::world::Inventory>(play.entity(1)).items)
            if (item.bag == 0 && item.slot == slot)
                use.item = item.guid;
        use.cast.count = 1;
        use.cast.spell = play.version == Expansion::wotlk ? spell : 0;
        if (on != 0)
        {
            use.cast.targets.mask = client::target_flag::unit;
            use.cast.targets.object = on;
        }
        play.told.clear();
        play.say(1, Opcode::CMSG_USE_ITEM, client::write_use_item(use));
    }
    [[nodiscard]] std::int32_t left(std::int32_t entry) // of a stack
    {
        std::int32_t out = 0;
        for (auto const& one : play.state(1).rows.item)
            out += one.entry == entry ? one.stack_count : 0;
        return out;
    }
    // Why the spell is; "": it is cast.
    [[nodiscard]] std::string why() const
    {
        if (refused() != 0)
            return "item " + std::to_string(refused());
        auto const code = play.refused(1);
        if (code == -1)
            return "";
        for (auto const& one : spells::detail::cast_results)
            if (one.numbers.at(static_cast<std::size_t>(play.version)) == code)
                return std::string{one.name};
        return "?";
    }
    void stack(std::int32_t entry, std::int32_t count)
    {
        auto who = play.state(1);
        for (auto& one : who.rows.item)
            if (one.entry == entry)
                one.stack_count = count;
        play.enter(std::move(who));
        play.turn();
    }
    // Why the item is refused; 0: it is not, as an item.
    [[nodiscard]] int refused() const
    {
        auto const all = play.heard(1, Opcode::SMSG_INVENTORY_CHANGE_FAILURE);
        return all.empty() ? 0 : all.back().at(0);
    }

    Play play;
};

} // namespace

BOOST_AUTO_TEST_SUITE(what_items_do)

BOOST_DATA_TEST_CASE(what_is_put_on_counts_and_what_is_taken_off_does_not, each_version, version)
{
    Wearing its{version, {{23, 100}, {24, 101}, {25, 102}}};
    auto& play = its.play;
    auto const before = its.worth();
    auto const armour = play.field(1, Field::UNIT_FIELD_RESISTANCES);
    auto const strength = play.field(1, Field::UNIT_FIELD_STAT0);
    auto const health = play.field(1, Field::UNIT_FIELD_MAXHEALTH);
    auto const least = its.real(Field::UNIT_FIELD_MINDAMAGE);
    BOOST_TEST(least > 0);

    its.equip(23);
    // Bare hands: 1 every 2 seconds; the sword: 5 every 1.8. The rest is its attack power, for as long as a blow takes.
    BOOST_TEST(its.real(Field::UNIT_FIELD_MINDAMAGE) == 5 + (least - 1) * 0.9F, boost::test_tools::tolerance(0.001F));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == 1800U);
    its.equip(24);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_RESISTANCES) == armour + 40);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_STAT0) == strength + 5);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) == health + 60); // six of stamina
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == health);        // it heals from there
    its.equip(25);
    BOOST_TEST(cm::map::world::has_aura(play.map(1), play.entity(1), id::great_strength)); // 10 % of its stamina
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MAXHEALTH) > health + 60);

    // It comes back with it all, whole; and from another map.
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, play.field(1, Field::UNIT_FIELD_MAXHEALTH), {});
    play.turn();
    auto const dressed = its.worth();
    auto const kept = play.state(1);
    play.enter(kept);
    BOOST_TEST((its.worth() == dressed));
    play.type(1, ".go 1 2 3 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_RESISTANCES) == armour + 40);

    its.take_off(10);
    its.take_off(4);
    its.take_off(15);
    BOOST_TEST((its.worth() == before));
    BOOST_TEST(!cm::map::world::has_aura(play.map(1), play.entity(1), id::great_strength));
}

// Broken, it is worn and gives nothing.
BOOST_DATA_TEST_CASE(what_is_broken_gives_nothing, each_version, version)
{
    Wearing its{version, {}};
    auto const armour = its.play.field(1, Field::UNIT_FIELD_RESISTANCES);
    auto who = its.play.state(1);
    who.rows.item.push_back(row(1000, 4, 101, 0));
    its.play.enter(who);
    BOOST_TEST(its.play.field(1, Field::UNIT_FIELD_RESISTANCES) == armour);
}

// 3.3.5a: an heirloom grows with who wears it.
BOOST_AUTO_TEST_CASE(an_heirloom_has_the_numbers_of_its_level)
{
    Wearing its{Expansion::wotlk, {}};
    auto& play = its.play;
    cm::map::Growth growth{gamedata::BaseStats::read(CM_TABLES, Expansion::wotlk).value(), gamedata::StatTables::without_client(Expansion::wotlk)};
    growth.items.emplace();
    growth.items->version = Expansion::wotlk;
    gamedata::ScalingBonuses bonus{.id = 1, .last_level = 80};
    bonus.kinds.fill(-1);
    bonus.kinds[0] = 4; // strength
    bonus.shares[0] = 10'000;
    growth.items->scaling_bonuses = gamedata::Table{std::vector{bonus}};
    growth.items->scaling_points = gamedata::Table<gamedata::ScalingPoints>{{{.id = 10, .level = 10, .shoulder = 7}, {.id = 20, .level = 20, .shoulder = 12}}};
    play.shared_tables->set_growth(Expansion::wotlk, std::move(growth));
    auto who = play.state(1);
    who.rows.item.push_back(row(1000, 2, 103));
    auto const strength = [&] { return play.field(1, Field::UNIT_FIELD_STAT0); };
    auto const at_10 = strength();
    play.type(1, ".level 20");
    auto const at_20 = strength();
    play.enter(who);
    BOOST_TEST(strength() == at_10 + 7);
    play.type(1, ".level 20");
    BOOST_TEST(strength() == at_20 + 12);
}

BOOST_DATA_TEST_CASE(the_hearthstone_takes_it_home, each_version, version)
{
    Wearing its{version, {{23, 6948}}};
    auto& play = its.play;
    its.use(23, id::hearthstone);
    BOOST_TEST(its.refused() == 0);
    BOOST_TEST(cm::map::world::is_casting(play.map(1), play.entity(1)));
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_START).size() == 1U);
    // Its hands are busy meanwhile; its bags are not.
    play.wait(10'100ms);
    BOOST_TEST(!cm::map::world::is_casting(play.map(1), play.entity(1)));
    BOOST_TEST(play.map(1).place(play.entity(1)).x == -8900); // where its race begins
    BOOST_TEST(play.state(1).rows.item.size() == 1U);         // it is not used up
    // Not again before an hour, in the world and once it is back.
    its.use(23, id::hearthstone);
    BOOST_TEST(!cm::map::world::is_casting(play.map(1), play.entity(1)));
    play.enter(play.state(1));
    its.use(23, id::hearthstone);
    BOOST_TEST(!cm::map::world::is_casting(play.map(1), play.entity(1)));
    play.wait(3'600'000ms);
    its.use(23, id::hearthstone);
    BOOST_TEST(cm::map::world::is_casting(play.map(1), play.entity(1)));
}

static void what_is_not_used_in(Expansion version)
{
    Wearing its{version, {{23, 200}, {24, 201}, {25, 202}, {26, 203}, {27, 100}}, priest};
    auto& play = its.play;
    auto const was = play.state(1).rows.item;
    auto const refused = [&](std::uint8_t slot, std::uint32_t spell) {
        its.use(slot, spell);
        BOOST_TEST(!cm::map::world::is_casting(play.map(1), play.entity(1)));
        return its.refused();
    };
    BOOST_TEST(refused(23, id::gives_mana) == 0); // a potion, for who has all its mana
    BOOST_TEST(its.why() == (version == Expansion::classic ? "already_at_full_power" : "already_at_full_mana"));
    BOOST_TEST(refused(24, id::sprint) == static_cast<int>(InventoryError::not_found));     // not worn
    BOOST_TEST(refused(26, id::gives_mana) == static_cast<int>(InventoryError::level));
    BOOST_TEST(refused(27, 0) == static_cast<int>(InventoryError::not_found));
    BOOST_TEST(refused(30, 0) == static_cast<int>(InventoryError::not_found));              // nothing there
    // A spell that is not done here is refused as a spell.
    BOOST_TEST(refused(25, id::fireball) == 0);
    BOOST_TEST(play.heard(1, Opcode::SMSG_CAST_RESULT).size() == 1U);
    // Worn, it does.
    its.equip(24);
    its.use(12, id::sprint);
    BOOST_TEST(its.refused() == 0);
    BOOST_TEST(cm::map::world::has_aura(play.map(1), play.entity(1), id::sprint));
    BOOST_TEST(play.state(1).rows.item.size() == was.size());
    // It is ready again after the minute the item says, not the five of the spell.
    play.wait(59s);
    its.use(12, id::sprint);
    BOOST_TEST(!cm::map::world::has_aura(play.map(1), play.entity(1), id::sprint));
    play.wait(1100ms);
    its.use(12, id::sprint);
    BOOST_TEST(cm::map::world::has_aura(play.map(1), play.entity(1), id::sprint));
}
BOOST_DATA_TEST_CASE(what_is_not_used, each_version, version)
{
    what_is_not_used_in(version);
}

BOOST_DATA_TEST_CASE(a_potion, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Wearing its{version, {{23, 204}, {24, 205}}, priest};
    auto& play = its.play;
    its.stack(204, 5);
    its.stack(205, 5);
    auto const thirsty = [&] {
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 20, {});
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 20, {});
    };
    its.use(23, id::red_potion);
    BOOST_TEST(its.why() == "already_at_full_health");
    BOOST_TEST(its.left(204) == 5);
    thirsty();
    its.use(23, id::red_potion);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 60U);
    BOOST_TEST(its.left(204) == 4);
    auto const start = client::read_spell_start(play.heard(1, Opcode::SMSG_SPELL_START).at(0)).value();
    auto const go = client::read_spell_go(play.heard(1, Opcode::SMSG_SPELL_GO).at(0)).value();
    BOOST_TEST(start.head.source != start.head.caster);
    BOOST_TEST((start.head.flags & 0xFFFFU) == (wotlk ? 0x12U : 0x2U));
    BOOST_TEST((go.head.flags & 0xFFFFU) == (wotlk ? 0x110U : 0x100U));
    // Out of a fight, 3.3.5a says at once that its time begins.
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).size() == (wotlk ? 1U : 0U));
    // The two of them for two minutes, as the item says.
    thirsty();
    for (auto const& [slot, spell] : {std::pair{std::uint8_t{23}, id::red_potion}, std::pair{std::uint8_t{24}, id::blue_potion}})
    {
        its.use(slot, spell);
        BOOST_TEST(its.why() == "item_not_ready");
    }
    play.wait(119s);
    thirsty();
    its.use(24, id::blue_potion);
    BOOST_TEST(its.why() == "item_not_ready");
    play.wait(1100ms);
    its.use(24, id::blue_potion);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(its.left(205) == 4);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) >= 60U);
}

// Until 2.4.3, its time goes on while one fights; in 3.3.5a it begins when the fight is over.
BOOST_DATA_TEST_CASE(a_potion_in_a_fight, each_version, version)
{
    namespace world = cm::map::world;
    bool const wotlk = version == Expansion::wotlk;
    Wearing its{version, {{23, 204}, {24, 205}}, priest};
    auto& play = its.play;
    its.stack(204, 5);
    play.enter(2, priest, {}, 10, home_x + 5);
    play.turn();
    auto const fight = [&](std::chrono::milliseconds time) {
        for (; time > 0ms; time -= 1s)
        {
            world::fight(play.map(1), play.entity(1), play.entity(2));
            play.wait(1s);
            play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 20, {});
        }
    };
    fight(1s);
    its.use(23, id::red_potion);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).empty());
    fight(121s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).empty());
    its.use(23, id::red_potion);
    BOOST_TEST(its.why() == (wotlk ? "item_not_ready" : ""));
    if (!wotlk)
        return;
    its.use(24, id::blue_potion);
    BOOST_TEST(its.why() == "item_not_ready"); // nor another
    play.wait(8s);
    BOOST_TEST(!world::in_combat(play.map(1), play.entity(1)));
    BOOST_TEST(play.heard(1, Opcode::SMSG_COOLDOWN_EVENT).size() == 1U);
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 20, {});
    its.use(23, id::red_potion);
    BOOST_TEST(its.why() == "item_not_ready");
    play.wait(120s);
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 20, {});
    its.use(23, id::red_potion);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(its.left(204) == 3);
}

BOOST_DATA_TEST_CASE(what_goes_with_its_charges, each_version, version)
{
    namespace world = cm::map::world;
    Wearing its{version, {{23, 206}, {24, 207}, {25, 208}, {26, 209}, {27, 210}}, priest};
    auto& play = its.play;
    its.stack(208, 2);
    its.stack(209, 2);
    play.enter(2, priest, {}, 10, home_x + 5);
    play.turn();
    auto const number = [&](std::uint8_t slot) {
        for (auto const& item : play.map(1).registry().get<world::Inventory>(play.entity(1)).items)
            if (item.bag == 0 && item.slot == slot)
                return item.id;
        return std::uint64_t{0};
    };
    // Three times, then it is gone; what is left of it is kept with it.
    for (int const left : {-2, -1})
    {
        its.use(23, id::gives_mana);
        BOOST_TEST(its.why().empty());
        BOOST_TEST(world::charges_of(play.map(1), play.entity(1), number(23), 0) == left);
        play.enter(play.state(1));
        play.turn();
        BOOST_TEST(world::charges_of(play.map(1), play.entity(1), number(23), 0) == left);
    }
    its.use(23, id::gives_mana);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(its.left(206) == 0);
    // Twice, and it stays.
    for (int i = 0; i < 2; ++i)
    {
        its.use(24, id::gives_mana);
        BOOST_TEST(its.why().empty());
    }
    its.use(24, id::gives_mana);
    BOOST_TEST(its.why() == "no_charges_remain");
    BOOST_TEST(its.left(207) == 1);
    // A scroll, on another; one of the two. It is bound when it is used, and no more of it goes when it is refused.
    its.use(25, id::fortitude, 2);
    BOOST_TEST(its.why().empty());
    play.turn();
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::fortitude));
    BOOST_TEST(its.left(208) == 1);
    its.use(25, id::fortitude, 77);
    BOOST_TEST(its.why() == "bad_targets");
    BOOST_TEST(its.left(208) == 1);
    auto const is_bound = [&](std::int32_t entry) {
        for (auto const& one : play.state(1).rows.item)
            if (one.entry == entry)
                return (one.flags & 1) != 0;
        return false;
    };
    BOOST_TEST(is_bound(208));
    BOOST_TEST(!is_bound(210));
    its.use(27, id::gives_mana);
    BOOST_TEST(its.why().empty());
    BOOST_TEST(is_bound(210));
    play.wait(1600ms); // what the scroll began
    // One that takes its time: nothing goes while it is cast, nor if it is stopped.
    its.use(26, id::hearthstone);
    BOOST_TEST(world::is_casting(play.map(1), play.entity(1)));
    BOOST_TEST(its.left(209) == 2);
    world::stop_casting(play.map(1), play.entity(1), spells::CastResult::interrupted);
    BOOST_TEST(its.left(209) == 2);
    its.use(26, id::hearthstone);
    play.wait(10'100ms);
    BOOST_TEST(its.left(209) == 1);
}

BOOST_AUTO_TEST_SUITE_END()
