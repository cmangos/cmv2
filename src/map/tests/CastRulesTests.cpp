// SPDX-License-Identifier: MIT
// A cast from its request to its end, as the official servers tell it: what stands in its way, what it takes away, what fails and how that is said; to who
// casts, to whom it casts on, and to a third one that looks on, in the three versions.
#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Objects.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"
#include "map/world/Recoveries.h"
#include "terrain/SceneryFile.h"
#include "terrain/TerrainFile.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using spells::CastResult;
namespace f = client::move_flag;

namespace cm::map::test::cast_rules
{

inline constexpr std::uint8_t itself = 1;
constexpr std::uint8_t a_friend = 21;
constexpr std::int32_t feather = 300;
constexpr std::int32_t bow = 301;
constexpr std::int32_t arrow = 302;
constexpr std::int32_t bullet = 303;
constexpr std::int32_t hatchet = 304;

namespace its
{
constexpr std::uint32_t stealth = 60'401; // what one has, that an action ends
constexpr std::uint32_t unseen = 60'402;
constexpr std::uint32_t with_an_item = 60'403;
constexpr std::uint32_t late = 60'404;
constexpr std::uint32_t plain = 60'411; // what one does
constexpr std::uint32_t from_stealth = 60'412;
constexpr std::uint32_t while_unseen = 60'413;
constexpr std::uint32_t no_action = 60'414;
constexpr std::uint32_t beside = 60'415;
constexpr std::uint32_t portal = 60'416; // stopped by a blow
constexpr std::uint32_t stealthed_only = 60'417;
constexpr std::uint32_t facing = 60'418;
constexpr std::uint32_t from_behind = 60'419;
constexpr std::uint32_t in_water = 60'420;
constexpr std::uint32_t outside = 60'421;
constexpr std::uint32_t mana_comes = 60'422;
constexpr std::uint32_t costs_mana = 60'423;
constexpr std::uint32_t takes_nothing = 60'424;
constexpr std::uint32_t takes_two = 60'425;
constexpr std::uint32_t quiet = 60'426;
constexpr std::uint32_t slow_heal = 60'427; // that a silence keeps from
constexpr std::uint32_t shoots = 60'428;
constexpr std::uint32_t chops = 60'429; // asks for an axe in hand
constexpr std::uint32_t great = 60'430;        // far above whom it is for
constexpr std::uint32_t great_for_all = 60'431;
constexpr std::uint32_t better = 60'433;       // two ranks of one
constexpr std::uint32_t worse = 60'434;
constexpr std::uint32_t worse_all_the_same = 60'435;
constexpr std::uint32_t silences = 60'441;
constexpr std::uint32_t stuns = 60'442;
constexpr std::uint32_t frees = 60'443;
constexpr std::uint32_t cleans = 60'444;
constexpr std::uint32_t sick = 60'445;
constexpr std::uint32_t quick_channel = 60'446;
constexpr std::uint32_t harmless = 60'447;     // on an enemy, and no fight for all that
constexpr std::uint32_t harmless_too = 60'448;
constexpr std::uint32_t second = 60'449; // of a second, for all: its recovery
constexpr std::uint32_t ends_attack = 60'450;
constexpr std::uint32_t shields = 60'451; // what it leaves keeps the next one away
} // namespace its

std::vector<gamedata::Spell> own_spells(Expansion version)
{
    std::vector<gamedata::Spell> all;
    all.reserve(64);
    auto const make = [&](std::uint32_t number, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = all.emplace_back(spell(number, "Of the tests"));
        for (auto const& one : effects)
            add(out, one);
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        out.duration_index = 30;
        out.range_index = 5;
        if (version == Expansion::classic)
        {
            out.school = 1;
            out.school_mask = 0;
        }
        return out;
    };
    Effect const strength{.effect = 6, .target = itself, .amount = 1, .aura = 29, .misc = 0};
    Effect const gives{.effect = 30, .target = itself, .amount = 1, .misc = 0};
    Effect const heals{.effect = 10, .target = a_friend, .amount = 5};
    auto& stealth = make(its::stealth, {{.effect = 6, .target = itself, .amount = 5, .aura = 16}});
    stealth.aura_interrupt_flags = 0x4;
    stealth.dispel_type = 5;
    auto& unseen = make(its::unseen, {strength});
    unseen.aura_interrupt_flags = 0x4;
    unseen.dispel_type = 6;
    make(its::with_an_item, {strength}).aura_interrupt_flags = 0x2000;
    make(its::late, {strength}).aura_interrupt_flags = 0x10000;
    make(its::plain, {gives});
    make(its::from_stealth, {gives}).attributes_ex = 0x20;
    make(its::while_unseen, {gives}).attributes_ex_b = 0x4000;
    make(its::no_action, {gives}).attributes_ex_b = 0x10000000;
    make(its::beside, {gives}).attributes_ex_d = 0x80;
    auto& portal = make(its::portal, {gives});
    portal.casting_time_index = 16;
    portal.interrupt_flags = 0x1F;
    portal.start_recovery_time = 1500;
    portal.start_recovery_category = 133;
    make(its::stealthed_only, {gives}).attributes = 0x20000;
    make(its::facing, {heals}).facing_caster_flags = version == Expansion::classic ? 0 : 1; // which its client does not say
    auto& behind = make(its::from_behind, {heals});
    behind.attributes_ex = 0x200;
    behind.attributes_ex_b = 0x100000;
    make(its::in_water, {strength}).aura_interrupt_flags = 0x100;
    make(its::outside, {gives}).attributes = 0x8000;
    for (auto const& [number, ex_b, ex_f] : {std::tuple{its::mana_comes, 0x02000000U, 0U}, std::tuple{its::costs_mana, 0U, 0U}, std::tuple{its::takes_nothing, 0U, 0x20U}})
    {
        auto& one = make(number, {strength});
        one.mana_cost = 10;
        one.attributes_ex_b = ex_b;
        one.attributes_ex_f = ex_f;
        if (number == its::takes_nothing)
        {
            one.reagent[0] = feather;
            one.reagent_count[0] = 1;
        }
    }
    auto& two = make(its::takes_two, {gives});
    two.reagent[1] = feather;
    two.reagent_count[1] = 2;
    auto& quiet = make(its::quiet, {gives});
    quiet.attributes_ex_b = 0x80;
    quiet.mana_cost = 1'000'000;
    auto& slow = make(its::slow_heal, {heals});
    slow.casting_time_index = 16;
    slow.interrupt_flags = 0x0F;
    slow.prevention_type = 1;
    slow.mana_cost = 10;
    slow.facing_caster_flags = version == Expansion::classic ? 0 : 1;
    auto& shoots = make(its::shoots, {gives});
    shoots.attributes = 0x2;
    shoots.equipped_item_class = 2;
    shoots.equipped_item_subclass = 1 << 2 | 1 << 3;
    auto& chops = make(its::chops, {gives});
    chops.equipped_item_class = 2;
    chops.equipped_item_subclass = 1;
    chops.attributes_ex_c = 0x400;
    for (auto const& [number, ex_b] : {std::pair{its::great, 0U}, std::pair{its::great_for_all, 0x8U}})
    {
        auto& one = make(number, {{.effect = 6, .target = a_friend, .amount = 1, .aura = 29, .misc = 0}});
        one.spell_level = 48;
        one.attributes_ex_b = ex_b;
    }
    for (auto const& [number, level, ex_d] : {std::tuple{its::better, 10, 0U}, std::tuple{its::worse, 1, 0U}, std::tuple{its::worse_all_the_same, 1, 0x100000U}})
    {
        auto& one = make(number, {{.effect = 6, .target = a_friend, .amount = level, .aura = 29, .misc = 1}});
        one.spell_level = static_cast<std::uint16_t>(level);
        one.attributes_ex_d = ex_d;
        one.spell_class_set = 6;
        one.name = "One Of A Rank";
        one.rank = "Rank";
    }
    make(its::silences, {{.effect = 6, .target = itself, .aura = 27}}).mechanic = 9;
    make(its::stuns, {{.effect = 6, .target = itself, .aura = 12}});
    auto& frees = make(its::frees, {gives});
    frees.attributes_ex_e = 0x8; // while stunned
    auto& cleans = make(its::cleans, {{.effect = 38, .target = a_friend, .misc = 1}});
    cleans.implicit_target_a[0] = a_friend;
    auto& sick = make(its::sick, {strength});
    sick.dispel_type = 1;
    sick.attributes = 0x04000000;
    auto& channel = make(its::quick_channel, {strength});
    channel.attributes_ex = 4;
    channel.duration_index = 31;
    for (auto const& [number, ex, ex_b] : {std::tuple{its::harmless, 0x400U, 0U}, std::tuple{its::harmless_too, 0U, 0x400000U}})
    {
        auto& one = make(number, {{.effect = 6, .target = 6, .amount = -30, .aura = 33}});
        one.attributes_ex = ex;
        one.attributes_ex_b = ex_b;
    }
    auto& second = make(its::second, {gives});
    second.start_recovery_time = 1000;
    second.start_recovery_category = 133;
    make(its::ends_attack, {gives}).attributes = 0x100000;
    auto& shields = make(its::shields, {strength, {.effect = 6, .target = itself, .aura = 77, .misc = 19}});
    shields.mechanic = 19;
    shields.attributes_ex_b = 0x200000;
    shields.mana_cost = 10;
    return all;
}

Magic more_magic(Expansion version, std::vector<gamedata::Spell> more)
{
    auto out = small_magic(version);
    auto const rows = out.spells.client.rows();
    more.insert(more.end(), rows.begin(), rows.end());
    out.spells.client = gamedata::Table<gamedata::Spell>{std::move(more)};
    auto const abilities = out.spells.abilities.rows();
    std::vector<gamedata::SkillLineAbility> lines{abilities.begin(), abilities.end()};
    for (auto const number : {its::better, its::worse, its::worse_all_the_same}) // ranks are of a skill, and have one name
        lines.push_back({.id = number, .skill = 613, .spell = number});
    out.spells.abilities = gamedata::Table<gamedata::SkillLineAbility>{std::move(lines)};
    out.spells.index();
    return out;
}

constexpr char const* cards = "300\tA feather\t\titem_class=5 stackable=20\n"
                              "301\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 max_durability=20 delay_ms=2000\n"
                              "302\tAn arrow\t\titem_class=6 item_subclass=2 inventory_type=24 stackable=1000\n"
                              "303\tA bullet\t\titem_class=6 item_subclass=3 inventory_type=24 stackable=1000\n"
                              "304\tA hatchet\t\titem_class=2 inventory_type=13 max_durability=20 delay_ms=2000\n";

// A priest, 1; whom it casts on, 2; and who looks on, 3.
struct Three : Play
{
    explicit Three(Expansion given, std::vector<std::pair<std::uint8_t, std::pair<std::int32_t, std::int32_t>>> const& items = {}, std::int32_t shot = 0) : Play(given)
    {
        shared_tables->set_magic(version, more_magic(version, own_spells(version)));
        shared_tables->set_item_cards(version, gamedata::ItemCards::parse(cards).value());
        open();
        std::vector<std::uint32_t> known{id::lesser_heal, id::evocation, id::fortitude, id::renew, id::duel, id::mine, id::mine_2};
        for (auto const& one : own_spells(version))
            known.push_back(one.id);
        auto who = character(1, priest, known);
        who.rows.character_sheet->outfit_given = true;
        if (shot != 0)
            who.rows.character_sheet->ammo_entry = shot;
        for (auto const& [slot, what] : items)
        {
            link::msg::gen::ItemRow row;
            row.item_id = 1000 + std::ssize(who.rows.item);
            row.slot = slot;
            row.entry = what.first;
            row.stack_count = what.second;
            row.durability = 20;
            who.rows.item.push_back(row);
        }
        enter(std::move(who));
        enter(2, warrior, {}, 10, home_x + 5);
        enter(3, priest, {}, 10, home_x - 5);
        turn(2);
        told.clear();
    }
    void put(std::uint32_t what, Guid on = 1)
    {
        world::put_by_itself(map(on), entity(on), what);
        world::settle(map(on), entity(on));
        turn();
        told.clear();
    }
    [[nodiscard]] bool has(std::uint32_t what, Guid who = 1) { return world::has_aura(map(who), entity(who), what); }
    void turn_to(Guid who, float orientation)
    {
        client::MovementInfo info;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        auto const at = map(who).place(entity(who));
        info.x = at.x;
        info.y = at.y;
        info.z = at.z;
        info.orientation = orientation;
        say(who, Opcode::MSG_MOVE_SET_FACING, client::write_movement(info, who));
    }
    // What is said to 1 when it asks; -1: it is done, or begun.
    int ask(std::uint32_t what, Guid on = 0)
    {
        told.clear();
        cast(1, what, on);
        return refused(1);
    }
    // The reason in a packet of a failure; -1: it says none.
    [[nodiscard]] int reason(Guid who, Opcode opcode) const
    {
        auto const all = heard(who, opcode);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return version == Expansion::classic && opcode == Opcode::SMSG_SPELL_FAILED_OTHER ? -1 : version == Expansion::tbc && opcode == Opcode::SMSG_SPELL_FAILED_OTHER ? -1 : all[0].back();
    }
    [[nodiscard]] std::uint32_t mana() { return field(1, Field::UNIT_FIELD_POWER1); }
};

inline std::string const nothing; // of names()

// A floor under the first player, in a building whose group has these flags.
terrain::Terrains floored(Expansion version, std::uint32_t flags)
{
    terrain::ModelSource house;
    house.building = true;
    auto& group = house.groups.emplace_back();
    group.flags = flags;
    group.vertices = {{-20, -20, 0}, {20, -20, 0}, {20, 20, 0}, {-20, 20, 0}};
    group.triangles = {{{0, 1, 2}, false}, {{0, 2, 3}, false}};
    group.box = {{-20, -20, 0}, {20, 20, 5}};
    auto const models = terrain::models_bytes(version, {encode(house)});
    terrain::Placement one{.where = {home_x, home_y, home_z - 0.1F}, .box = {}, .model = 0};
    one.box = box_of(one, house.box().value());
    auto ground = terrain::Terrain::parse(terrain::TerrainFile{version, 0}.bytes(), version, 0).value();
    auto read = std::make_shared<terrain::Models const>(terrain::Models::parse(models, version).value());
    ground.set_scenery(terrain::Scenery::parse(terrain::scenery_bytes(version, 0, terrain::print_of(models), {&one, 1}, {}), version, 0, std::move(read)).value());
    terrain::Terrains out;
    out.add(0, std::move(ground));
    return out;
}

} // namespace cm::map::test::cast_rules

