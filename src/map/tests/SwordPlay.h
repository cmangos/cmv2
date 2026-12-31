// SPDX-License-Identifier: MIT
// Two that fight a duel with weapons in their hands, and what the three of them are told of it.
#pragma once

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

namespace cm::map::test
{

using client::Strike;
using client::VictimState;
namespace flag = client::strike_flag;

inline constexpr char const* weapons = "100\tA sword of 2.0\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=2000 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "101\tA sword of 3.5\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=3500 damage_min_1=100 damage_max_1=200 max_durability=20\n"
                                "102\tA sword of 2.6\t\titem_class=2 item_subclass=7 inventory_type=13 delay_ms=2600 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "103\tA sword of 1.8\t\titem_class=2 item_subclass=7 inventory_type=13 delay_ms=1800 damage_min_1=100 damage_max_1=100 max_durability=20\n"
                                "104\tA sword that burns\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=2000 damage_min_1=100 damage_max_1=100 "
                                "damage_min_2=40 damage_max_2=40 damage_school_2=2 max_durability=20\n"
                                "105\tA shield\t\titem_class=4 item_subclass=6 inventory_type=14 block=30 max_durability=20\n"
                                "106\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 delay_ms=2500 damage_min_1=50 damage_max_1=50 max_durability=20\n"
                                "108\tAn arrow\t\titem_class=6 item_subclass=2 inventory_type=24 display_id=5996 stackable=200\n"
                                "109\tA wand of 1.5, of fire\t\titem_class=2 item_subclass=19 inventory_type=26 delay_ms=1500 damage_min_1=60 damage_max_1=60 damage_school_1=2 max_durability=20\n"
                                "107\tA plate\t\titem_class=4 item_subclass=4 inventory_type=5 armor=5500 max_durability=20\n";
inline constexpr std::uint8_t main_hand = 15;
inline constexpr std::uint8_t off_hand = 16;
inline constexpr std::uint8_t ranged_slot = 17;
inline constexpr std::uint8_t in_the_bag = 23;
inline constexpr std::int32_t arrow = 108; // two of them
inline constexpr float half_turn = std::numbers::pi_v<float>;
inline constexpr float plainly = 0.999F; // a roll: neither missed, nor dodged... nor critical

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
        auto who = character(guid, warrior, {id::duel, id::flurry, id::until_it_strikes, id::lesser_heal, id::defends, id::sinister, id::backstab, id::eviscerate, id::hamstring, id::off_handed,
            id::bash, id::overpower, id::premeditation, id::slice, id::hammer, id::shot, id::heroic, id::takes_more, id::untouchable, id::barrier, id::mana_barrier, id::fireball, id::shoots, id::wand, id::shock, id::frostbolt}, 60, x);
        who.rows.character_sheet->outfit_given = true;
        for (auto const skill : {43, 45, 95, 162, 228})
            who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
        for (auto const& [slot, entry] : held)
        {
            link::msg::gen::ItemRow row;
            row.item_id = static_cast<std::int64_t>(1000 * guid) + std::ssize(who.rows.item);
            row.slot = slot;
            row.entry = entry;
            if (entry == arrow)
            {
                row.stack_count = 2;
                who.rows.character_sheet->ammo_entry = arrow;
            }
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
