// SPDX-License-Identifier: MIT
// Two that strike each other with their weapons: what their clients ask and are answered, when each hand strikes, what a strike does, a duel won so.
#include "map/tests/DuelPlay.h"

#include "game/client/packets/Combat.h"
#include "map/world/Death.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"
#include "map/world/Shots.h"
#include "map/world/Swings.h"
#include "map/world/WeaponBlows.h"

#include <deque>
#include <numbers>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::Strike;
using client::VictimState;
namespace flag = client::strike_flag;

namespace cm::map::test
{

constexpr char const* weapons = "100\tA sword of 2.0\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=2000 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "101\tA sword of 3.5\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=3500 damage_min_1=100 damage_max_1=200 max_durability=20\n"
                                "102\tA sword of 2.6\t\titem_class=2 item_subclass=7 inventory_type=13 delay_ms=2600 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "103\tA sword of 1.8\t\titem_class=2 item_subclass=7 inventory_type=13 delay_ms=1800 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "104\tA sword that burns\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=2000 damage_min_1=100 damage_max_1=100 "
                                "damage_min_2=40 damage_max_2=40 damage_school_2=2 max_durability=20\n"
                                "105\tA shield\t\titem_class=4 item_subclass=6 inventory_type=14 block=30 max_durability=20\n"
                                "106\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 delay_ms=2500 damage_min_1=50 damage_max_1=50 max_durability=20\n"
                                "107\tA plate\t\titem_class=4 item_subclass=4 inventory_type=5 armor=5500 max_durability=20\n";
constexpr std::uint8_t main_hand = 15;
constexpr std::uint8_t off_hand = 16;
constexpr float half_turn = std::numbers::pi_v<float>;
constexpr float plainly = 0.999F; // a roll: neither missed, nor dodged... nor critical

using Held = std::vector<std::pair<std::uint8_t, std::int32_t>>;

// 1 and 2, warriors of level 60 face to face, three yards apart, that fight a duel; 3 looks on.
class Swordplay : public Play
{
public:
    explicit Swordplay(Expansion given, Held const& first = {{main_hand, 100}}, Held const& second = {{main_hand, 101}}) : Play(given)
    {
        shared_tables->set_item_cards(given, gamedata::ItemCards::parse(weapons).value());
        enter(fighter(1, first, home_x));
        enter(fighter(2, second, home_x + 3));
        enter(fighter(3, {}, home_x + 20));
        map(1).registry().ctx().get<world::Dice>().roll = [this] {
            if (rolls.empty())
                return plainly;
            auto const next = rolls.front();
            rolls.pop_front();
            return next;
        };
        face(2, home_x + 3, half_turn);
        turn();
        cast(1, id::duel, 2);
        turn();
        auto const flag_guid = field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag_guid));
        wait(3100ms);
        BOOST_REQUIRE(world::may_strike(map(1), entity(1), entity(2)));
        for (Guid const one : {1, 2})
            set_health(one, 1500);
        turn();
        told.clear();
    }
    static Character fighter(Guid guid, Held const& held, float x)
    {
        auto who = character(guid, warrior, {id::duel, id::flurry, id::until_it_strikes, id::lesser_heal, id::defends}, 60, x);
        who.rows.character_sheet->outfit_given = true;
        for (auto const skill : {43, 95, 162})
            who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
        for (auto const& [slot, entry] : held)
        {
            link::msg::gen::ItemRow row;
            row.item_id = static_cast<std::int64_t>(1000 * guid) + std::ssize(who.rows.item);
            row.slot = slot;
            row.entry = entry;
            row.durability = 20;
            who.rows.item.push_back(row);
        }
        return who;
    }
    void set_health(Guid who, std::uint32_t health)
    {
        map(who).set(entity(who), Field::UNIT_FIELD_MAXHEALTH, 5000, {});
        map(who).set(entity(who), Field::UNIT_FIELD_HEALTH, health, {});
    }
    void face(Guid guid, float x, float orientation, std::uint32_t flags = 0)
    {
        client::MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        info.orientation = orientation;
        say(guid, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, guid));
    }
    void attack(Guid who, std::uint64_t whom) { say(who, Opcode::CMSG_ATTACKSWING, client::write_attack_swing(whom)); }
    void stop(Guid who) { say(who, Opcode::CMSG_ATTACKSTOP); }
    [[nodiscard]] bool attacks(Guid who) { return world::is_attacking(map(who), entity(who)); }
    [[nodiscard]] world::MapCopy& here() { return map(1); }

    [[nodiscard]] std::vector<Strike> strikes(Guid seen_by, Guid of) const
    {
        std::vector<Strike> out;
        for (auto const& body : heard(seen_by, Opcode::SMSG_ATTACKERSTATEUPDATE))
            if (auto const one = client::read_strike(body).value(); one.units.attacker == of)
                out.push_back(one);
        return out;
    }
    // When `of` strikes from now on, in tenths of a second from now: "0 20 40", those of the other hand with an o.
    [[nodiscard]] std::string rhythm(Guid of, std::chrono::milliseconds time)
    {
        std::string out;
        for (int at = 1; at <= time / 100ms; ++at)
        {
            auto const before = strikes(3, of).size();
            turn();
            auto const all = strikes(3, of);
            for (auto i = before; i < all.size(); ++i)
                out += (out.empty() ? "" : " ") + std::to_string(at) + ((all[i].flags & flag::off_hand) != 0 ? "o" : "");
        }
        return out;
    }
    // Of the attack alone.
    [[nodiscard]] std::string story(Guid who) const
    {
        std::string out;
        for (auto const& one : told)
        {
            if (one.session != 100 + who)
                continue;
            std::string word;
            switch (one.opcode)
            {
            case Opcode::SMSG_ATTACKSTART: {
                auto const units = client::read_attack_start(one.body).value();
                word = std::format("start {} {}", units.attacker, units.victim);
                break;
            }
            case Opcode::SMSG_ATTACKSTOP: {
                auto const stop = client::read_attack_stop(one.body).value();
                word = std::format("stop {} {}{}", stop.units.attacker, stop.units.victim, stop.attacker_died ? " dead" : "");
                break;
            }
            case Opcode::SMSG_ATTACKERSTATEUPDATE: word = std::format("strike {}", client::read_strike(one.body).value().units.attacker); break;
            case Opcode::SMSG_ATTACKSWING_NOTINRANGE: word = "far"; break;
            case Opcode::SMSG_ATTACKSWING_BADFACING: word = "turned"; break;
            case Opcode::SMSG_ATTACKSWING_DEADTARGET: word = "is dead"; break;
            case Opcode::SMSG_ATTACKSWING_CANT_ATTACK: word = "may not"; break;
            case Opcode::SMSG_CANCEL_COMBAT: word = "cancel"; break;
            case Opcode::SMSG_DUEL_COMPLETE: word = "over"; break;
            case Opcode::SMSG_DUEL_WINNER: word = "winner"; break;
            case Opcode::SMSG_SPELL_GO: word = "spell"; break;
            default: break;
            }
            if (!word.empty())
                out += (out.empty() ? "" : ", ") + word;
        }
        return out;
    }
    [[nodiscard]] std::string story_and_forget(Guid who)
    {
        auto out = story(who);
        told.clear();
        return out;
    }

    std::deque<float> rolls;
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(swings)