using namespace cm::map::test::cast_rules;

BOOST_AUTO_TEST_SUITE(what_a_cast_goes_through)

// --- A channel, another cast ---

BOOST_DATA_TEST_CASE(a_spell_cuts_the_channel, each_version, version)
{
    Three play{version};
    play.cast(1, id::evocation);
    BOOST_TEST_REQUIRE(play.channel(1) == id::evocation);
    play.wait(1500ms);
    play.told.clear();
    play.cast(1, id::lesser_heal, 2);
    BOOST_TEST(!play.has(id::evocation)); // it goes with it
    auto const names = play.names(1);
    std::string const gone = version == Expansion::wotlk ? " SMSG_AURA_UPDATE" : version == Expansion::tbc ? " SMSG_CLEAR_EXTRA_AURA_INFO" : ""; // as the official servers
    BOOST_TEST(names == "MSG_CHANNEL_UPDATE" + gone + " SMSG_SPELL_START");
    play.wait(1500ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.refused(1) == -1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_FAILURE).empty());
    play.wait(8000ms); // the end of the channel is nobody's
    BOOST_TEST(play.heard(1, Opcode::MSG_CHANNEL_UPDATE).size() == 1U);

    // One refused leaves it alone; so does one that goes beside it; another channel takes its place.
    play.cast(1, id::evocation);
    play.wait(1500ms);
    BOOST_TEST(play.ask(id::lesser_heal, 0) == play.number(CastResult::bad_implicit_targets));
    BOOST_TEST(play.ask(its::beside) == -1);
    BOOST_TEST(play.channel(1) == id::evocation);
    BOOST_TEST(play.ask(its::quick_channel) == -1);
    BOOST_TEST(play.channel(1) == its::quick_channel);
    BOOST_TEST(!play.has(id::evocation));
}

