// SPDX-License-Identifier: MIT
// What takes a player's control away: stunned, rooted, silenced, pacified, disarmed; in a duel of 1 and 2, before a third one.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Combat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Objects.h"
#include "gamedata/ItemCards.h"
#include "map/world/Blows.h"
#include "map/world/Controls.h"
#include "map/world/Fighting.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Swings.h"
#include "rules/Rules.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <numbers>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
namespace f = client::move_flag;

namespace cm::map::test
{

namespace id
{
inline constexpr std::uint32_t stun = 60700;       // 15 s
inline constexpr std::uint32_t short_stun = 60701; // 8 s, of the same group
inline constexpr std::uint32_t roots = 60702;      // of frost; damage breaks them
inline constexpr std::uint32_t silence = 60703;
inline constexpr std::uint32_t both = 60704;       // pacified and silenced
inline constexpr std::uint32_t pacifies = 60705;
inline constexpr std::uint32_t disarms = 60706;    // in 3.3.5a, what shoots too
inline constexpr std::uint32_t prayer = 60707;     // a cast that a silence stops
inline constexpr std::uint32_t whistle = 60708;    // one that it does not
inline constexpr std::uint32_t litany = 60709;     // a channel that it stops
inline constexpr std::uint32_t takes_shield = 60710;
inline constexpr std::uint32_t swordsman = 60711;  // a passive that asks for a sword: more strength
inline constexpr std::uint32_t slow_roots = 60712; // roots, that harm too, as they come and later
} // namespace id

namespace unit
{
constexpr std::uint32_t silenced = 0x2000;
constexpr std::uint32_t pacified = 0x20000;
constexpr std::uint32_t stunned = 0x40000;
constexpr std::uint32_t disarmed = 0x200000;
constexpr std::uint32_t all = silenced | pacified | stunned | disarmed;
} // namespace unit

inline Magic with_controls(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t an_enemy = 6;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto& out = all.emplace_back(spell(number, "Of The Test"));
        out.name = {};
        for (auto const& one : effects)
            add(out, one);
        out.range_index = 5;
        out.duration_index = 8;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    all.reserve(all.size() + 32);
    make(id::stun, {{.effect = 6, .target = an_enemy, .aura = 12}}).mechanic = 12;
    auto& brief = make(id::short_stun, {{.effect = 6, .target = an_enemy, .aura = 12}});
    brief.mechanic = 12;
    brief.duration_index = 31;
    auto& roots = make(id::roots, {{.effect = 6, .target = an_enemy, .aura = 26}});
    auto& slow = make(id::slow_roots, {{.effect = 6, .target = an_enemy, .aura = 26}, {.effect = 2, .target = an_enemy, .amount = 500}});
    slow.defense_type = 1;
    for (auto* const one : {&roots, &slow})
    {
        one->school_mask = 16;
        one->mechanic = 7;
        one->proc_type_mask = 0x000A02A8;
    }
    make(id::silence, {{.effect = 6, .target = an_enemy, .aura = 27}}).mechanic = 9;
    make(id::both, {{.effect = 6, .target = an_enemy, .aura = 60}});
    make(id::pacifies, {{.effect = 6, .target = an_enemy, .aura = 25}});
    if (version == Expansion::wotlk)
        make(id::disarms, {{.effect = 6, .target = an_enemy, .aura = 67}, {.effect = 6, .target = an_enemy, .aura = 278}}).mechanic = 3;
    else
        make(id::disarms, {{.effect = 6, .target = an_enemy, .aura = 67}}).mechanic = 3;
    make(id::takes_shield, {{.effect = 6, .target = an_enemy, .aura = 254}});
    for (auto const number : {id::prayer, id::whistle})
    {
        auto& one = make(number, {{.effect = 10, .target = itself, .amount = 5}});
        one.casting_time_index = 7;
        one.prevention_type = number == id::prayer ? 1 : 0;
    }
    auto& litany = make(id::litany, {{.effect = 6, .target = itself, .amount = 5, .aura = 24, .misc = 0, .period = 2000}});
    litany.attributes_ex = 4;
    litany.prevention_type = 1;
    auto& sword = make(id::swordsman, {{.effect = 6, .target = itself, .amount = 7, .aura = 29, .misc = 0}});
    sword.attributes = 0x40;
    sword.equipped_item_class = 2;
    sword.equipped_item_subclass = 1 << 7;
    if (version == Expansion::classic)
        for (auto& one : all)
            if (one.id >= id::stun && one.id <= id::slow_roots)
            {
                one.school = one.school_mask == 16 ? 4 : 1;
                one.school_mask = 0;
            }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

constexpr char const* arms = "100\tA sword\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=3500 damage_min_1=500 damage_max_1=500 max_durability=20\n"
                             "105\tA shield\t\titem_class=4 item_subclass=6 inventory_type=14 block=30 max_durability=20\n"
                             "106\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 delay_ms=2500 damage_min_1=50 damage_max_1=50 max_durability=20\n";

// Face to face, three yards apart.
class Held : public Play
{
public:
    explicit Held(Expansion given) : Play(given)
    {
        shared_tables->set_magic(version, with_controls(version));
        shared_tables->set_item_cards(given, gamedata::ItemCards::parse(arms).value());
        open();
        for (Guid const one : {1, 2, 3})
        {
            auto who = character(one, warrior, {id::duel, id::defends, id::swordsman}, 60, home_x + (one == 3 ? 20.0F : one == 2 ? 3.0F : 0.0F));
            for (auto number = id::stun; number <= id::slow_roots; ++number)
                if (number != id::swordsman)
                    who.rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(number), .active = true, .disabled = false});
            who.rows.character_sheet->outfit_given = true;
            for (auto const skill : {43, 162})
                who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
            for (auto const& [slot, entry] : {std::pair{15, 100}, std::pair{16, 105}, std::pair{17, 106}})
            {
                link::msg::gen::ItemRow row;
                row.item_id = static_cast<std::int64_t>(1000 * one) + std::ssize(who.rows.item);
                row.slot = static_cast<std::uint8_t>(slot);
                row.entry = entry;
                row.durability = 20;
                who.rows.item.push_back(row);
            }
            enter(std::move(who));
        }
        turn();
        duel();
        told.clear();
    }
    void duel()
    {
        cast(1, id::duel, 2);
        turn();
        auto const flag = field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        wait(3100ms);
        for (Guid const one : {1, 2})
        {
            map(one).set(entity(one), Field::UNIT_FIELD_MAXHEALTH, 90'000, {});
            map(one).set(entity(one), Field::UNIT_FIELD_HEALTH, 90'000, {});
        }
        look(2, std::numbers::pi_v<float>);
        turn();
        BOOST_TEST_REQUIRE(world::may_strike(map(1), entity(1), entity(2)));
    }
    void put(Guid by, std::uint32_t spell, Guid on)
    {
        cast(by, spell, on);
        turn();
    }
    // The server's own, whatever its caster may do.
    void lay(std::uint32_t spell, Guid on)
    {
        world::put_by_itself(map(on), entity(on), spell);
        world::settle(map(on), entity(on));
    }
    void take(std::uint32_t spell, Guid from)
    {
        world::remove_auras_of(map(from), entity(from), spell);
        world::settle(map(from), entity(from));
    }
    [[nodiscard]] bool has(Guid who, std::uint32_t spell) { return world::has_aura(map(who), entity(who), spell); }
    [[nodiscard]] std::uint32_t flags(Guid who) { return field(who, Field::UNIT_FIELD_FLAGS) & unit::all; }
    [[nodiscard]] std::size_t roots() const { return heard(2, Opcode::SMSG_FORCE_MOVE_ROOT).size(); }
    [[nodiscard]] std::size_t unroots() const { return heard(2, Opcode::SMSG_FORCE_MOVE_UNROOT).size(); }
    void look(Guid who, float orientation, float x = home_x + 3, std::uint32_t flags = 0, Opcode opcode = Opcode::MSG_MOVE_SET_FACING)
    {
        say(who, opcode, client::write_movement(here(orientation, x, flags), who));
    }
    [[nodiscard]] client::MovementInfo here(float orientation, float x, std::uint32_t flags) const
    {
        client::MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        info.orientation = orientation;
        return info;
    }
    // Its client obeys the last order of the kind.
    void obey(bool root, float x = home_x + 3)
    {
        auto const orders = heard(2, root ? Opcode::SMSG_FORCE_MOVE_ROOT : Opcode::SMSG_FORCE_MOVE_UNROOT);
        BOOST_TEST_REQUIRE(!orders.empty());
        say(2, root ? Opcode::CMSG_FORCE_MOVE_ROOT_ACK : Opcode::CMSG_FORCE_MOVE_UNROOT_ACK,
            client::write_move_order_ack({.guid = 2, .counter = client::read_move_order(orders.back()).value().counter, .movement = here(std::numbers::pi_v<float>, x, root ? f::root : 0U)}));
    }
    world::Taken burn(std::uint32_t damage, std::uint32_t by = id::fireball, world::Hit::Kind kind = world::Hit::Kind::magic, std::uint32_t absorbed = 0)
    {
        map(2).set(entity(2), Field::UNIT_FIELD_HEALTH, 90'000, {}); // it does not lose its duel
        return world::strike(map(2), {.by = entity(1), .on = entity(2), .hit = {.kind = kind, .spell = by, .schools = 4, .damage = damage, .absorbed = absorbed}});
    }
    [[nodiscard]] std::uint32_t bears(std::uint32_t spell)
    {
        auto const& all = map(2).registry().get<world::Auras>(entity(2)).all;
        auto const at = std::ranges::find(all, spell, &world::Aura::spell);
        BOOST_TEST_REQUIRE((at != all.end()));
        return at->bears;
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(controls)

BOOST_DATA_TEST_CASE(stunned_then_free, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Held play{version};
    play.put(1, id::stun, 2);
    BOOST_TEST(play.flags(2) == unit::stunned);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 0U); // not of frost
    // Its root, then the aura; its flag comes with the fields.
    auto const names = play.names(2);
    BOOST_TEST(names.ends_with(wotlk ? "SMSG_FORCE_MOVE_ROOT SMSG_AURA_UPDATE" : "SMSG_FORCE_MOVE_ROOT SMSG_UPDATE_AURA_DURATION"), names);
    BOOST_TEST(play.heard(3, Opcode::SMSG_FORCE_MOVE_ROOT).empty());
    play.obey(true);
    auto const seen = play.heard(3, Opcode::MSG_MOVE_ROOT);
    BOOST_TEST_REQUIRE(seen.size() == 1U);
    BOOST_TEST((client::read_moved(seen[0])->movement.flags & f::root) != 0U);
    // It neither walks nor turns.
    play.told.clear();
    play.look(2, 1, home_x + 9, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.look(2, 1);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 3);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == std::numbers::pi_v<float>);
    play.turn();
    BOOST_TEST(play.names(3).empty());

    play.wait(version == Expansion::classic ? 15s : 10s);
    BOOST_TEST(!play.has(2, id::stun));
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 0U);
    BOOST_TEST(play.unroots() == 1U);
    if (wotlk)
        BOOST_TEST(play.names(2).contains("SMSG_FORCE_MOVE_UNROOT SMSG_AURA_UPDATE"), play.names(2));
    play.obey(false);
    play.look(2, 1, home_x + 4, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 4);
}

BOOST_DATA_TEST_CASE(who_is_rooted_looks_around, each_version, version)
{
    Held play{version};
    play.put(1, id::roots, 2);
    BOOST_TEST(play.has(2, id::roots));
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 8U); // frozen
    play.obey(true);
    play.told.clear();
    // A client that lies stays where it is.
    play.look(2, 1, home_x + 30, f::forward | f::turn_left, Opcode::MSG_MOVE_START_TURN_LEFT);
    auto const& place = play.map(2).place(play.entity(2));
    BOOST_TEST(place.x == home_x + 3);
    BOOST_TEST(place.orientation == 1.0F);
    auto const seen = play.heard(3, Opcode::MSG_MOVE_START_TURN_LEFT);
    BOOST_TEST_REQUIRE(seen.size() == 1U);
    auto const moved = client::read_moved(seen[0]).value().movement;
    BOOST_TEST(moved.x == home_x + 3);
    BOOST_TEST((moved.flags & (f::root | f::turn_left | f::forward)) == (f::root | f::turn_left));
    // It casts and strikes all the same; stunned besides, it does not turn any more.
    play.told.clear();
    play.cast(2, id::whistle);
    BOOST_TEST(world::is_casting(play.map(2), play.entity(2)));
    play.put(1, id::stun, 2);
    play.look(2, 2);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == 1.0F);
    play.take(id::stun, 2);
    play.look(2, 2);
    BOOST_TEST(play.map(2).place(play.entity(2)).orientation == 2.0F);
    play.take(id::roots, 2);
    BOOST_TEST((play.field(2, Field::UNIT_FIELD_AURASTATE) & 8U) == 0U);
}