BOOST_DATA_TEST_CASE(a_duel_is_won_by_the_sword, each_version, version)
{
    Swordplay play{version, {{main_hand, 100}}, {{main_hand, 101}}};
    play.set_health(2, 600);
    play.attack(1, 2);
    play.attack(2, 1);
    BOOST_TEST(play.story_and_forget(3) == "start 1 2, start 2 1");
    play.turn();
    BOOST_TEST(play.story(3) == "strike 1, strike 2");
    int turns = 0;
    while (world::may_strike(play.here(), play.entity(1), play.entity(2)) && ++turns < 300)
    {
        play.told.clear();
        play.turn();
    }
    BOOST_TEST_REQUIRE(turns < 300);
    // As the official servers end one: it is over, each stops, it begs, then the blow, and the winner.
    BOOST_TEST(play.story(1) == "over, stop 2 1, cancel, stop 1 2, spell, strike 1, winner");
    BOOST_TEST(play.story(2) == "over, cancel, stop 2 1, stop 1 2, spell, strike 1, winner");
    BOOST_TEST(play.story(3) == "stop 2 1, stop 1 2, spell, strike 1, winner");
    auto const last = play.strikes(3, 1).back();
    BOOST_TEST(last.overkill > 0U == (version == Expansion::wotlk));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 1U);
    BOOST_TEST((world::life_of(play.here(), play.entity(2)) == world::Life::alive));
    BOOST_TEST(!play.attacks(1));
    BOOST_TEST(!play.attacks(2));
    // Their clients say that they stop: they are answered, and nobody strikes any more.
    play.told.clear();
    play.stop(1);
    BOOST_TEST(play.story(1) == "stop 1 0");
    BOOST_TEST(play.rhythm(1, 5s).empty());
    BOOST_TEST(play.strikes(3, 2).empty());
}

BOOST_DATA_TEST_CASE(each_weapon_has_its_speed, each_version, version)
{
    Swordplay play{version};
    play.set_health(1, 5000);
    play.set_health(2, 5000);
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 10s) == "1 20 40 60 80 100"); // the first one at the next turn, the others from when it was asked
    play.stop(1);
    play.wait(3s);
    play.attack(2, 1);
    BOOST_TEST(play.rhythm(2, 15s) == "1 35 70 105 140");
    // Stopped and begun again, no strike is won.
    play.stop(2);
    play.attack(2, 1);
    BOOST_TEST(play.rhythm(2, 4s) == "25");
}