BOOST_DATA_TEST_CASE(a_spell_beside_another, each_version, version)
{
    Three play{version};
    play.cast(1, id::lesser_heal, 2);
    play.turn(2);
    BOOST_TEST(play.ask(its::plain) == play.number(CastResult::spell_in_progress));
    BOOST_TEST(play.names(1) == "SMSG_CAST_RESULT"); // and to nobody else
    BOOST_TEST(play.names(3) == nothing);
    BOOST_TEST(play.ask(its::beside) == -1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    play.wait(1300ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 2U); // the first went on to its end
}

// --- A little early ---

BOOST_DATA_TEST_CASE(a_little_before_the_end_of_a_recovery, each_version, version)
{
    Three play{version};
    play.cast(1, its::second);
    play.wait(500ms); // 500 ms left
    BOOST_TEST(play.ask(its::second) == play.number(CastResult::not_ready));
    auto const said = play.heard(1, Opcode::SMSG_CAST_RESULT).at(0);
    BOOST_TEST(said.size() == 10U); // with a number after it
    BOOST_TEST((said.at(6) | said.at(7) | said.at(8) | said.at(9)) == 0);
    play.wait(100ms); // 400 ms
    BOOST_TEST(play.ask(its::second) == -1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    // Its own runs from there, not from the end of the other.
    play.wait(500ms);
    BOOST_TEST(play.ask(its::second) == play.number(CastResult::not_ready));

    // As the server wants it.
    rules::Rules strict;
    BOOST_TEST(strict.set(rules::Rule::cast_early, 0));
    play.world->set_rules(strict);
    play.wait(400ms);
    BOOST_TEST(play.ask(its::second) == play.number(CastResult::not_ready));
    play.wait(100ms);
    BOOST_TEST(play.ask(its::second) == -1);
}

// --- What fails ---

BOOST_DATA_TEST_CASE(what_fails_at_its_end, each_version, version)
{
    struct Case
    {
        CastResult why;
        std::function<void(Three&)> change;
        std::function<void(Three&)> back;
    };
    std::vector<Case> const cases{
        {CastResult::out_of_range, [](Three& play) { play.move(2, home_x + 60, 0, Opcode::MSG_MOVE_STOP); }, [](Three& play) { play.move(2, home_x + 5, 0, Opcode::MSG_MOVE_STOP); }},
        {CastResult::targets_dead, [](Three& play) { play.type(2, ".die"); }, {}},
    };
    for (auto const& one : cases)
    {
        Three play{version};
        auto const mana = play.mana();
        play.cast(1, its::slow_heal, 2);
        BOOST_TEST(play.names(3) == "SMSG_SPELL_START");
        play.turn(5);
        one.change(play);
        play.turn(5);
        BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_FAILED_OTHER).empty()); // not before its end
        BOOST_TEST(play.heard(1, Opcode::SMSG_CAST_RESULT).empty());
        play.told.clear();
        play.turn(5);
        BOOST_TEST(play.names(1) == "SMSG_CAST_RESULT SMSG_SPELL_FAILED_OTHER");
        BOOST_TEST(play.names(3) == "SMSG_SPELL_FAILED_OTHER");
        BOOST_TEST(play.refused(1) == play.number(one.why));
        if (version == Expansion::wotlk)
            BOOST_TEST(play.reason(3, Opcode::SMSG_SPELL_FAILED_OTHER) == play.number(one.why));
        BOOST_TEST(play.mana() >= mana); // nothing was paid
        if (one.back) // and it may begin again
        {
            one.back(play);
            play.turn(3);
            BOOST_TEST(play.ask(its::slow_heal, 2) == -1);
        }
    }
}