// The first that ends frees nobody; its client is ordered once.
BOOST_DATA_TEST_CASE(two_at_once, each_version, version)
{
    Held play{version};
    play.put(1, id::stun, 2);
    play.put(1, id::short_stun, 2); // half of 8 s
    BOOST_TEST((play.has(2, id::stun) && play.has(2, id::short_stun)));
    play.wait(4s);
    BOOST_TEST((play.has(2, id::stun) && !play.has(2, id::short_stun)));
    BOOST_TEST(play.flags(2) == unit::stunned);
    play.put(1, id::roots, 2);
    BOOST_TEST(play.roots() == 1U);
    play.take(id::stun, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.unroots() == 0U); // still rooted
    play.lay(id::silence, 2);
    play.lay(id::both, 2);
    BOOST_TEST(play.flags(2) == (unit::silenced | unit::pacified));
    play.take(id::both, 2);
    BOOST_TEST(play.flags(2) == unit::silenced);
    play.take(id::silence, 2);
    BOOST_TEST(play.flags(2) == 0U);
    play.take(id::roots, 2);
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.unroots() == 1U);
}

BOOST_DATA_TEST_CASE(what_it_casts_is_stopped, each_version, version)
{
    Held play{version};
    auto const casts = [&] { return world::is_casting(play.map(2), play.entity(2)); };
    // A silence: what it is for alone.
    play.cast(2, id::whistle);
    BOOST_TEST_REQUIRE(casts());
    play.put(1, id::silence, 2);
    BOOST_TEST(casts());
    BOOST_TEST(play.flags(2) == unit::silenced);
    play.cancel(2, Opcode::CMSG_CANCEL_CHANNELLING, 0);
    world::stop_casting(play.map(2), play.entity(2), spells::CastResult::interrupted);
    play.take(id::silence, 2);
    for (auto const& [cast, control] : {std::pair{id::prayer, id::silence}, std::pair{id::prayer, id::both}, std::pair{id::whistle, id::stun}, std::pair{id::prayer, id::stun}})
    {
        play.told.clear();
        play.cast(2, cast);
        BOOST_TEST_REQUIRE(casts());
        play.told.clear();
        play.lay(control, 2);
        BOOST_TEST(!casts());
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
        // Before all the rest.
        BOOST_TEST(play.names(2).starts_with("SMSG_SPELL_FAILURE"), play.names(2));
        play.told.clear();
        play.cast(2, cast);
        BOOST_TEST(!casts());
        // Its mechanic, when it has one, is the reason that is told.
        BOOST_TEST(play.refused(2) == play.number(control == id::both ? spells::CastResult::silenced : spells::CastResult::prevented_by_mechanic));
        play.take(control, 2);
        BOOST_TEST(play.flags(2) == 0U);
    }
    // A channel, and the aura it held.
    play.cast(2, id::litany);
    BOOST_TEST_REQUIRE((casts() && play.has(2, id::litany)));
    play.lay(id::silence, 2);
    BOOST_TEST((!casts() && !play.has(2, id::litany) && play.has(2, id::silence)));
    BOOST_TEST(play.flags(2) == unit::silenced);
}