BOOST_DATA_TEST_CASE(two_hands, each_version, version)
{
    Swordplay play{version, {{main_hand, 102}, {off_hand, 103}}};
    play.set_health(2, 5000);
    play.attack(1, 2);
    // The other hand after half of its swing; when both would strike within a fifth of a second, it waits: from 2.7 to 2.8.
    BOOST_TEST(play.rhythm(1, 8500ms) == "1 9o 26 28o 46o 52 64o 78 82o");
    auto const all = play.strikes(3, 1);
    BOOST_TEST(all.at(1).total < all.at(0).total * 6 / 10); // half the damage
}

BOOST_DATA_TEST_CASE(haste_in_the_middle_of_a_swing, each_version, version)
{
    Swordplay play{version};
    play.set_health(2, 5000);
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1s) == "1");
    play.cast(1, id::flurry);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == 1538U);
    BOOST_TEST(play.rhythm(1, 2500ms) == "6 21"); // 462 ms less to wait, of a second; then 1538 each
    // At 3077, the next one was for 4615; slower by 462 ms from 3500 on.
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::flurry);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == 2000U);
    BOOST_TEST(play.rhythm(1, 4s) == "16 36");
}

BOOST_DATA_TEST_CASE(too_far_or_turned_away, each_version, version)
{
    Swordplay play{version};
    play.set_health(2, 5000);
    play.face(1, home_x - 20, 0);
    play.attack(1, 2);
    BOOST_TEST(play.story(1) == "far, start 1 2"); // in this order
    BOOST_TEST(play.story_and_forget(3) == "start 1 2");
    play.wait(3s);
    BOOST_TEST(play.story_and_forget(1).empty()); // once
    play.face(1, home_x, half_turn);
    play.wait(1s);
    BOOST_TEST(play.story_and_forget(1) == "turned");
    play.face(1, home_x, 0);
    BOOST_TEST(play.rhythm(1, 2500ms) == "1 21"); // as soon as it can
    play.told.clear();
    play.face(1, home_x - 20, 0);
    play.wait(3s);
    BOOST_TEST(play.story_and_forget(1) == "far"); // told again, after a strike
    play.attack(1, 2);
    BOOST_TEST(play.story_and_forget(1) == "far, start 1 2"); // or when it is asked again
    BOOST_TEST(play.story(3).empty());

    // Five yards between two players, some more while both run; and sixty degrees on each side.
    auto const strikes_from = [&](float x, float orientation, std::uint32_t flags = 0) {
        play.face(1, x, orientation, flags);
        play.told.clear();
        return !play.rhythm(1, 2100ms).empty();
    };
    BOOST_TEST(strikes_from(home_x + 3 - 4.95F, 0));
    BOOST_TEST(!strikes_from(home_x + 3 - 5.05F, 0));
    BOOST_TEST(!strikes_from(home_x + 3 - 7.5F, 0, client::move_flag::forward)); // one of the two runs
    play.face(2, home_x + 3, half_turn, client::move_flag::forward);
    BOOST_TEST(!strikes_from(home_x + 3 - 7.5F, 0));
    BOOST_TEST(strikes_from(home_x + 3 - 7.5F, 0, client::move_flag::forward));
    BOOST_TEST(!strikes_from(home_x + 3 - 7.8F, 0, client::move_flag::forward));
    BOOST_TEST(strikes_from(home_x, 1.03F));
    BOOST_TEST(!strikes_from(home_x, 1.06F));
    BOOST_TEST(!strikes_from(home_x, -1.06F));
}

BOOST_DATA_TEST_CASE(every_request_is_answered, each_version, version)
{
    Swordplay play{version};
    play.stop(1);
    BOOST_TEST(play.story(1) == "stop 1 0");
    BOOST_TEST(play.story_and_forget(3) == "stop 1 0");
    play.attack(1, 3); // not its enemy
    BOOST_TEST(play.story_and_forget(1) == "may not, stop 1 3");
    play.attack(1, 1);
    BOOST_TEST(play.story_and_forget(1) == "may not, stop 1 1");
    play.attack(1, 77); // nobody
    BOOST_TEST(play.story_and_forget(1) == "may not, stop 1 77");
    play.say(1, Opcode::CMSG_ATTACKSWING, {1, 2});
    BOOST_TEST(play.story_and_forget(1) == "may not, stop 1 0");
    BOOST_TEST(!play.attacks(1));

    play.attack(1, 2);
    play.attack(1, 2); // twice the same
    BOOST_TEST(play.story_and_forget(3) == "start 1 2");
    BOOST_TEST(play.attacks(1));
    play.attack(1, 3); // another: the first attack ends
    BOOST_TEST(play.story_and_forget(3) == "stop 1 2, stop 1 3");
    BOOST_TEST(!play.attacks(1));
    play.attack(1, 2);
    play.told.clear();
    play.stop(1);
    BOOST_TEST(play.story_and_forget(3) == "stop 1 2");
    BOOST_TEST(play.rhythm(1, 3s).empty());
}