// It dies, and lives again before the end: the spell is for it all the same.
BOOST_DATA_TEST_CASE(whom_it_is_for_dies_and_comes_back, each_version, version)
{
    Three play{version};
    play.cast(1, its::slow_heal, 2);
    play.turn(3);
    play.type(2, ".die");
    play.turn(3);
    play.type(2, ".revive");
    play.told.clear();
    play.wait(1000ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.refused(1) == -1);
}

BOOST_DATA_TEST_CASE(what_is_stopped_before, each_version, version)
{
    for (bool const by_a_blow : {false, true})
    {
        Three play{version};
        play.cast(1, its::portal);
        play.turn(3);
        play.told.clear();
        if (by_a_blow)
            world::stop_casting(play.map(1), play.entity(1), CastResult::interrupted_combat);
        else
            play.move(1, home_x + 0.5F, 0, Opcode::MSG_MOVE_STOP);
        play.turn();
        auto const why = play.number(by_a_blow ? CastResult::interrupted_combat : CastResult::interrupted);
        std::string const moved = by_a_blow ? "" : "MSG_MOVE_STOP ";
        BOOST_TEST(play.names(1) == "SMSG_SPELL_FAILURE SMSG_CAST_RESULT SMSG_SPELL_FAILED_OTHER");
        BOOST_TEST(play.names(3) == moved + "SMSG_SPELL_FAILURE SMSG_SPELL_FAILED_OTHER");
        BOOST_TEST(play.refused(1) == why);
        BOOST_TEST(play.reason(1, Opcode::SMSG_SPELL_FAILURE) == why);
        BOOST_TEST(play.reason(3, Opcode::SMSG_SPELL_FAILURE) == why);
        BOOST_TEST(play.ask(its::portal) == -1); // its global cooldown came back
    }
}