// Who loses its duel while it casts: it begs, and that stuns it. Its bar stopped a second too late on its client, that was told besides that the blow put it back.
BOOST_DATA_TEST_CASE(who_begs_casts_no_more, each_version, version)
{
    for (auto const cast : {id::prayer, id::whistle, id::litany})
    {
        Held play{version};
        play.cast(2, cast);
        play.wait(500ms);
        BOOST_TEST_REQUIRE(world::is_casting(play.map(2), play.entity(2)));
        play.told.clear();
        auto const blow = world::strike(play.map(2), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 100'000}});
        BOOST_TEST_REQUIRE(blow.lost_the_duel);
        // At once, not at the next turn.
        BOOST_TEST(!world::is_casting(play.map(2), play.entity(2)));
        BOOST_TEST(play.has(2, id::begs));
        BOOST_TEST(play.channel(2) == 0U);
        play.wait(12s); // longer than any of them
        for (Guid const one : {2, 3})
        {
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_DELAYED).empty());
            auto const names = play.names(one);
            auto const begs = names.find("SMSG_SPELL_GO");
            BOOST_TEST_REQUIRE(begs != std::string::npos, names);
            if (cast == id::litany)
            {
                BOOST_TEST(play.heard(one, Opcode::MSG_CHANNEL_UPDATE).size() == (one == 3 && version == Expansion::classic ? 0U : 1U));
                BOOST_TEST(!play.has(2, id::litany));
                continue;
            }
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
            BOOST_TEST(play.heard(one, Opcode::SMSG_SPELL_FAILED_OTHER).size() == 1U); // nothing fails a second time when it would have ended
            BOOST_TEST(names.find("SMSG_SPELL_FAILURE") < begs, names);
        }
        // The one of its beg: nothing else went.
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U);
    }
}