BOOST_DATA_TEST_CASE(who_dies_or_leaves, each_version, version)
{
    {
        Swordplay play{version};
        play.attack(1, 2);
        play.attack(2, 1);
        play.wait(1s);
        play.told.clear();
        play.type(2, ".die");
        BOOST_TEST(play.story_and_forget(3) == "stop 2 1 dead"); // who dies
        play.turn();
        BOOST_TEST(play.story_and_forget(1) == "is dead, stop 1 2"); // who struck it
        play.attack(1, 2);
        BOOST_TEST(play.story_and_forget(1) == "is dead, stop 1 2");
        play.attack(2, 1);
        BOOST_TEST(play.story_and_forget(2) == "may not, stop 2 1");
    }
    Swordplay play{version};
    play.attack(1, 2);
    play.attack(2, 1);
    play.told.clear();
    play.type(2, ".go 0 0 0 1"); // to another map
    play.turn();
    BOOST_TEST(!play.attacks(1));
    BOOST_TEST(play.story(1).contains("cancel, stop 1 2"));
    play.told.clear();
    BOOST_TEST(play.rhythm(1, 3s).empty());
}

BOOST_DATA_TEST_CASE(casting_holds_the_swings, each_version, version)
{
    Swordplay play{version};
    play.set_health(2, 5000);
    play.here().set(play.entity(1), Field::UNIT_FIELD_MAXPOWER1, 1000, {});
    play.here().set(play.entity(1), Field::UNIT_FIELD_POWER1, 1000, {});
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1500ms) == "1");
    play.cast(1, id::lesser_heal, 1); // a second and a half: over the swing of 2.0
    BOOST_TEST_REQUIRE(world::is_casting(play.here(), play.entity(1)));
    BOOST_TEST(play.rhythm(1, 1400ms).empty());
    BOOST_TEST(world::is_casting(play.here(), play.entity(1)));
    // Stopped, the swing that was due goes.
    play.say(1, Opcode::CMSG_CANCEL_CAST, client::write_cancel_cast({.spell = id::lesser_heal}));
    BOOST_TEST_REQUIRE(!world::is_casting(play.here(), play.entity(1)));
    BOOST_TEST(!play.rhythm(1, 200ms).empty());

    // A spell with the flag 0x8 makes the swing begin again when it goes; one that says it keeps the timers does not, nor one without the flag.
    auto spell = *world::spell_of(play.here(), id::lesser_heal);
    play.wait(1s);
    world::swings_after_cast(play.here(), play.entity(1), spell, false);
    BOOST_TEST(play.rhythm(1, 2100ms) == "20");
    play.wait(900ms);
    auto keeps = spell;
    keeps.attributes_ex_b |= 0x00020000;
    world::swings_after_cast(play.here(), play.entity(1), keeps, false);
    auto other = spell;
    other.interrupt_flags = 0x7;
    world::swings_after_cast(play.here(), play.entity(1), other, false);
    auto at_once = spell;
    at_once.attributes_ex_f |= 0x02000000;
    world::swings_after_cast(play.here(), play.entity(1), at_once, true);
    BOOST_TEST(play.rhythm(1, 2s) == "10");
    world::swings_after_cast(play.here(), play.entity(1), at_once, false);
    BOOST_TEST(play.rhythm(1, 2s) == "20");

    // Stunned.
    play.here().set(play.entity(1), Field::UNIT_FIELD_FLAGS, play.field(1, Field::UNIT_FIELD_FLAGS) | 0x00040000, {});
    BOOST_TEST(play.rhythm(1, 3s).empty());
    BOOST_TEST(play.attacks(1));
}