// The recovery of all, longer than the cast, comes back when it fails.
BOOST_DATA_TEST_CASE(the_global_one_comes_back_with_a_failure, each_version, version)
{
    Three play{version};
    auto spells = own_spells(version);
    for (auto& one : spells)
        if (one.id == its::slow_heal)
        {
            one.start_recovery_time = 5000;
            one.start_recovery_category = 133;
        }
    play.shared_tables->set_magic(version, more_magic(version, std::move(spells)));
    play.cast(1, its::slow_heal, 2);
    BOOST_TEST(play.ask(its::second) == play.number(CastResult::spell_in_progress));
    play.move(2, home_x + 60, 0, Opcode::MSG_MOVE_STOP);
    play.wait(1500ms);
    BOOST_TEST(play.refused(1) == play.number(CastResult::out_of_range));
    BOOST_TEST(play.ask(its::second) == -1);
}

BOOST_DATA_TEST_CASE(one_that_says_nothing_of_its_failure, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::quiet) == play.number(CastResult::dont_report)); // an answer all the same
}

// --- What an action takes away ---

BOOST_DATA_TEST_CASE(what_an_action_takes_away, each_version, version)
{
    Three play{version};
    auto const after = [&](std::uint32_t had, std::uint32_t what) {
        if (!play.has(had))
            play.put(had);
        BOOST_TEST_REQUIRE(play.has(had));
        BOOST_TEST(play.ask(what) == -1);
        return play.has(had);
    };
    BOOST_TEST(!after(its::stealth, its::plain));
    if (version == Expansion::wotlk) // before 3.3.5a it is in the fields, at the end of the turn
        BOOST_TEST(play.names(1).starts_with("SMSG_AURA_UPDATE SMSG_SPELL"));
    BOOST_TEST(after(its::stealth, its::from_stealth));
    BOOST_TEST(!after(its::stealth, its::while_unseen));
    BOOST_TEST(after(its::stealth, its::no_action));
    BOOST_TEST(!after(its::unseen, its::from_stealth));
    BOOST_TEST(after(its::unseen, its::while_unseen));
    BOOST_TEST(after(its::with_an_item, its::plain)); // it is no item
    BOOST_TEST(!after(its::late, its::plain));
    BOOST_TEST(after(its::late, its::no_action));

    // Of another one's, of the spell it casts itself.
    play.put(its::stealth);
    play.put(its::stealth, 3);
    BOOST_TEST(play.ask(its::plain) == -1);
    BOOST_TEST(play.has(its::stealth, 3));
    // Refused: nothing goes.
    play.put(its::stealth);
    BOOST_TEST(play.ask(its::great, 2) == play.number(CastResult::lowlevel));
    BOOST_TEST(play.has(its::stealth));
    // Not what the world makes it cast.
    world::cast_by_itself(play.map(1), play.entity(1), its::plain);
    BOOST_TEST(play.has(its::stealth));

    // One that takes time: what an action ends goes at once, and what goes late, with its end.
    play.put(its::late);
    BOOST_TEST(play.ask(its::slow_heal, 2) == -1);
    BOOST_TEST(!play.has(its::stealth));
    BOOST_TEST(play.has(its::late));
    if (version == Expansion::wotlk)
        BOOST_TEST(play.names(1) == "SMSG_AURA_UPDATE SMSG_SPELL_START");
    play.wait(1500ms);
    BOOST_TEST(!play.has(its::late));
}