BOOST_DATA_TEST_CASE(it_strikes_no_more, each_version, version)
{
    Held play{version};
    play.say(2, Opcode::CMSG_ATTACKSWING, client::write_attack_swing(1));
    auto const strikes = [&](std::chrono::milliseconds time) {
        play.told.clear();
        play.wait(time);
        return play.heard(3, Opcode::SMSG_ATTACKERSTATEUPDATE).size();
    };
    BOOST_TEST(strikes(4s) >= 1U);
    for (auto const control : {id::stun, id::pacifies, id::both})
    {
        play.lay(control, 2);
        BOOST_TEST(strikes(8s) == 0U, control);
        BOOST_TEST(world::is_attacking(play.map(2), play.entity(2)));
        play.take(control, 2);
        BOOST_TEST(strikes(4s) >= 1U, control);
    }
    for (auto const control : {id::roots, id::silence})
    {
        play.lay(control, 2);
        BOOST_TEST(strikes(4s) >= 1U, control);
        play.take(control, 2);
    }
}

BOOST_DATA_TEST_CASE(disarmed, each_version, version)
{
    Held play{version};
    auto& m = play.map(2);
    auto const who = play.entity(2);
    auto const before = *world::stats_of(m, who);
    auto const strength = play.field(2, Field::UNIT_FIELD_STAT0);
    BOOST_TEST_REQUIRE(before.attacks[stats::attack::main_hand].time_ms == 3500U);
    BOOST_TEST(before.parry.value > 0.0F);
    BOOST_TEST(int{world::disarmed_hands(m, who)} == 0);
    play.put(1, id::disarms, 2);
    BOOST_TEST(play.flags(2) == unit::disarmed);
    bool const wotlk = version == Expansion::wotlk;
    BOOST_TEST(int{world::disarmed_hands(m, who)} == (wotlk ? 5 : 1));
    auto const armed = world::armed(m, who);
    BOOST_TEST(!armed.hands[stats::attack::main_hand].held);
    BOOST_TEST(armed.hands[stats::attack::main_hand].written_ms == 2000U);
    BOOST_TEST(armed.hands[stats::attack::ranged].held == !wotlk);
    BOOST_TEST(armed.shield);
    auto const& now = *world::stats_of(m, who);
    BOOST_TEST(now.attacks[stats::attack::main_hand].time_ms == 2000U);
    BOOST_TEST(now.attacks[stats::attack::main_hand].max + 400 < before.attacks[stats::attack::main_hand].max);
    BOOST_TEST(now.parry.value == 0.0F);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == strength - 7); // what it knows of swords
    play.take(id::disarms, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST((*world::stats_of(m, who) == before));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_STAT0) == strength);
    BOOST_TEST(world::armed(m, who).hands[stats::attack::main_hand].held);
    if (!wotlk)
        return;
    play.lay(id::takes_shield, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_FLAGS_2) == 0x880U); // its power comes back, besides
    BOOST_TEST(!world::armed(m, who).shield);
    BOOST_TEST(world::armed(m, who).hands[stats::attack::main_hand].held);
}