// The rolls: the table, then the damage.
BOOST_DATA_TEST_CASE(what_becomes_of_a_strike, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Swordplay play{version, {{main_hand, 101}}, {{main_hand, 100}, {off_hand, 105}}};
    play.set_health(1, 5000);
    play.set_health(2, 5000);
    auto const strike = [&](std::deque<float> rolls) {
        play.told.clear();
        play.rolls = std::move(rolls);
        play.rolls.push_back(0);
        world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main);
        play.rolls.clear();
        auto const all = play.strikes(3, 1);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return all[0];
    };
    auto const health = [&] { return play.field(2, Field::UNIT_FIELD_HEALTH); };
    auto const plain = strike({plainly});
    BOOST_TEST((plain.state == VictimState::struck));
    BOOST_TEST((plain.flags & (flag::reaches | flag::both_players | flag::miss | flag::critical | flag::off_hand)) == (flag::reaches | flag::both_players));
    BOOST_TEST(plain.total >= 100U); // the least of the weapon, and its power
    BOOST_TEST(health() == 5000U - plain.total);
    BOOST_TEST(plain.lines.size() == 1U);
    BOOST_TEST(plain.lines[0].damage == plain.total);
    BOOST_TEST(plain.lines[0].schools == 1);
    play.rolls = {plainly, plainly};
    auto const before = health();
    auto const most = world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main);
    BOOST_TEST(most.lost >= plain.total + 95); // any number between the two of the weapon, less its armour
    BOOST_TEST(health() == before - most.lost);

    auto const missed = strike({0});
    BOOST_TEST((missed.state == VictimState::untouched));
    BOOST_TEST(missed.flags == (flag::miss | flag::both_players));
    BOOST_TEST(missed.total == 0U);
    BOOST_TEST(missed.rage.has_value() == false);
    // Its chances, for each version's tables: 5 % to be missed; what follows depends on its agility.
    auto const* const stats = world::stats_of(play.here(), play.entity(2));
    auto const dodge = std::max(stats->dodge.value, 0.0F) / 100;
    if (dodge > 0)
    {
        auto const dodged = strike({0.05F + (dodge / 2)});
        BOOST_TEST((dodged.state == VictimState::dodged));
        BOOST_TEST((dodged.flags & (flag::reaches | flag::miss)) == flag::reaches);
        BOOST_TEST(dodged.total == 0U);
    }
    // In combat from its first blow, and both of them.
    BOOST_TEST(world::in_combat(play.here(), play.entity(1)));
    BOOST_TEST(world::in_combat(play.here(), play.entity(2)));

    // Seated, whatever is not missed is critical: twice the damage. It gets up.
    play.say(2, Opcode::CMSG_STANDSTATECHANGE, {1, 0, 0, 0});
    auto const critical = strike({plainly});
    BOOST_TEST((critical.flags & flag::critical) != 0U);
    BOOST_TEST(critical.total >= plain.total * 2 - 1);
    BOOST_TEST(critical.total <= plain.total * 2 + 1);
    BOOST_TEST(int{world::stand_state(play.here(), play.entity(2))} == 0);

    // The rage of the two. Before 3.3.5a the one of who strikes is not in the packet.
    play.here().set(play.entity(1), Field::UNIT_FIELD_POWER2, 0, {});
    play.here().set(play.entity(2), Field::UNIT_FIELD_POWER2, 0, {});
    auto const again = strike({plainly});
    auto const won = play.field(1, Field::UNIT_FIELD_POWER2);
    BOOST_TEST(won > 0U);
    BOOST_TEST(again.rage.has_value() == wotlk);
    if (wotlk)
        BOOST_TEST(*again.rage == won);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER2) > 0U);
}

BOOST_DATA_TEST_CASE(what_is_not_plain_steel, each_version, version)
{
    Swordplay play{version, {{main_hand, 104}}};
    play.here().set(play.entity(1), Field::UNIT_FIELD_POWER2, 0, {});
    play.attack(1, 2);
    play.turn();
    auto const one = play.strikes(3, 1).at(0);
    BOOST_TEST_REQUIRE(one.lines.size() == 2U);
    BOOST_TEST(one.lines[1].schools == 4);
    BOOST_TEST(one.lines[1].damage == 40U);
    BOOST_TEST(one.total == one.lines[0].damage + 40);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) == 1500U - one.total);
}

BOOST_DATA_TEST_CASE(armour_stops_a_part, each_version, version)
{
    auto const struck = [&](Held const& worn) {
        Swordplay play{version, {{main_hand, 100}}, worn};
        auto const armour = static_cast<double>(play.field(2, Field::UNIT_FIELD_RESISTANCES));
        return std::pair{world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main).lost, armour};
    };
    auto const [bare, little] = struck({});
    auto const [plated, much] = struck({{4, 107}});
    BOOST_TEST_REQUIRE(much >= little + 5500);
    double const half = 400 + (85 * (version == Expansion::classic ? 60 : 64.5)); // the armour that stops a half
    auto const through = [&](double armour) { return half / (armour + half); };
    BOOST_TEST(plated == bare * through(much) / through(little), boost::test_tools::tolerance(0.02));
}

// A player that parries strikes sooner: by two fifths of its swing, one fifth being left at least. Not from behind.
BOOST_DATA_TEST_CASE(who_parries_strikes_sooner, each_version, version)
{
    Swordplay play{version};
    play.set_health(1, 5000);
    play.attack(2, 1);
    BOOST_TEST(play.rhythm(2, 1s) == "1"); // the next one at 3.5
    world::strike_sooner(play.here(), play.entity(2)); // 2.5 left: 1.4 less
    BOOST_TEST(play.rhythm(2, 5s) == "11 46");
    world::strike_sooner(play.here(), play.entity(2)); // 3.1 left
    BOOST_TEST(play.rhythm(2, 4s) == "17");
    world::strike_sooner(play.here(), play.entity(2)); // 1.2 left: a fifth of the swing stays
    BOOST_TEST(play.rhythm(2, 1s) == "7");
}