BOOST_DATA_TEST_CASE(in_stealth_alone, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::stealthed_only) == play.number(CastResult::only_stealthed));
    play.put(its::stealth);
    BOOST_TEST(play.ask(its::stealthed_only) == -1);
    BOOST_TEST(!play.has(its::stealth));
}

// --- What the world makes it cast ---

BOOST_DATA_TEST_CASE(one_cast_by_the_world, each_version, version)
{
    Three play{version};
    auto const mana = play.mana();
    world::cast_by_itself(play.map(1), play.entity(1), its::costs_mana);
    auto const start = client::read_spell_start(play.heard(3, Opcode::SMSG_SPELL_START).at(0)).value();
    auto const go = client::read_spell_go(play.heard(3, Opcode::SMSG_SPELL_GO).at(0)).value();
    BOOST_TEST(start.head.flags == 0xBU);
    BOOST_TEST(go.head.flags == 0x109U);
    BOOST_TEST(int{start.head.count} == 0);
    BOOST_TEST(int{go.head.count} == 0);
    BOOST_TEST(play.mana() == mana); // for nothing
    BOOST_TEST(play.refused(1) == -1);
}

// --- What the world says to the checks ---

BOOST_DATA_TEST_CASE(turned_to_its_target_and_behind_it, each_version, version)
{
    std::string log; // before the log of the map, that writes in it from another thread until it ends
    Three play{version};
    constexpr float back = 3.14159F;
    auto const not_facing = play.number(CastResult::unit_not_infront);
    play.log.add_function({.call = [&](cm::log::Level, std::string_view line) { log += line; }});
    play.turn_to(1, back);
    // 1.12.1's client does not say it: without a later one's, it is let pass, and said once.
    BOOST_TEST(play.ask(its::facing, 2) == (version == Expansion::classic ? -1 : not_facing));
    if (version == Expansion::classic)
    {
        play.ask(its::facing, 2);
        play.log.flush();
        auto const said = log.find("of 2.4.3 are not there");
        BOOST_TEST(said != std::string::npos);
        BOOST_TEST(log.find("of 2.4.3 are not there", said + 5) == std::string::npos);
        play.shared_tables->set_magic(Expansion::tbc, more_magic(Expansion::tbc, own_spells(Expansion::tbc)));
        BOOST_TEST(play.ask(its::facing, 2) == not_facing);
    }
    BOOST_TEST(play.ask(its::plain) == -1); // which asks nothing of it
    play.turn_to(1, 0);
    BOOST_TEST(play.ask(its::facing, 2) == -1);

    // At its end too.
    BOOST_TEST(play.ask(its::slow_heal, 2) == -1);
    play.turn(3);
    play.turn_to(1, back);
    play.wait(1300ms);
    BOOST_TEST(play.refused(1) == not_facing);
    play.turn_to(1, 0);

    BOOST_TEST(play.ask(its::from_behind, 2) == -1); // 2 looks the same way
    play.turn_to(2, back);
    BOOST_TEST(play.ask(its::from_behind, 2) == play.number(CastResult::not_behind));
}