// At level 60 half of them bear 1300.
BOOST_DATA_TEST_CASE(damage_breaks_the_roots, each_version, version)
{
    Held play{version};
    play.dice(2, {0.5F});
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1300U);
    play.burn(700);
    play.burn(500, id::renew, world::Hit::Kind::tick);
    play.burn(0, id::fireball, world::Hit::Kind::magic, 5000); // a shield took it
    BOOST_TEST(play.has(2, id::roots));
    BOOST_TEST(play.bears(id::roots) == 100U);
    play.told.clear();
    play.burn(100);
    BOOST_TEST(!play.has(2, id::roots));
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLBREAKLOG).empty()); // the official servers never named them there
    // From half to half as much again. Put again, it is whole.
    play.dice(2, {0, 0.999F});
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 650U);
    play.burn(600);
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1949U);
    // Not by a stun, nor by a silence, that listen to nothing.
    play.take(id::roots, 2);
    play.lay(id::stun, 2);
    BOOST_TEST(play.bears(id::stun) == 0U);
    play.burn(20'000);
    BOOST_TEST(play.has(2, id::stun));
    play.take(id::stun, 2);
    // The rule: at the first blow.
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::combat_break_damage, 0));
    play.world->set_rules(other);
    play.lay(id::roots, 2);
    BOOST_TEST(play.bears(id::roots) == 1U);
    BOOST_TEST(play.burn(1).landed);
    BOOST_TEST(!play.has(2, id::roots));
}