BOOST_DATA_TEST_CASE(parried_blocked_and_the_shield, each_version, version)
{
    Swordplay play{version, {{main_hand, 100}}, {{main_hand, 101}, {off_hand, 105}}};
    play.set_health(1, 5000);
    play.set_health(2, 5000);
    auto const* const stats = world::stats_of(play.here(), play.entity(2));
    BOOST_TEST_REQUIRE(stats->parry.value > 4);
    BOOST_TEST_REQUIRE(stats->block.value > 4);
    float const dodged = 0.05F + (std::max(stats->dodge.value, 0.0F) / 100);
    float const parried = dodged + (stats->parry.value / 100);
    auto const strike = [&](float roll) {
        play.told.clear();
        play.rolls = {roll};
        world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main);
        return play.strikes(3, 1).at(0);
    };
    auto const plain = strike(plainly);
    auto const blocked = strike(parried + 0.02F);
    BOOST_TEST((blocked.state == VictimState::struck));
    BOOST_TEST(blocked.blocked == stats->block_value);
    BOOST_TEST(blocked.total == plain.total - stats->block_value);
    // It strikes back sooner once it parried.
    play.attack(2, 1);
    BOOST_TEST(play.rhythm(2, 1s) == "1");
    auto const one = strike(dodged + 0.02F);
    BOOST_TEST((one.state == VictimState::parried));
    BOOST_TEST(one.total == 0U);
    BOOST_TEST(play.rhythm(2, 2s) == "11"); // not 25
    // Who casts defends itself no more: the same rolls are plain strikes.
    play.here().set(play.entity(2), Field::UNIT_FIELD_MAXPOWER1, 1000, {});
    play.here().set(play.entity(2), Field::UNIT_FIELD_POWER1, 1000, {});
    play.stop(2);
    play.cast(2, id::lesser_heal, 2);
    BOOST_TEST_REQUIRE(world::is_casting(play.here(), play.entity(2)));
    BOOST_TEST((strike(dodged + 0.02F).state == VictimState::struck));
    BOOST_TEST(strike(parried + 0.02F).blocked == 0U);
    // Without the shield nothing is blocked; from behind neither.
    play.say(2, Opcode::CMSG_AUTOSTORE_BAG_ITEM, {255, off_hand, 255});
    BOOST_TEST(strike(parried + 0.02F).blocked == 0U);
    play.face(2, home_x + 3, 0);
    BOOST_TEST((strike(dodged + 0.02F).state == VictimState::struck));
}

// The very packets: the official ones, with our units and our damage.
BOOST_AUTO_TEST_CASE(told_as_the_official_servers_do)
{
    struct Official
    {
        Expansion version;
        std::string_view plain;
        std::string_view missed;
    };
    auto const bytes = [](std::string_view hex) {
        Bytes out;
        for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
            out.push_back(static_cast<std::uint8_t>(std::stoi(std::string{hex.substr(i, 2)}, nullptr, 16)));
        return out;
    };
    for (auto const& it : {Official{Expansion::classic, "020004000fa62e2a010fc50e2a010500000001000000000000a04005000000000000000000000001000000ffffffff0000000000000000", ""},
             Official{Expansion::tbc, "020002000f6847c4010f0b960c01f1000000010100000000007143f1000000000000000000000001000000ffffffff0000000000000000",
                 "100002000fa6a85901072909c70000000001010000000000000000000000000000000000000000000000ffffffff0000000000000000"},
             Official{Expansion::wotlk, "0200080087725bfc028f64f93d0302530000000000000001010000000000a6425300000001ffffffff00000000",
                 "100008008fa9033301028f32e306030200000000000000000101000000000000000000000000ffffffff00000000"}})
    {
        Swordplay play{it.version};
        play.here().set(play.entity(1), Field::UNIT_FIELD_BYTES_0, (play.field(1, Field::UNIT_FIELD_BYTES_0) & 0x00FFFFFFU), {}); // who has mana wins no rage
        auto const same = [&](std::string_view hex, float roll) {
            if (hex.empty())
                return;
            play.told.clear();
            play.rolls = {roll};
            world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main);
            auto const body = play.heard(3, Opcode::SMSG_ATTACKERSTATEUPDATE).at(0);
            auto const ours = client::read_strike(body).value();
            auto theirs = client::read_strike(bytes(hex)).value();
            theirs.units = ours.units;
            theirs.total = ours.total;
            theirs.lines[0].damage = ours.lines[0].damage;
            theirs.not_read = ours.not_read;
            constexpr auto looked_at = flag::table_dodge | flag::table_parry | flag::table_block; // by who strikes whom
            theirs.flags |= ours.flags & looked_at;
            BOOST_TEST((client::write_strike(theirs).value() == body));
        };
        same(it.plain, plainly);
        same(it.missed, 0);
    }
}

BOOST_DATA_TEST_CASE(from_behind_nothing_is_parried_nor_dodged, each_version, version)
{
    Swordplay play{version};
    play.set_health(2, 5000);
    auto const looked_at = [&] {
        play.told.clear();
        world::strike_with_weapon(play.here(), play.entity(1), play.entity(2), world::Hit::Hand::main);
        return play.strikes(3, 1).at(0).flags & (flag::table_dodge | flag::table_parry | flag::table_block);
    };
    auto const in_front = looked_at();
    play.face(2, home_x + 3, 0);
    BOOST_TEST(looked_at() == 0U);
    if (world::stats_of(play.here(), play.entity(2))->dodge.value > 0)
        BOOST_TEST((in_front & flag::table_dodge) != 0U);
}