BOOST_DATA_TEST_CASE(in_the_water, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::in_water) == play.number(CastResult::only_underwater));
    play.move(1, home_x, f::swimming, Opcode::MSG_MOVE_START_SWIM);
    BOOST_TEST(play.ask(its::in_water) == -1);
    // To go up there is to move, but for the first client.
    if (version != Expansion::classic)
    {
        play.move(1, home_x, f::swimming | f::ascending, Opcode::MSG_MOVE_START_SWIM);
        BOOST_TEST(play.ask(its::portal) == play.number(CastResult::moving));
    }
}

BOOST_DATA_TEST_CASE(under_the_open_sky, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::outside) == -1); // nobody knows
    bool const wotlk = version == Expansion::wotlk;
    play.shared_tables->set_terrain(version, floored(version, 0x2000));
    BOOST_TEST(play.ask(its::outside) == play.number(CastResult::only_outdoors));
    play.shared_tables->set_terrain(version, floored(version, 0x8)); // a balcony
    BOOST_TEST(play.ask(its::outside) == (wotlk ? -1 : play.number(CastResult::only_outdoors)));
    play.shared_tables->set_terrain(version, floored(version, 0x8000));
    BOOST_TEST(play.ask(its::outside) == (wotlk ? play.number(CastResult::only_outdoors) : -1));
    play.shared_tables->set_terrain(version, floored(version, 0x2008));
    BOOST_TEST(play.ask(its::outside) == (wotlk ? -1 : play.number(CastResult::only_outdoors)));
}

BOOST_DATA_TEST_CASE(what_holds_it, each_version, version)
{
    Three play{version};
    play.put(its::silences);
    BOOST_TEST(play.ask(its::slow_heal, 2) == play.number(CastResult::prevented_by_mechanic));
    BOOST_TEST(int{play.heard(1, Opcode::SMSG_CAST_RESULT).at(0).at(6)} == 9); // its mechanic
    BOOST_TEST(play.ask(its::plain) == -1); // no silence keeps it from that
    world::remove_auras_of(play.map(1), play.entity(1), its::silences);
    BOOST_TEST(play.ask(its::slow_heal, 2) == -1);
    play.wait(2000ms);
    play.put(its::stuns);
    BOOST_TEST(play.ask(its::plain) == play.number(CastResult::stunned)); // which has none
    BOOST_TEST(play.ask(its::frees) == -1);
}

BOOST_DATA_TEST_CASE(nothing_to_take_away, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::cleans, 2) == play.number(CastResult::nothing_to_dispel));
    play.put(its::sick, 2);
    BOOST_TEST(play.ask(its::cleans, 2) == -1);
}