// What comes with them does not break them.
BOOST_DATA_TEST_CASE(its_own_blow_is_not_counted, each_version, version)
{
    Held play{version};
    play.dice(2, {});
    play.put(1, id::slow_roots, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) < 90'000U);
    BOOST_TEST_REQUIRE(play.has(2, id::slow_roots));
    BOOST_TEST(play.bears(id::slow_roots) == 1949U);
    play.burn(1500, id::slow_roots, world::Hit::Kind::tick);
    BOOST_TEST(play.bears(id::slow_roots) == 1949U);
}

// Whoever changes its mind about leaving is still held by the rest, and the reverse.
BOOST_DATA_TEST_CASE(with_a_logout, each_version, version)
{
    Held play{version};
    // 3 fights nobody: it may leave.
    play.world->set_account(3, {.account = 43, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    auto const told = [&](Opcode opcode) { return play.heard(3, opcode).size(); };
    play.lay(id::stun, 3);
    play.say(3, Opcode::CMSG_LOGOUT_REQUEST);
    play.say(3, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_TEST(told(Opcode::SMSG_LOGOUT_CANCEL_ACK) == 1U);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_ROOT) == 1U);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 0U);
    BOOST_TEST(play.flags(3) == unit::stunned);
    play.say(3, Opcode::CMSG_LOGOUT_REQUEST);
    play.take(id::stun, 3);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 0U);
    BOOST_TEST(play.flags(3) == unit::stunned);
    play.say(3, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_TEST(told(Opcode::SMSG_FORCE_MOVE_UNROOT) == 1U);
    BOOST_TEST(play.flags(3) == 0U);
}

BOOST_DATA_TEST_CASE(to_die_stunned, each_version, version)
{
    Held play{version};
    play.lay(id::stun, 2);
    play.type(1, ".die Playerc");
    play.turn();
    BOOST_TEST(!play.has(2, id::stun));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.unroots() == 0U);
    BOOST_TEST(play.flags(2) == unit::stunned); // it cannot act
    play.type(1, ".revive Playerc");
    play.turn();
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.flags(2) == 0U);
}

// Its client forgot that it was rooted: it is told again where it comes.
BOOST_DATA_TEST_CASE(it_goes_with_it, each_version, version)
{
    Held play{version};
    play.lay(id::stun, 2);
    play.told.clear();
    play.type(2, ".go 0 0 50 1");
    play.turn();
    BOOST_TEST(play.unroots() == 0U);
    play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST_REQUIRE(play.has(2, id::stun));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.flags(2) == unit::stunned);
    play.take(id::stun, 2);
    BOOST_TEST(play.unroots() == 1U);
    BOOST_TEST(play.flags(2) == 0U);
    // Out of the game, and in again.
    play.lay(id::roots, 2);
    auto who = play.state(2);
    play.world->remove(2);
    play.told.clear();
    play.enter(std::move(who));
    play.turn();
    BOOST_TEST_REQUIRE(play.has(2, id::roots));
    BOOST_TEST(play.roots() == 1U);
    BOOST_TEST(play.bears(id::roots) != 0U);
}