BOOST_DATA_TEST_CASE(what_the_others_see, each_version, version)
{
    Swordplay play{version};
    play.say(1, Opcode::CMSG_SETSHEATHED, client::write_set_sheathed(1));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_2) & 0xFFU) == 1U);
    play.say(1, Opcode::CMSG_SETSHEATHED, client::write_set_sheathed(3)); // no such thing
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_2) & 0xFFU) == 1U);
    play.say(1, Opcode::CMSG_SETSHEATHED, client::write_set_sheathed(0));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_BYTES_2) & 0xFFU) == 0U);

    // Who comes in the middle of it.
    play.attack(1, 2);
    play.told.clear();
    play.enter(Swordplay::fighter(4, {}, home_x + 10));
    play.turn();
    BOOST_TEST(play.story(4).starts_with("start 1 2"));

    // An aura that ends with the first strike.
    play.stop(1);
    play.cast(1, id::until_it_strikes);
    play.wait(2s);
    BOOST_TEST_REQUIRE(world::has_aura(play.here(), play.entity(1), id::until_it_strikes));
    play.attack(1, 2);
    BOOST_TEST(world::has_aura(play.here(), play.entity(1), id::until_it_strikes));
    play.turn();
    BOOST_TEST(!world::has_aura(play.here(), play.entity(1), id::until_it_strikes));
}

BOOST_DATA_TEST_CASE(another_weapon_begins_its_swing, each_version, version)
{
    Swordplay play{version, {{main_hand, 100}, {23, 101}}};
    play.set_health(2, 5000);
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1500ms) == "1");
    play.say(1, Opcode::CMSG_AUTOEQUIP_ITEM, {255, 23});
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_BASEATTACKTIME) == 3500U);
    BOOST_TEST(play.rhythm(1, 8s) == "35 70");
}

namespace
{
int done = 0;
int lost = 0;
bool strikes_so(world::MapCopy& m, entt::entity who, entt::entity on, world::NextSwing const& its)
{
    ++done;
    return its.count == 1 && world::is_attacking(m, who) && on != entt::null;
}
void is_lost(world::MapCopy& /*m*/, entt::entity /*who*/, world::NextSwing const& /*its*/)
{
    ++lost;
}
} // namespace

BOOST_DATA_TEST_CASE(a_spell_that_waits_for_the_swing, each_version, version)
{
    Swordplay play{version};
    play.set_health(2, 5000);
    done = lost = 0;
    auto const wait = [&](std::uint8_t count) { world::wait_for_the_swing(play.here(), play.entity(1), {.spell = id::strike, .count = count, .strike = &strikes_so, .lost = &is_lost}); };
    wait(1); // before the attack
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1s).empty()); // in place of the first one
    BOOST_TEST(done == 1);
    BOOST_TEST(world::waiting_for_the_swing(play.here(), play.entity(1)) == nullptr);
    BOOST_TEST(play.rhythm(1, 1500ms) == "10"); // then as usual
    wait(2); // refused when its time comes: the hand strikes
    BOOST_TEST(play.rhythm(1, 2s) == "15");
    BOOST_TEST(done == 2);
    BOOST_TEST(lost == 0);
    wait(1);
    wait(1); // takes the place of the first one
    BOOST_TEST(lost == 1);
    BOOST_TEST(!world::give_up_the_swing(play.here(), play.entity(1), id::fireball));
    BOOST_TEST(world::give_up_the_swing(play.here(), play.entity(1), id::strike));
    BOOST_TEST(lost == 2);
    wait(1);
    play.stop(1);
    BOOST_TEST(lost == 3);
    BOOST_TEST(done == 2);
}

// The swing begins again when a spell goes that breaks its rhythm.
BOOST_DATA_TEST_CASE(a_cast_makes_it_begin_again, each_version, version)
{
    Swordplay play{version};
    play.here().set(play.entity(1), Field::UNIT_FIELD_POWER1, 1000, {});
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1s) == "1");
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.rhythm(1, 1500ms).empty());
    BOOST_TEST(!world::is_casting(play.here(), play.entity(1)));
    BOOST_TEST(play.rhythm(1, 2500ms) == "20"); // else at once: it was due since half a second
}