BOOST_DATA_TEST_CASE(ranks_on_someone_else, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::great, 2) == play.number(CastResult::lowlevel));
    BOOST_TEST(play.ask(its::great, 1) == -1);
    BOOST_TEST(play.ask(its::great_for_all, 2) == -1);
    BOOST_TEST(play.ask(its::better, 2) == -1);
    play.turn();
    BOOST_TEST(play.ask(its::worse, 2) == play.number(CastResult::aura_bounced));
    BOOST_TEST(play.ask(its::worse_all_the_same, 2) == -1);
    // On oneself, by a spell that names nobody.
    BOOST_TEST(play.ask(id::mine_2) == -1);
    BOOST_TEST(play.ask(id::mine) == play.number(CastResult::aura_bounced));
}

// --- What it carries, what it pays ---

BOOST_DATA_TEST_CASE(what_is_used_up, each_version, version)
{
    Three play{version, {{23, {feather, 1}}, {24, {feather, 4}}}};
    auto const left = [&] {
        std::int32_t out = 0;
        for (auto const& row : play.state(1).rows.item)
            out += row.stack_count;
        return out;
    };
    BOOST_TEST(play.ask(its::takes_two) == -1);
    BOOST_TEST(left() == 3);
    BOOST_TEST(play.ask(its::takes_two) == -1);
    BOOST_TEST(left() == 1);
    BOOST_TEST(play.ask(its::takes_two) == play.number(CastResult::reagents));
    auto const mana = play.mana();
    BOOST_TEST(play.ask(its::takes_nothing) == -1); // it asks for one, and leaves it, and its mana
    BOOST_TEST(left() == 1);
    BOOST_TEST(play.mana() == mana);
}

BOOST_DATA_TEST_CASE(its_weapons, each_version, version)
{
    BOOST_TEST(Three{version}.ask(its::chops) == Three{version}.number(CastResult::equipped_item_class_mainhand));
    BOOST_TEST((Three{version, {{15, {hatchet, 1}}}}.ask(its::chops)) == -1);
    BOOST_TEST((Three{version, {{16, {hatchet, 1}}}}.ask(its::chops)) == Three{version}.number(CastResult::equipped_item_class_mainhand));
    BOOST_TEST(Three{version}.ask(its::shoots) == Three{version}.number(CastResult::equipped_item_class));
    BOOST_TEST((Three{version, {{17, {bow, 1}}}}.ask(its::shoots)) == Three{version}.number(CastResult::no_ammo));
    BOOST_TEST((Three{version, {{17, {bow, 1}}, {23, {bullet, 9}}}, bullet}.ask(its::shoots)) == Three{version}.number(CastResult::no_ammo));
    BOOST_TEST((Three{version, {{17, {bow, 1}}, {23, {arrow, 9}}}, arrow}.ask(its::shoots)) == -1);
}

// Some costs do not slow the mana that comes back. In 1.12.1: the tables of these tests have none that comes back in the others.
BOOST_AUTO_TEST_CASE(the_mana_that_comes_back)
{
    auto const version = Expansion::classic;
    auto const after = [&](std::uint32_t what) {
        Three play{version};
        play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 50, {});
        BOOST_TEST(play.ask(what) == -1);
        BOOST_TEST(play.mana() == 40U);
        play.wait(4000ms);
        return play.mana();
    };
    BOOST_TEST(after(its::mana_comes) > after(its::costs_mana));
}

// Told so whether or not it attacks.
BOOST_DATA_TEST_CASE(one_that_ends_the_attack, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::ends_attack) == -1);
    BOOST_TEST(play.names(1).ends_with("SMSG_SPELL_GO SMSG_CANCEL_COMBAT SMSG_ATTACKSTOP"));
}

BOOST_DATA_TEST_CASE(nothing_is_paid_for_what_would_do_nothing, each_version, version)
{
    Three play{version};
    BOOST_TEST(play.ask(its::shields) == -1);
    auto const mana = play.mana();
    BOOST_TEST(play.ask(its::shields) == play.number(CastResult::immune));
    BOOST_TEST(play.mana() == mana);
}

BOOST_DATA_TEST_CASE(no_fight_for_that, each_version, version)
{
    for (auto const& [what, fights] : {std::pair{its::harmless, false}, std::pair{its::harmless_too, false}, std::pair{id::mud_too, true}})
    {
        Three play{version};
        world::learn(play.map(1), play.entity(1), id::mud_too);
        play.cast(1, id::duel, 2);
        play.turn();
        auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        play.wait(3100ms);
        BOOST_TEST(play.ask(what, 2) == -1);
        BOOST_TEST(world::in_combat(play.map(2), play.entity(2)) == fights);
        BOOST_TEST(world::in_combat(play.map(1), play.entity(1)) == fights);
    }
}

BOOST_AUTO_TEST_SUITE_END()