BOOST_DATA_TEST_CASE(less_and_less, each_version, version)
{
    Held play{version};
    auto const lasts = [&] {
        auto const& all = play.map(2).registry().get<world::Auras>(play.entity(2)).all;
        auto const at = std::ranges::find(all, id::short_stun, &world::Aura::spell);
        return at == all.end() ? 0ms : *at->lasts;
    };
    for (auto const time : {8000ms, 4000ms, 2000ms})
    {
        play.put(1, id::short_stun, 2);
        BOOST_TEST((lasts() == time));
        play.wait(time);
        BOOST_TEST(play.flags(2) == 0U);
    }
    play.told.clear();
    play.put(1, id::short_stun, 2);
    BOOST_TEST(play.flags(2) == 0U);
    BOOST_TEST(play.roots() == 0U);
    auto const go = client::read_spell_go(play.heard(3, Opcode::SMSG_SPELL_GO).back()).value();
    BOOST_TEST_REQUIRE(go.misses.size() == 1U);
    BOOST_TEST((go.misses[0].why == client::Miss::immune));
}

// One that falls obeys when it lands. One that stands and says nothing is held all the same.
BOOST_DATA_TEST_CASE(in_the_air, each_version, version)
{
    Held play{version};
    play.look(2, 1, home_x + 3, f::falling, Opcode::MSG_MOVE_JUMP);
    play.lay(id::stun, 2);
    play.wait(7s);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_ROOT).empty());
    play.look(2, 1, home_x + 5, 0, Opcode::MSG_MOVE_FALL_LAND);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 5);
    play.wait(3100ms);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_ROOT).size() == 1U);
    play.look(2, 1, home_x + 9);
    BOOST_TEST(play.map(2).place(play.entity(2)).x == home_x + 5);
}

// The clients' own spells, when CM_REAL_CLIENT_DATA says where they are.
BOOST_DATA_TEST_CASE(those_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    Play play{version};
    play.shared_tables = tables;
    play.open();
    play.enter(1, warrior, {}, 60);
    play.say(1, Opcode::CMSG_COMPLETE_CINEMATIC); // that roots it too
    play.turn();
    struct Line
    {
        std::uint32_t spell = 0;
        std::uint32_t flags = 0;
        bool rooted = false;
        bool breaks = false; // by a total of damage
        bool frozen = false;
    };
    for (auto const& one : {
             Line{853, unit::stunned, true},              // Hammer of Justice
             Line{408, unit::stunned, true},              // Kidney Shot
             Line{1833, unit::stunned, true},             // Cheap Shot
             Line{1776, unit::stunned, true},             // Gouge: its flag ends it, at the first blow
             Line{339, 0, true, true},                    // Entangling Roots
             Line{122, 0, true, true, true},              // Frost Nova
             Line{15487, unit::silenced},                 // Silence
             Line{676, unit::disarmed},                   // Disarm
             Line{1022, unit::pacified},                  // Blessing of Protection
             Line{19306, 0, true},                        // Counterattack
         })
    {
        auto const& m = play.map(1);
        auto const who = play.entity(1);
        auto const* const spell = world::spell_of(m, one.spell);
        BOOST_TEST_REQUIRE(spell != nullptr, one.spell);
        play.told.clear();
        world::put_by_itself(play.map(1), who, one.spell);
        world::settle(play.map(1), who);
        BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & unit::all) == one.flags, spell->name);
        BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_ROOT).size() == (one.rooted ? 1U : 0U), spell->name);
        BOOST_TEST((world::damage_it_bears(play.map(1), who, *spell) != 0) == one.breaks, spell->name);
        BOOST_TEST(((play.field(1, Field::UNIT_FIELD_AURASTATE) & 8U) != 0) == one.frozen, spell->name);
        world::remove_auras_of(play.map(1), who, one.spell);
        world::settle(play.map(1), who);
        BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & unit::all) == 0U, spell->name);
        BOOST_TEST(play.heard(1, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == (one.rooted ? 1U : 0U), spell->name);
    }
}

BOOST_AUTO_TEST_SUITE_END()