// One of the spells of the clients that go with the swing, from its request on.
BOOST_DATA_TEST_CASE(a_spell_in_place_of_the_swing, each_version, version)
{
    Swordplay play{version};
    world::learn(play.here(), play.entity(1), id::with_the_swing);
    auto const rage = [&](std::uint32_t is) { play.here().set(play.entity(1), Field::UNIT_FIELD_POWER2, is, {}); };
    auto const has = [&] { return world::has_aura(play.here(), play.entity(2), id::with_the_swing); };
    play.here().set(play.entity(1), Field::UNIT_FIELD_POWER1, 1000, {});
    play.told.clear();
    play.cast(1, id::with_the_swing, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::no_power));
    rage(300);
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 1s) == "1");
    play.told.clear();
    play.cast(1, id::with_the_swing, 2, 4);
    BOOST_TEST(play.names(1) == "SMSG_SPELL_START");
    BOOST_TEST(play.names(3) == "SMSG_SPELL_START");
    play.cast(1, id::lesser_heal, 1); // it keeps no other from being cast
    BOOST_TEST(world::is_casting(play.here(), play.entity(1)));
    play.say(1, Opcode::CMSG_CANCEL_CAST, client::write_cancel_cast({.spell = id::lesser_heal}));
    BOOST_TEST_REQUIRE(world::waiting_for_the_swing(play.here(), play.entity(1)) != nullptr);
    play.told.clear();
    auto const before = play.field(1, Field::UNIT_FIELD_POWER2);
    BOOST_TEST(play.rhythm(1, 1500ms).empty()); // in place of the one that was due
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(int{client::read_spell_go(play.heard(1, Opcode::SMSG_SPELL_GO).at(0)).value().head.count} == (version == Expansion::wotlk ? 4 : 0));
    BOOST_TEST(has());
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER2) <= before - 150); // paid then

    // Nothing left to pay with when its time comes: it fails, and the hand strikes.
    rage(150);
    play.told.clear();
    play.cast(1, id::with_the_swing, 2);
    rage(0);
    BOOST_TEST(!play.rhythm(1, 2s).empty());
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::no_power));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILED_OTHER).size() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILURE).empty());

    // Given up, by its client, and with the attack.
    for (bool const by_name : {true, false})
    {
        rage(150);
        play.cast(1, id::with_the_swing, 2);
        play.told.clear();
        if (by_name)
            play.say(1, Opcode::CMSG_CANCEL_CAST, client::write_cancel_cast({.spell = id::with_the_swing}));
        else
            play.stop(1);
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::interrupted));
        BOOST_TEST(world::waiting_for_the_swing(play.here(), play.entity(1)) == nullptr);
    }
}

namespace
{
std::vector<Clock::time_point> shot;
int over = 0;
bool in_range = true;
bool shoots(world::MapCopy& m, entt::entity /*who*/, entt::entity /*on*/, world::Shooting const& /*its*/)
{
    if (in_range)
        shot.push_back(m.now());
    return in_range;
}
void is_over(world::MapCopy& /*m*/, entt::entity /*who*/, world::Shooting const& /*its*/)
{
    ++over;
}
} // namespace

BOOST_DATA_TEST_CASE(a_shot_that_repeats_itself, each_version, version)
{
    Swordplay play{version, {{17, 106}}};
    play.face(1, home_x, 0);
    in_range = true;
    over = 0;
    auto const begin = [&](bool wand) {
        world::begin_shooting(play.here(), play.entity(1), {.spell = 75, .count = 1, .on = play.here().ref(play.entity(2)), .stopped_by_a_step = wand, .shoot = &shoots, .over = &is_over});
    };
    // In tenths of a second from now.
    auto const rhythm = [&](std::chrono::milliseconds time) {
        shot.clear();
        auto const from = play.now;
        play.wait(time);
        std::string out;
        for (auto const at : shot)
            out += (out.empty() ? "" : " ") + std::to_string((at - from) / 100ms);
        return out;
    };
    begin(false);
    BOOST_TEST(rhythm(6s) == "5 30 55"); // to aim, then at the speed of the bow
    // A step puts it off: half a second after it.
    play.wait(1500ms); // the next one was in half a second
    play.face(1, home_x, 0, client::move_flag::forward);
    BOOST_TEST(rhythm(2s).empty());
    play.face(1, home_x, 0);
    BOOST_TEST(rhythm(3500ms) == "5 30");
    // Another one far from the shot does not.
    play.face(1, home_x, 0, client::move_flag::forward);
    play.wait(1s);
    play.face(1, home_x, 0);
    BOOST_TEST(rhythm(1500ms) == "10");
    // Refused, it goes as soon as it can.
    in_range = false;
    BOOST_TEST(rhythm(4s).empty());
    in_range = true;
    BOOST_TEST(rhythm(1s) == "1");
    // To stop and begin again gives nothing.
    BOOST_TEST(world::stop_shooting(play.here(), play.entity(1)));
    BOOST_TEST(!world::stop_shooting(play.here(), play.entity(1)));
    BOOST_TEST(over == 1);
    BOOST_TEST(rhythm(500ms).empty());
    begin(true);
    BOOST_TEST(world::shooting_of(play.here(), play.entity(1)) != nullptr);
    BOOST_TEST(rhythm(1500ms) == "11"); // 2.5 s after the last one
    // A wand: the step stops it.
    play.wait(1500ms);
    play.face(1, home_x, 0, client::move_flag::forward);
    BOOST_TEST(rhythm(2s).empty());
    BOOST_TEST(over == 2);
    BOOST_TEST(world::shooting_of(play.here(), play.entity(1)) == nullptr);
    play.face(1, home_x, 0);
    begin(false);
    play.type(2, ".die");
    play.wait(1s);
    BOOST_TEST(over == 3);
}

BOOST_AUTO_TEST_SUITE_END()
