// SPDX-License-Identifier: MIT
// Eight characters of the official servers (2.4.1), as they entered the world: what they are, what they wear and what
// is on them, and what their client was sent. Only numbers, read from captures; no name. The base attributes are those
// of the official servers, found back from the fields (what our own tables of the levels are checked with too).
//   items     what they wear (with the bags that give something), as the client's item fields say it
//   own       what those items give by themselves, summed by another program
//   auras     the effects on them: passives known, blessings, and the spells of the items; the weapon
//             they ask is judged
#pragma once

#include "game/stats/Sources.h"
#include "game/stats/Stats.h"

#include <array>
#include <cstdint>
#include <vector>

namespace cm::stats::test
{

// The client's numbers for the class at its level, in the order of its tables; the ratings are the same for every class.
struct TestRates
{
    std::uint8_t class_id = 1;
    std::uint8_t level = 1;
    float melee_crit_base = 0;
    float melee_crit = 0;
    float spell_crit_base = 0;
    float spell_crit = 0;
    float health_low = 0;
    float health_high = 0;
    float mana = 0;
    std::array<float, 24> ratings{};
};

// An item as its fields say it.
struct SeenItem
{
    std::uint8_t slot = 0;
    std::uint32_t entry = 0;
    std::array<std::uint32_t, enchantment_slots> enchantments{};
    std::int32_t random = 0;
    std::uint16_t suffix_points = 0;
    bool broken = false;
};

struct Sent
{
    std::array<std::int32_t, 5> attributes{};
    std::array<std::int32_t, 5> attributes_up{};
    std::uint32_t health = 0;
    std::uint32_t mana = 0;
    std::array<std::int32_t, 7> resistances{};
    std::array<std::int32_t, 7> resistances_up{};
    std::int32_t power = 0;
    std::int32_t power_up = 0;
    std::int32_t ranged_power = 0;
    std::int32_t ranged_power_up = 0;
    float ranged_power_percent = 0;
    std::array<float, 6> damage{}; // main hand, off hand, ranged: least and most
    std::array<std::uint32_t, 3> times{};
    std::array<float, 3> crits{};
    std::uint32_t block_value = 0;
    float block = 0;
    float dodge = 0;
    float parry = 0;
    std::int32_t expertise = 0;
    float spell_crit = 0; // the same in every school
    std::int32_t healing = 0;
    std::array<std::int32_t, 7> spell_damage{};
    std::array<float, 7> spell_factor{};
    float mana_regen = 0;
    float mana_regen_casting = 0;
    std::array<std::uint32_t, 24> ratings{};
};

struct OwnTotal
{
    Channel channel{};
    Stage stage{};
    float amount = 0;
};
struct SourcedEffect
{
    Source source;
    AuraEffect effect;
};

struct OfficialCharacter
{
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    TestRates rates; // the client's gt* tables for its class and level
    Character character;
    Worn worn;
    std::uint32_t ammunition = 0;
    std::vector<SeenItem> items;
    std::vector<OwnTotal> own;
    std::vector<SourcedEffect> auras;
    Sent sent;
};

inline std::vector<OfficialCharacter> const& official_characters()
{
    static std::vector<OfficialCharacter> const characters{
        // a dwarf warrior of level 70, in plate and with a shield, in the battle stance.
        {3, 1,
         {1, 70, 0.0114000002F, 0.000303000008F, 0.0F, 0.0F,
          0.625F, 0.5F, 0.0F,
          {3.94230795F, 2.36538506F, 18.9230785F, 23.6538467F, 7.88461494F, 15.7692327F, 15.7692327F,
           12.6153851F, 22.0769234F, 22.0769234F, 22.0769234F, 15.7692327F, 15.7692327F, 12.6153851F,
           39.4230804F, 39.4230804F, 39.4230804F, 15.7692327F, 15.7692327F, 15.7692327F, 3.94230795F,
           3.94230795F, 3.94230795F, 3.94230795F}},
         {.class_id = 1, .level = 70, .base = {{147, 92, 136, 32, 50}, 4444, 0}, .defense_skill = 370,
          .weapon_skills = {350, 349, 317},
          .can_dual_wield = true, .can_parry = true, .can_block = true, .form = {}},
         {.weapons = {{{75.0F, 140.0F, 1600, false}, {}, {103.0F, 193.0F, 2500, false}}}, .off_hand_taken = true,
          .ammunition_min = 32.0F, .ammunition_max = 32.0F},
         28061,
         {
             {0, 23535, {0, 0, 2730, 2737, 2731, 2892}, 0, 0, false}, {1, 29336, {}, 0, 0, false},
             {2, 27803, {0, 0, 2743, 2738, 0, 2876}, 0, 0, false},
             {4, 28483, {2659, 0, 2731, 2743, 2743, 2874}, 0, 0, false},
             {5, 27985, {0, 0, 2971, 2698, 0, 2893}, 0, 0, false},
             {6, 23518, {3011, 0, 2743, 2738, 2743, 2871}, 0, 0, false},
             {7, 28176, {929, 0, 2738, 2743, 0, 2859}, 0, 0, false}, {8, 23538, {2647}, 0, 0, false},
             {9, 23532, {684, 0, 2731, 2737, 0, 2879}, 0, 0, false}, {10, 31078, {}, 0, 0, false},
             {11, 25775, {}, 0, 0, false}, {12, 32863, {}, 0, 0, false}, {13, 32864, {}, 0, 0, false},
             {14, 27988, {}, 0, 0, false}, {15, 31071, {2564}, 0, 0, false}, {16, 31490, {1071}, 0, 0, false},
             {17, 25639, {}, 0, 0, false}, {19, 21843, {}, 0, 0, false}, {20, 21843, {}, 0, 0, false},
             {21, 21843, {}, 0, 0, false}, {22, 21841, {}, 0, 0, false},
         },
         {
             {Channel::agility, Stage::base, 59.0F}, {Channel::agility, Stage::bonus, 13.0F},
             {Channel::armor, Stage::base, 11547.0F}, {Channel::block_value, Stage::base, 80.0F},
             {Channel::rating + 1, Stage::bonus, 244.0F}, {Channel::rating + 14, Stage::bonus, 52.0F},
             {Channel::rating + 15, Stage::bonus, 52.0F}, {Channel::rating + 16, Stage::bonus, 52.0F},
             {Channel::rating + 2, Stage::bonus, 25.0F}, {Channel::rating + 5, Stage::bonus, 20.0F},
             {Channel::rating + 6, Stage::bonus, 20.0F}, {Channel::rating + 8, Stage::bonus, 67.0F},
             {Channel::rating + 9, Stage::bonus, 67.0F}, {Channel::stamina, Stage::base, 472.0F},
             {Channel::stamina, Stage::bonus, 129.0F}, {Channel::strength, Stage::base, 119.0F},
             {Channel::strength, Stage::bonus, 19.0F},
         },
         {
             {{Source::Kind::passive, 20596}, {20596, 0, 22, 16, 0, 10}},
             {{Source::Kind::passive, 20595}, {20595, 0, 52, 0, 0, 1, true, 4}},
             {{Source::Kind::passive, 16466}, {16466, 0, 47, 0, 0, 5}},
             {{Source::Kind::passive, 12856}, {12856, 0, 52, 0, 0, 5, true, 1}},
             {{Source::Kind::passive, 12764}, {12764, 0, 142, 1, 0, 10}},
             {{Source::Kind::passive, 12727}, {12727, 0, 51, 0, 0, 5}},
             {{Source::Kind::passive, 29600}, {29600, 0, 150, 0, 0, 30}},
             {{Source::Kind::passive, 16542}, {16542, 0, 79, 1, 0, 10, true, 1}},
             {{Source::Kind::passive, 29146}, {29146, 0, 137, 2, 0, 5}},
             {{Source::Kind::passive, 29146}, {29146, 1, 137, 0, 0, 10}},
             {{Source::Kind::item, 4}, {27955, 0, 34, 0, 0, 150}}, {{Source::Kind::item, 5}, {9141, 0, 99, 0, 0, 12}},
             {{Source::Kind::item, 5}, {9141, 1, 124, 0, 0, 12}}, {{Source::Kind::item, 7}, {13827, 0, 29, 2, 0, 7}},
             {{Source::Kind::item, 8}, {27898, 0, 29, 0, 0, 12}}, {{Source::Kind::item, 9}, {13198, 0, 29, 0, 0, 15}},
             {{Source::Kind::item, 10}, {23203, 0, 158, 0, 0, 15}},
             {{Source::Kind::item, 14}, {33274, 0, 158, 0, 0, 29}},
             {{Source::Kind::item, 15}, {23794, 0, 29, 1, 0, 15}},
             {{Source::Kind::item, 16}, {22852, 0, 158, 0, 0, 23}},
             {{Source::Kind::item, 16}, {14465, 0, 29, 2, 0, 18}},
             {{Source::Kind::item, 17}, {14027, 0, 99, 0, 0, 24}},
             {{Source::Kind::item, 17}, {14027, 1, 124, 0, 0, 24}},
         },
         {.attributes = {342, 179, 799, 32, 50},
          .attributes_up = {181, 87, 657, 0, 0}, .health = 12404, .mana = 0,
          .resistances = {13060, 0, 0, 0, 10, 0, 0}, .resistances_up = {0, 0, 0, 0, 0, 0, 0},
          .power = 874, .power_up = 36, .ranged_power = 239, .ranged_power_up = 36, .ranged_power_percent = 0.0F,
          .damage = {196.90001F, 268.39999F, 0.0F, 0.0F, 232.10715F, 322.10715F},
          .times = {1600, 2000, 2500},
          .crits = {14.59854F, 9.55854F, 9.27854F},
          .block_value = 207, .block = 14.92F, .dodge = 12.95984F, .parry = 14.92F, .expertise = 6,
          .spell_crit = 0.0F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 0.0F, .mana_regen_casting = 0.0F,
          .ratings = {0, 244, 25, 0, 0, 20, 20, 0, 67, 67, 0, 0, 0, 0, 52, 52, 52, 0, 0, 0, 0, 0, 0, 0}}},
        // a night elf hunter of level 70, a two-handed weapon, a bow, arrows and their quiver.
        {4, 3,
         {3, 70, -0.0153200002F, 0.000250000012F, 0.0360199995F, 0.000125000006F,
          0.200000003F, 0.125F, 0.00932700001F,
          {3.94230795F, 2.36538506F, 18.9230785F, 23.6538467F, 7.88461494F, 15.7692327F, 15.7692327F,
           12.6153851F, 22.0769234F, 22.0769234F, 22.0769234F, 15.7692327F, 15.7692327F, 12.6153851F,
           39.4230804F, 39.4230804F, 39.4230804F, 15.7692327F, 15.7692327F, 15.7692327F, 3.94230795F,
           3.94230795F, 3.94230795F, 3.94230795F}},
         {.class_id = 3, .level = 70, .base = {{61, 156, 107, 77, 83}, 3568, 3383}, .defense_skill = 350,
          .weapon_skills = {350, 293, 350},
          .can_dual_wield = true, .can_parry = true, .can_block = false, .form = {}},
         {.weapons = {{{261.0F, 392.0F, 3500, false}, {}, {130.0F, 242.0F, 2800, false}}}, .off_hand_taken = false,
          .ammunition_min = 37.0F, .ammunition_max = 37.0F},
         31949,
         {
             {0, 23534, {3003, 0, 3112, 2758, 2735, 2882}, 0, 0, false}, {1, 31695, {}, 0, 0, false},
             {2, 28333, {0, 0, 3112, 3112, 0, 2859}, 0, 0, false}, {4, 29514, {2659}, 0, 0, false},
             {5, 25695, {0, 0, 3112, 2758, 0, 2895}, 0, 0, false}, {6, 27874, {3012}, 0, 0, false},
             {7, 28384, {}, 0, 0, false}, {8, 32809, {1593, 0, 2735, 0, 0, 2867}, 0, 0, false},
             {9, 29806, {1594}, 0, 0, false}, {10, 31729, {}, 0, 0, false}, {11, 29321, {}, 0, 0, false},
             {12, 31617, {}, 0, 0, false}, {13, 28041, {}, 0, 0, false},
             {14, 24259, {368, 0, 2726, 0, 0, 2941}, 0, 0, false}, {15, 27903, {2667}, 0, 0, false},
             {17, 31303, {664}, 0, 0, false}, {19, 21843, {}, 0, 0, false}, {20, 21843, {}, 0, 0, false},
             {21, 21843, {}, 0, 0, false}, {22, 29144, {}, 0, 0, false},
         },
         {
             {Channel::agility, Stage::base, 177.0F}, {Channel::agility, Stage::bonus, 8.0F},
             {Channel::armor, Stage::base, 4207.0F}, {Channel::damage + 2, Stage::bonus, 7.0F},
             {Channel::intellect, Stage::base, 157.0F}, {Channel::rating + 14, Stage::bonus, 36.0F},
             {Channel::rating + 15, Stage::bonus, 36.0F}, {Channel::rating + 16, Stage::bonus, 36.0F},
             {Channel::rating + 2, Stage::bonus, 21.0F}, {Channel::rating + 5, Stage::bonus, 52.0F},
             {Channel::rating + 6, Stage::bonus, 52.0F}, {Channel::rating + 8, Stage::bonus, 209.0F},
             {Channel::rating + 9, Stage::bonus, 209.0F}, {Channel::stamina, Stage::base, 245.0F},
             {Channel::stamina, Stage::bonus, 22.0F},
         },
         {
             {{Source::Kind::passive, 20583}, {20583, 0, 22, 8, 0, 10}},
             {{Source::Kind::passive, 20582}, {20582, 0, 49, 0, 0, 1}},
             {{Source::Kind::passive, 19431}, {19431, 0, 52, 0, 0, 5, true, 4}},
             {{Source::Kind::passive, 19511}, {19511, 0, 79, 127, 0, 5, true, 4}},
             {{Source::Kind::passive, 34484}, {34484, 0, 212, 3, 0, 45}},
             {{Source::Kind::passive, 34489}, {34489, 0, 167, 0, 0, 10}},
             {{Source::Kind::passive, 34476}, {34476, 0, 137, 1, 0, 2}},
             {{Source::Kind::passive, 34476}, {34476, 1, 137, 3, 0, 6}},
             {{Source::Kind::item, 0}, {15810, 0, 99, 0, 0, 44}},
             {{Source::Kind::item, 0}, {15810, 1, 124, 0, 0, 44}}, {{Source::Kind::item, 0}, {21365, 0, 85, 0, 0, 9}},
             {{Source::Kind::item, 0}, {15806, 0, 99, 0, 0, 34}},
             {{Source::Kind::item, 0}, {15806, 1, 124, 0, 0, 34}}, {{Source::Kind::item, 0}, {9139, 0, 99, 0, 0, 8}},
             {{Source::Kind::item, 0}, {9139, 1, 124, 0, 0, 8}}, {{Source::Kind::item, 1}, {14056, 0, 99, 0, 0, 50}},
             {{Source::Kind::item, 1}, {14056, 1, 124, 0, 0, 50}}, {{Source::Kind::item, 2}, {9330, 0, 99, 0, 0, 18}},
             {{Source::Kind::item, 2}, {9330, 1, 124, 0, 0, 18}}, {{Source::Kind::item, 2}, {9139, 0, 99, 0, 0, 8}},
             {{Source::Kind::item, 2}, {9139, 1, 124, 0, 0, 8}}, {{Source::Kind::item, 2}, {9139, 0, 99, 0, 0, 8}},
             {{Source::Kind::item, 2}, {9139, 1, 124, 0, 0, 8}}, {{Source::Kind::item, 4}, {15824, 0, 99, 0, 0, 76}},
             {{Source::Kind::item, 4}, {15824, 1, 124, 0, 0, 76}},
             {{Source::Kind::item, 4}, {27955, 0, 34, 0, 0, 150}},
             {{Source::Kind::item, 5}, {14056, 0, 99, 0, 0, 50}},
             {{Source::Kind::item, 5}, {14056, 1, 124, 0, 0, 50}}, {{Source::Kind::item, 5}, {9139, 0, 99, 0, 0, 8}},
             {{Source::Kind::item, 5}, {9139, 1, 124, 0, 0, 8}}, {{Source::Kind::item, 6}, {15812, 0, 99, 0, 0, 52}},
             {{Source::Kind::item, 6}, {15812, 1, 124, 0, 0, 52}}, {{Source::Kind::item, 6}, {21628, 0, 85, 0, 0, 7}},
             {{Source::Kind::item, 6}, {14056, 0, 99, 0, 0, 50}},
             {{Source::Kind::item, 6}, {14056, 1, 124, 0, 0, 50}},
             {{Source::Kind::item, 7}, {14056, 0, 99, 0, 0, 50}},
             {{Source::Kind::item, 7}, {14056, 1, 124, 0, 0, 50}}, {{Source::Kind::item, 8}, {9330, 0, 99, 0, 0, 18}},
             {{Source::Kind::item, 8}, {9330, 1, 124, 0, 0, 18}}, {{Source::Kind::item, 8}, {14027, 0, 99, 0, 0, 24}},
             {{Source::Kind::item, 8}, {14027, 1, 124, 0, 0, 24}},
             {{Source::Kind::item, 9}, {15809, 0, 99, 0, 0, 42}},
             {{Source::Kind::item, 9}, {15809, 1, 124, 0, 0, 42}}, {{Source::Kind::item, 9}, {21627, 0, 85, 0, 0, 6}},
             {{Source::Kind::item, 9}, {9334, 0, 99, 0, 0, 26}}, {{Source::Kind::item, 9}, {9334, 1, 124, 0, 0, 26}},
             {{Source::Kind::item, 10}, {14049, 0, 99, 0, 0, 40}},
             {{Source::Kind::item, 10}, {14049, 1, 124, 0, 0, 40}},
             {{Source::Kind::item, 11}, {14089, 0, 99, 0, 0, 36}},
             {{Source::Kind::item, 11}, {14089, 1, 124, 0, 0, 36}},
             {{Source::Kind::item, 14}, {15812, 0, 99, 0, 0, 52}},
             {{Source::Kind::item, 14}, {15812, 1, 124, 0, 0, 52}},
             {{Source::Kind::item, 14}, {9102, 0, 29, 1, 0, 12}},
             {{Source::Kind::item, 15}, {15816, 0, 99, 0, 0, 62}},
             {{Source::Kind::item, 15}, {15816, 1, 124, 0, 0, 62}},
             {{Source::Kind::item, 15}, {27970, 0, 99, 0, 0, 70}},
             {{Source::Kind::item, 15}, {27970, 1, 124, 0, 0, 70}},
             {{Source::Kind::item, 17}, {9332, 0, 99, 0, 0, 22}},
             {{Source::Kind::item, 17}, {9332, 1, 124, 0, 0, 22}},
             {{Source::Kind::item, 22}, {29414, 0, 141, 0, 0, 15, true, 4}},
         },
         {.attributes = {61, 359, 374, 247, 83},
          .attributes_up = {0, 200, 267, 166, 0}, .health = 7278, .mana = 6808,
          .resistances = {4925, 0, 0, 10, 0, 0, 0}, .resistances_up = {0, 0, 0, 0, 0, 0, 0},
          .power = 540, .power_up = 848, .ranged_power = 600, .ranged_power_up = 848, .ranged_power_percent = 0.1F,
          .damage = {608.0F, 739.0F, 99.64287F, 99.64287F, 581.97998F, 699.58002F},
          .times = {3500, 2000, 2435},
          .crits = {16.9099F, 14.6299F, 21.9099F},
          .block_value = 2, .block = 0.0F, .dodge = 11.01976F, .parry = 5.0F, .expertise = 0,
          .spell_crit = 6.6895F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 16.56658F, .mana_regen_casting = 4.4F,
          .ratings = {0, 0, 21, 0, 0, 52, 52, 0, 209, 209, 0, 0, 0, 0, 36, 36, 36, 0, 0, 0, 0, 0, 0, 0}}},
        // a gnome mage of level 70, a staff and a wand.
        {7, 8,
         {8, 70, 0.0345750004F, 0.00039999999F, 0.00907499995F, 0.000125000006F,
          0.121950999F, 0.0416669995F, 0.00932700001F,
          {3.94230795F, 2.36538506F, 18.9230785F, 23.6538467F, 7.88461494F, 15.7692327F, 15.7692327F,
           12.6153851F, 22.0769234F, 22.0769234F, 22.0769234F, 15.7692327F, 15.7692327F, 12.6153851F,
           39.4230804F, 39.4230804F, 39.4230804F, 15.7692327F, 15.7692327F, 15.7692327F, 3.94230795F,
           3.94230795F, 3.94230795F, 3.94230795F}},
         {.class_id = 8, .level = 70, .base = {{28, 42, 50, 154, 145}, 3393, 2241}, .defense_skill = 344,
          .weapon_skills = {208, 2, 344},
          .can_dual_wield = false, .can_parry = false, .can_block = false, .form = {}},
         {.weapons = {{{89.4F, 185.4F, 2000, false}, {}, {142.0F, 265.0F, 1800, true}}}, .off_hand_taken = false,
          .ammunition_min = 0.0F, .ammunition_max = 0.0F},
         0,
         {
             {0, 24266, {0, 0, 2740, 3111, 3111, 2868}, 0, 0, false}, {1, 31692, {}, 0, 0, false},
             {2, 30925, {}, 0, 0, false}, {4, 31717, {}, 0, 0, false},
             {5, 24395, {0, 0, 2761, 2740, 0, 2880}, 0, 0, false},
             {6, 24262, {2748, 0, 2740, 2761, 2761, 2882}, 0, 0, false}, {7, 31230, {929}, 0, 0, false},
             {8, 24250, {369, 0, 2761, 0, 0, 2884}, 0, 0, false}, {9, 25857, {}, 0, 0, false},
             {10, 31791, {}, 0, 0, false}, {11, 25606, {}, 0, 0, false}, {12, 25653, {}, 0, 0, false},
             {13, 28040, {}, 0, 0, false}, {14, 25777, {}, 0, 0, false}, {15, 24557, {2669}, 0, 0, false},
             {17, 25640, {}, 0, 0, false}, {19, 21841, {}, 0, 0, false}, {20, 21841, {}, 0, 0, false},
             {21, 21841, {}, 0, 0, false}, {22, 21841, {}, 0, 0, false},
         },
         {
             {Channel::armor, Stage::base, 960.0F}, {Channel::intellect, Stage::base, 158.0F},
             {Channel::rating + 10, Stage::bonus, 281.0F}, {Channel::rating + 14, Stage::bonus, 46.0F},
             {Channel::rating + 15, Stage::bonus, 46.0F}, {Channel::rating + 16, Stage::bonus, 46.0F},
             {Channel::rating + 7, Stage::bonus, 70.0F}, {Channel::spirit, Stage::base, 27.0F},
             {Channel::stamina, Stage::base, 204.0F}, {Channel::stamina, Stage::bonus, 30.0F},
         },
         {
             {{Source::Kind::passive, 20591}, {20591, 0, 137, 3, 0, 5}},
             {{Source::Kind::passive, 20592}, {20592, 0, 22, 64, 0, 10}},
             {{Source::Kind::passive, 31678}, {31678, 2, 79, 16, 0, 5}},
             {{Source::Kind::item, 0}, {28264, 0, 13, 126, 0, 46}},
             {{Source::Kind::item, 0}, {28264, 1, 135, 126, 0, 46}},
             {{Source::Kind::item, 0}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 0}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 0}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 0}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 0}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 0}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 1}, {13881, 0, 13, 126, 0, 29}},
             {{Source::Kind::item, 1}, {13881, 1, 135, 126, 0, 29}},
             {{Source::Kind::item, 2}, {18056, 0, 13, 126, 0, 40}},
             {{Source::Kind::item, 2}, {18056, 1, 135, 126, 0, 40}},
             {{Source::Kind::item, 4}, {17493, 0, 13, 126, 0, 44}},
             {{Source::Kind::item, 4}, {17493, 1, 135, 126, 0, 44}},
             {{Source::Kind::item, 5}, {14248, 0, 13, 126, 0, 21}},
             {{Source::Kind::item, 5}, {14248, 1, 135, 126, 0, 21}},
             {{Source::Kind::item, 5}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 5}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 5}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 5}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 6}, {28264, 0, 13, 126, 0, 46}},
             {{Source::Kind::item, 6}, {28264, 1, 135, 126, 0, 46}},
             {{Source::Kind::item, 6}, {31471, 0, 13, 126, 0, 35}},
             {{Source::Kind::item, 6}, {31471, 1, 135, 126, 0, 35}},
             {{Source::Kind::item, 6}, {31471, 2, 29, 2, 0, 20}}, {{Source::Kind::item, 6}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 6}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 6}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 6}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 6}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 6}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 7}, {14798, 0, 13, 126, 0, 30}},
             {{Source::Kind::item, 7}, {14798, 1, 135, 126, 0, 30}},
             {{Source::Kind::item, 7}, {13827, 0, 29, 2, 0, 7}},
             {{Source::Kind::item, 8}, {14798, 0, 13, 126, 0, 30}},
             {{Source::Kind::item, 8}, {14798, 1, 135, 126, 0, 30}},
             {{Source::Kind::item, 8}, {9108, 0, 29, 3, 0, 12}}, {{Source::Kind::item, 8}, {9395, 0, 13, 126, 0, 5}},
             {{Source::Kind::item, 8}, {9395, 1, 135, 126, 0, 5}},
             {{Source::Kind::item, 9}, {17367, 0, 13, 126, 0, 32}},
             {{Source::Kind::item, 9}, {17367, 1, 135, 126, 0, 32}},
             {{Source::Kind::item, 10}, {15715, 0, 13, 126, 0, 25}},
             {{Source::Kind::item, 10}, {15715, 1, 135, 126, 0, 25}},
             {{Source::Kind::item, 11}, {14254, 0, 13, 126, 0, 19}},
             {{Source::Kind::item, 11}, {14254, 1, 135, 126, 0, 19}},
             {{Source::Kind::item, 14}, {14799, 0, 13, 126, 0, 20}},
             {{Source::Kind::item, 14}, {14799, 1, 135, 126, 0, 20}},
             {{Source::Kind::item, 15}, {41973, 0, 13, 126, 0, 199}},
             {{Source::Kind::item, 15}, {41973, 1, 135, 126, 0, 199}},
             {{Source::Kind::item, 15}, {27974, 0, 13, 126, 0, 40}},
             {{Source::Kind::item, 15}, {27974, 1, 135, 126, 0, 40}},
             {{Source::Kind::item, 17}, {9343, 0, 13, 126, 0, 14}},
             {{Source::Kind::item, 17}, {9343, 1, 135, 126, 0, 14}},
         },
         {.attributes = {28, 42, 311, 339, 172},
          .attributes_up = {0, 0, 261, 178, 27}, .health = 6323, .mana = 7046,
          .resistances = {1044, 0, 0, 0, 0, 0, 10}, .resistances_up = {0, 0, 0, 0, 0, 0, 0},
          .power = 18, .power_up = 0, .ranged_power = 32, .ranged_power_up = 0, .ranged_power_percent = 0.0F,
          .damage = {91.97143F, 187.97142F, 0.0F, 0.0F, 142.0F, 265.0F},
          .times = {2000, 2000, 1800},
          .crits = {0.0F, 0.0F, 4.8975F},
          .block_value = 1, .block = 0.0F, .dodge = 4.8975F, .parry = 0.0F, .expertise = 0,
          .spell_crit = 17.87322F, .healing = 715, .spell_damage = {0, 715, 715, 715, 715, 715, 715},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.05F, 1.0F, 1.0F},
          .mana_regen = 29.53726F, .mana_regen_casting = 0.0F,
          .ratings = {0, 0, 0, 0, 0, 0, 0, 70, 0, 0, 281, 0, 0, 0, 46, 46, 46, 0, 0, 0, 0, 0, 0, 0}}},
        // a dwarf paladin of level 60, a mace and a shield, random suffixes, two blessings of its surroundings.
        {3, 2,
         {2, 60, 0.00651999982F, 0.000511999999F, 0.0333550014F, 0.000184999997F,
          0.263157994F, 0.125F, 0.0109999999F,
          {2.5F, 1.5F, 12.0F, 15.0F, 5.0F, 10.0F, 10.0F,
           8.0F, 14.0F, 14.0F, 14.0F, 10.0F, 10.0F, 8.0F,
           25.0F, 25.0F, 25.0F, 10.0F, 10.0F, 10.0F, 2.5F,
           2.5F, 2.5F, 2.5F}},
         {.class_id = 2, .level = 60, .base = {{107, 61, 103, 69, 74}, 1381, 1512}, .defense_skill = 296,
          .weapon_skills = {297, 193, 193},
          .can_dual_wield = false, .can_parry = true, .can_block = true, .form = {}},
         {.weapons = {{{68.0F, 127.0F, 2400, false}, {}, {}}}, .off_hand_taken = true,
          .ammunition_min = 0.0F, .ammunition_max = 0.0F},
         0,
         {
             {0, 29937, {}, 0, 0, false}, {1, 25058, {0, 0, 0, 0, 0, 0, 2804, 2824, 2822}, -39, 21, false},
             {2, 24948, {0, 0, 0, 0, 0, 0, 2802, 2806}, -13, 31, false}, {4, 28055, {1144}, 0, 0, false},
             {5, 14968, {0, 0, 0, 0, 0, 0, 369, 372}, 957, 0, false}, {6, 29945, {1843}, 0, 0, false},
             {7, 24919, {851, 0, 0, 0, 0, 0, 2803, 2804, 2824}, -36, 27, false}, {8, 16722, {1593}, 0, 0, false},
             {9, 24921, {1594, 0, 0, 0, 0, 0, 2805, 2802, 2803}, -41, 27, false}, {10, 25785, {}, 0, 0, false},
             {11, 29160, {}, 0, 0, false}, {12, 11122, {}, 0, 0, false}, {13, 17759, {}, 0, 0, false},
             {14, 15789, {2662}, 0, 0, false}, {15, 14487, {803}, 0, 0, false}, {16, 29917, {2654}, 0, 0, false},
             {17, 23201, {}, 0, 0, false}, {19, 21843, {}, 0, 0, false}, {20, 21843, {}, 0, 0, false},
             {21, 21843, {}, 0, 0, false}, {22, 22248, {}, 0, 0, false},
         },
         {
             {Channel::agility, Stage::base, 39.0F}, {Channel::agility, Stage::bonus, 34.0F},
             {Channel::armor, Stage::base, 6797.0F}, {Channel::armor, Stage::bonus, 160.0F},
             {Channel::block_value, Stage::base, 49.0F}, {Channel::intellect, Stage::base, 60.0F},
             {Channel::intellect, Stage::bonus, 25.0F}, {Channel::rating + 10, Stage::bonus, 23.0F},
             {Channel::spirit, Stage::base, 13.0F}, {Channel::spirit, Stage::bonus, 20.0F},
             {Channel::stamina, Stage::base, 98.0F}, {Channel::stamina, Stage::bonus, 42.0F},
             {Channel::strength, Stage::base, 59.0F}, {Channel::strength, Stage::bonus, 14.0F},
         },
         {
             {{Source::Kind::passive, 20596}, {20596, 0, 22, 16, 0, 10}},
             {{Source::Kind::passive, 20595}, {20595, 0, 52, 0, 0, 1, true, 0}},
             {{Source::Kind::passive, 20064}, {20064, 0, 47, 0, 0, 5}},
             {{Source::Kind::passive, 20147}, {20147, 0, 142, 1, 0, 10}},
             {{Source::Kind::passive, 20193}, {20193, 0, 54, 0, 0, 3, true, 1}},
             {{Source::Kind::passive, 20193}, {20193, 1, 55, 0, 0, 3, true, 1}},
             {{Source::Kind::passive, 20261}, {20261, 0, 137, 3, 0, 10}},
             {{Source::Kind::passive, 20121}, {20121, 0, 52, 0, 0, 5, true, 1}},
             {{Source::Kind::aura, 1}, {10293, 0, 22, 1, 0, 735}},
             {{Source::Kind::aura, 2}, {31462, 0, 85, 0, 0, 12}},
             {{Source::Kind::item, 0}, {9345, 0, 13, 126, 0, 16}},
             {{Source::Kind::item, 0}, {9345, 1, 135, 126, 0, 16}},
             {{Source::Kind::item, 0}, {21363, 0, 85, 0, 0, 5}},
             {{Source::Kind::item, 1}, {32706, 0, 13, 126, 0, 12}},
             {{Source::Kind::item, 1}, {32706, 1, 135, 126, 0, 12}},
             {{Source::Kind::item, 4}, {18058, 0, 13, 126, 0, 42}},
             {{Source::Kind::item, 4}, {18058, 1, 135, 126, 0, 42}},
             {{Source::Kind::item, 4}, {21618, 0, 85, 0, 0, 4}}, {{Source::Kind::item, 4}, {14433, 0, 29, 4, 0, 15}},
             {{Source::Kind::item, 5}, {9108, 0, 29, 3, 0, 12}}, {{Source::Kind::item, 5}, {9123, 0, 29, 0, 0, 12}},
             {{Source::Kind::item, 7}, {13368, 0, 29, 4, 0, 5}},
             {{Source::Kind::item, 7}, {32706, 0, 13, 126, 0, 16}},
             {{Source::Kind::item, 7}, {32706, 1, 135, 126, 0, 16}},
             {{Source::Kind::item, 8}, {14027, 0, 99, 0, 0, 24}},
             {{Source::Kind::item, 8}, {14027, 1, 124, 0, 0, 24}}, {{Source::Kind::item, 9}, {9334, 0, 99, 0, 0, 26}},
             {{Source::Kind::item, 9}, {9334, 1, 124, 0, 0, 26}},
             {{Source::Kind::item, 10}, {9342, 0, 13, 126, 0, 13}},
             {{Source::Kind::item, 10}, {9342, 1, 135, 126, 0, 13}},
             {{Source::Kind::item, 16}, {9342, 0, 13, 126, 0, 13}},
             {{Source::Kind::item, 16}, {9342, 1, 135, 126, 0, 13}},
             {{Source::Kind::item, 16}, {21361, 0, 85, 0, 0, 3}},
             {{Source::Kind::item, 16}, {27943, 0, 29, 3, 0, 12}},
         },
         {.attributes = {192, 134, 243, 194, 127},
          .attributes_up = {85, 73, 140, 119, 53}, .health = 3631, .mana = 4142,
          .resistances = {8640, 0, 0, 0, 10, 0, 0}, .resistances_up = {895, 0, 0, 0, 0, 0, 0},
          .power = 544, .power_up = 50, .ranged_power = 124, .ranged_power_up = 50, .ranged_power_percent = 0.0F,
          .damage = {169.82858F, 228.82858F, 0.0F, 0.0F, 0.0F, 0.0F},
          .times = {2400, 2000, 0},
          .crits = {12.3928F, 3.2328F, 3.2328F},
          .block_value = 57, .block = 4.84F, .dodge = 7.3528F, .parry = 9.84F, .expertise = 0,
          .spell_crit = 8.56736F, .healing = 112, .spell_damage = {0, 112, 112, 112, 112, 112, 112},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 24.25796F, .mana_regen_casting = 4.8F,
          .ratings = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
        // a human warlock of level 8, a staff.
        {1, 9,
         {9, 8, 0.0199999996F, 0.00136400003F, 0.0170000009F, 0.00113800005F,
          0.113636002F, 0.0454550013F, 0.029995F,
          {0.0961539969F, 0.75F, 6.0F, 7.5F, 2.5F, 0.384615004F, 0.384615004F,
           0.307691991F, 0.538461983F, 0.538461983F, 0.538461983F, 0.384615004F, 0.384615004F, 0.307691991F,
           0.961538017F, 0.961538017F, 0.961538017F, 0.384615004F, 0.384615004F, 0.384615004F, 0.0961539969F,
           0.0961539969F, 0.0961539969F, 0.0961539969F}},
         {.class_id = 9, .level = 8, .base = {{22, 22, 25, 29, 30}, 88, 167}, .defense_skill = 33,
          .weapon_skills = {1, 1, 1},
          .can_dual_wield = false, .can_parry = false, .can_block = false, .form = {}},
         {.weapons = {{{14.0F, 21.0F, 3100, false}, {}, {}}}, .off_hand_taken = false,
          .ammunition_min = 0.0F, .ammunition_max = 0.0F},
         0,
         {
             {4, 6266, {0, 0, 0, 0, 0, 0, 80, 83}, 757, 0, false}, {5, 4684, {}, 0, 0, false},
             {6, 2958, {}, 0, 0, false}, {7, 6148, {}, 0, 0, false}, {8, 3603, {}, 0, 0, false},
             {9, 9746, {}, 0, 0, false}, {14, 4658, {884}, 0, 0, false}, {15, 2257, {723}, 0, 0, false},
             {19, 14155, {}, 0, 0, false}, {20, 21841, {}, 0, 0, false}, {21, 21841, {}, 0, 0, false},
             {22, 21841, {}, 0, 0, false},
         },
         {
             {Channel::armor, Stage::base, 98.0F}, {Channel::armor, Stage::bonus, 50.0F},
             {Channel::spirit, Stage::base, 1.0F},
         },
         {
             {{Source::Kind::passive, 20597}, {20597, 0, 240, 0, 0, 5, true, 0}},
             {{Source::Kind::passive, 20598}, {20598, 0, 137, 4, 0, 10}},
             {{Source::Kind::passive, 20864}, {20864, 0, 240, 0, 0, 5, true, 0}},
             {{Source::Kind::item, 4}, {7469, 0, 29, 3, 0, 2}}, {{Source::Kind::item, 4}, {7475, 0, 29, 4, 0, 2}},
             {{Source::Kind::item, 15}, {13363, 0, 29, 3, 0, 3}},
         },
         {.attributes = {22, 22, 25, 34, 36},
          .attributes_up = {0, 0, 0, 5, 3}, .health = 158, .mana = 397,
          .resistances = {192, 0, 0, 0, 0, 0, 0}, .resistances_up = {50, 0, 0, 0, 0, 0, 0},
          .power = 12, .power_up = 0, .ranged_power = 12, .ranged_power_up = 0, .ranged_power_percent = 0.0F,
          .damage = {16.65714F, 23.65714F, 0.0F, 0.0F, 0.0F, 0.0F},
          .times = {3100, 2000, 0},
          .crits = {3.4408F, 3.4408F, 3.4408F},
          .block_value = 1, .block = 0.0F, .dodge = 4.7206F, .parry = 0.0F, .expertise = 0,
          .spell_crit = 5.5692F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 6.29638F, .mana_regen_casting = 0.0F,
          .ratings = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
        // a human rogue of level 40, a weapon in each hand.
        {1, 4,
         {4, 40, -0.00295000011F, 0.00057199999F, 0.0F, 0.0F,
          0.333332986F, 0.333332986F, 0.0F,
          {1.53846204F, 0.923076987F, 7.38461494F, 9.23076916F, 3.07692289F, 6.15384579F, 6.15384579F,
           4.92307711F, 8.6153841F, 8.6153841F, 8.6153841F, 6.15384579F, 6.15384579F, 4.92307711F,
           15.3846159F, 15.3846159F, 15.3846159F, 6.15384579F, 6.15384579F, 6.15384579F, 1.53846204F,
           1.53846204F, 1.53846204F, 1.53846204F}},
         {.class_id = 4, .level = 40, .base = {{55, 84, 52, 29, 37}, 703, 0}, .defense_skill = 186,
          .weapon_skills = {195, 193, 32},
          .can_dual_wield = true, .can_parry = true, .can_block = false, .form = {}},
         {.weapons = {{{31.0F, 58.0F, 1500, false}, {44.0F, 83.0F, 2400, false}, {43.0F, 65.0F, 2000, false}}},
          .off_hand_taken = false,
          .ammunition_min = 0.0F, .ammunition_max = 0.0F},
         0,
         {
             {0, 8176, {}, 0, 0, false}, {1, 12042, {0, 0, 0, 0, 0, 0, 92, 104}, 599, 0, false},
             {2, 10774, {}, 0, 0, false}, {4, 9887, {908, 0, 0, 0, 0, 0, 1095}, 360, 0, false},
             {5, 13117, {}, 0, 0, false}, {6, 9624, {18}, 0, 0, false}, {7, 7391, {904}, 0, 0, false},
             {8, 7484, {856, 0, 0, 0, 0, 0, 349}, 168, 0, false}, {9, 18238, {904}, 0, 0, false},
             {10, 2951, {}, 0, 0, false}, {11, 20964, {0, 0, 0, 0, 0, 0, 363}, 172, 0, false},
             {12, 5079, {}, 0, 0, false}, {14, 15382, {849, 0, 0, 0, 0, 0, 358}, 171, 0, false},
             {15, 6831, {943}, 0, 0, false}, {16, 1265, {943}, 0, 0, false}, {17, 13038, {}, 0, 0, false},
             {19, 14155, {}, 0, 0, false}, {20, 14155, {}, 0, 0, false}, {21, 14155, {}, 0, 0, false},
             {22, 21841, {}, 0, 0, false},
         },
         {
             {Channel::agility, Stage::base, 62.0F}, {Channel::armor, Stage::base, 706.0F},
             {Channel::armor, Stage::bonus, 32.0F}, {Channel::damage + 0, Stage::bonus, 3.0F},
             {Channel::damage + 1, Stage::bonus, 3.0F}, {Channel::stamina, Stage::base, 60.0F},
             {Channel::strength, Stage::base, 19.0F},
         },
         {
             {{Source::Kind::passive, 20597}, {20597, 0, 240, 0, 0, 5, true, 2}},
             {{Source::Kind::passive, 20598}, {20598, 0, 137, 4, 0, 10}},
             {{Source::Kind::passive, 20864}, {20864, 0, 240, 0, 0, 5, true, 0}},
             {{Source::Kind::passive, 13845}, {13845, 0, 54, 0, 0, 5, true, 7}},
             {{Source::Kind::passive, 13852}, {13852, 0, 122, 0, 0, 50}},
             {{Source::Kind::passive, 14142}, {14142, 0, 52, 0, 0, 5}},
             {{Source::Kind::item, 1}, {7492, 0, 29, 1, 0, 6}}, {{Source::Kind::item, 1}, {7504, 0, 29, 2, 0, 6}},
             {{Source::Kind::item, 4}, {13862, 0, 34, 0, 0, 50}}, {{Source::Kind::item, 4}, {14371, 0, 29, 1, 0, 18}},
             {{Source::Kind::item, 7}, {13365, 0, 29, 1, 0, 5}}, {{Source::Kind::item, 8}, {13372, 0, 29, 0, 0, 5}},
             {{Source::Kind::item, 8}, {9099, 0, 29, 1, 0, 9}}, {{Source::Kind::item, 9}, {7597, 0, 189, 768, 0, 14}},
             {{Source::Kind::item, 9}, {13365, 0, 29, 1, 0, 5}}, {{Source::Kind::item, 11}, {9331, 0, 99, 0, 0, 20}},
             {{Source::Kind::item, 11}, {9331, 1, 124, 0, 0, 20}},
             {{Source::Kind::item, 11}, {9101, 0, 29, 1, 0, 11}}, {{Source::Kind::item, 14}, {13364, 0, 29, 1, 0, 3}},
             {{Source::Kind::item, 14}, {9100, 0, 29, 1, 0, 10}},
         },
         {.attributes = {79, 213, 118, 29, 40},
          .attributes_up = {24, 129, 66, 0, 0}, .health = 1753, .mana = 0,
          .resistances = {1164, 0, 0, 0, 0, 0, 0}, .resistances_up = {32, 0, 0, 0, 0, 0, 0},
          .power = 352, .power_up = 20, .ranged_power = 243, .ranged_power_up = 20, .ranged_power_percent = 0.0F,
          .damage = {73.85715F, 100.85715F, 83.07858F, 112.32858F, 80.57143F, 102.57143F},
          .times = {1500, 2400, 2000},
          .crits = {18.3136F, 18.2336F, 11.7936F},
          .block_value = 2, .block = 0.0F, .dodge = 23.2172F, .parry = 4.44F, .expertise = 0,
          .spell_crit = 0.0F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 0.0F, .mana_regen_casting = 0.0F,
          .ratings = {0, 0, 0, 0, 0, 0, 0, 0, 14, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
        // a night elf druid of level 11, in no form, a staff.
        {4, 11,
         {11, 11, 0.00961000007F, 0.00149599998F, 0.0185150001F, 0.000926000008F,
          0.131578997F, 0.0625F, 0.0275849998F,
          {0.144231007F, 0.75F, 6.0F, 7.5F, 2.5F, 0.576923013F, 0.576923013F,
           0.461537987F, 0.807691991F, 0.807691991F, 0.807691991F, 0.576923013F, 0.576923013F, 0.461537987F,
           1.44230795F, 1.44230795F, 1.44230795F, 0.576923013F, 0.576923013F, 0.576923013F, 0.144231007F,
           0.144231007F, 0.144231007F, 0.144231007F}},
         {.class_id = 11, .level = 11, .base = {{23, 30, 25, 31, 33}, 144, 165}, .defense_skill = 50,
          .weapon_skills = {1, 1, 1},
          .can_dual_wield = false, .can_parry = false, .can_block = false, .form = {}},
         {.weapons = {{{26.0F, 40.0F, 3300, false}, {}, {}}},
          .off_hand_taken = false,
          .ammunition_min = 0.0F, .ammunition_max = 0.0F},
         0,
         {
             {4, 2087, {}, 0, 0, false}, {5, 1418, {}, 0, 0, false},
             {6, 6269, {0, 0, 0, 0, 0, 0, 1583}, 1548, 0, false}, {7, 796, {}, 0, 0, false},
             {8, 6519, {724}, 0, 0, false}, {9, 6541, {0, 0, 0, 0, 0, 0, 76, 80}, 233, 0, false},
             {14, 6542, {0, 0, 0, 0, 0, 0, 79, 82}, 754, 0, false},
             {15, 4570, {0, 0, 0, 0, 0, 0, 72, 69}, 1182, 0, false}, {19, 21841, {}, 0, 0, false},
             {20, 14155, {}, 0, 0, false}, {21, 14155, {}, 0, 0, false}, {22, 21841, {}, 0, 0, false},
         },
         {
             {Channel::armor, Stage::base, 232.0F}, {Channel::stamina, Stage::base, 1.0F},
             {Channel::strength, Stage::base, 2.0F},
         },
         {
             {{Source::Kind::passive, 20583}, {20583, 0, 22, 8, 0, 10}},
             {{Source::Kind::passive, 20582}, {20582, 0, 49, 0, 0, 1}},
             {{Source::Kind::item, 6}, {9137, 0, 99, 0, 0, 4}}, {{Source::Kind::item, 6}, {9137, 1, 124, 0, 0, 4}},
             {{Source::Kind::item, 8}, {13369, 0, 29, 2, 0, 3}}, {{Source::Kind::item, 9}, {7473, 0, 29, 1, 0, 3}},
             {{Source::Kind::item, 9}, {7469, 0, 29, 3, 0, 2}}, {{Source::Kind::item, 14}, {7468, 0, 29, 3, 0, 1}},
             {{Source::Kind::item, 14}, {7474, 0, 29, 4, 0, 1}}, {{Source::Kind::item, 15}, {7478, 0, 29, 2, 0, 2}},
             {{Source::Kind::item, 15}, {7465, 0, 29, 0, 0, 2}},
         },
         {.attributes = {27, 33, 31, 34, 34},
          .attributes_up = {4, 3, 6, 3, 1}, .health = 274, .mana = 395,
          .resistances = {298, 0, 0, 10, 0, 0, 0}, .resistances_up = {0, 0, 0, 0, 0, 0, 0},
          .power = 34, .power_up = 4, .ranged_power = 23, .ranged_power_up = 4, .ranged_power_percent = 0.0F,
          .damage = {34.95715F, 48.95715F, 3.21429F, 3.21429F, 7.36429F, 7.36429F},
          .times = {3300, 2000, 0},
          .crits = {3.7378F, 3.7378F, 3.7378F},
          .block_value = 1, .block = 0.0F, .dodge = 7.3265F, .parry = 0.0F, .expertise = 0,
          .spell_crit = 4.9999F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F},
          .mana_regen = 5.46879F, .mana_regen_casting = 0.0F,
          .ratings = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
        // a dwarf hunter of level 57, a weapon in each hand, a gun.
        {3, 3,
         {3, 57, -0.0153200002F, 0.000321F, 0.0360199995F, 0.000174999994F,
          0.200000003F, 0.125F, 0.0113420002F,
          {2.35576892F, 1.41346097F, 11.3076925F, 14.1346159F, 4.71153784F, 9.42307663F, 9.42307663F,
           7.53846216F, 13.1923084F, 13.1923084F, 13.1923084F, 9.42307663F, 9.42307663F, 7.53846216F,
           23.5576935F, 23.5576935F, 23.5576935F, 9.42307663F, 9.42307663F, 9.42307663F, 2.35576892F,
           2.35576892F, 2.35576892F, 2.35576892F}},
         {.class_id = 3, .level = 57, .base = {{55, 114, 88, 61, 66}, 1328, 1630}, .defense_skill = 250,
          .weapon_skills = {257, 257, 280},
          .can_dual_wield = true, .can_parry = true, .can_block = false, .form = {}},
         {.weapons = {{{53.0F, 100.0F, 2100, false}, {59.0F, 111.0F, 2600, false}, {61.0F, 114.0F, 2300, false}}},
          .off_hand_taken = false,
          .ammunition_min = 13.0F, .ammunition_max = 13.0F},
         11284,
         {
             {0, 24810, {0, 0, 0, 0, 0, 0, 2802, 2803, 2825}, -40, 37, false},
             {1, 12045, {0, 0, 0, 0, 0, 0, 2078, 93}, 1768, 0, false}, {2, 11874, {}, 0, 0, false},
             {4, 19128, {}, 0, 0, false}, {5, 10233, {0, 0, 0, 0, 0, 0, 363, 371}, 616, 0, false},
             {6, 13130, {1843}, 0, 0, false}, {7, 10119, {904, 0, 0, 0, 0, 0, 368, 371}, 617, 0, false},
             {8, 13135, {1593}, 0, 0, false}, {9, 8305, {1594}, 0, 0, false},
             {10, 20964, {0, 0, 0, 0, 0, 0, 93, 350}, 436, 0, false},
             {11, 21768, {0, 0, 0, 0, 0, 0, 358, 366}, 613, 0, false}, {12, 12846, {}, 0, 0, false},
             {13, 21760, {}, 0, 0, false}, {14, 10159, {849, 0, 0, 0, 0, 0, 349, 359}, 442, 0, false},
             {15, 12774, {}, 0, 0, false}, {16, 15237, {0, 0, 0, 0, 0, 0, 358}, 171, 0, false},
             {17, 13146, {664}, 0, 0, false}, {19, 21841, {}, 0, 0, false}, {20, 21841, {}, 0, 0, false},
             {21, 21841, {}, 0, 0, false}, {22, 8218, {}, 0, 0, false},
         },
         {
             {Channel::agility, Stage::base, 70.0F}, {Channel::agility, Stage::bonus, 19.0F},
             {Channel::armor, Stage::base, 1793.0F}, {Channel::armor, Stage::bonus, 40.0F},
             {Channel::damage + 2, Stage::bonus, 7.0F}, {Channel::intellect, Stage::base, 31.0F},
             {Channel::spirit, Stage::base, 19.0F}, {Channel::stamina, Stage::base, 19.0F},
             {Channel::stamina, Stage::bonus, 29.0F}, {Channel::strength, Stage::base, 19.0F},
         },
         {
             {{Source::Kind::passive, 20596}, {20596, 0, 22, 16, 0, 10}},
             {{Source::Kind::passive, 20595}, {20595, 0, 52, 0, 0, 1, true, 4}},
             {{Source::Kind::passive, 19587}, {19587, 1, 133, 0, 0, 5}},
             {{Source::Kind::passive, 19612}, {19612, 1, 142, 1, 0, 10}},
             {{Source::Kind::passive, 19431}, {19431, 0, 52, 0, 0, 5, true, 4}},
             {{Source::Kind::passive, 34470}, {34470, 0, 140, 0, 0, 20}},
             {{Source::Kind::passive, 34465}, {34465, 0, 49, 0, 0, 3}},
             {{Source::Kind::aura, 3}, {35060, 0, 79, 127, 0, 1}},
             {{Source::Kind::item, 0}, {32710, 0, 99, 0, 0, 38}},
             {{Source::Kind::item, 0}, {32710, 1, 124, 0, 0, 38}},
             {{Source::Kind::item, 1}, {13669, 0, 189, 4, 0, 12}}, {{Source::Kind::item, 1}, {7493, 0, 29, 1, 0, 7}},
             {{Source::Kind::item, 5}, {9101, 0, 29, 1, 0, 11}}, {{Source::Kind::item, 5}, {9119, 0, 29, 2, 0, 12}},
             {{Source::Kind::item, 7}, {13365, 0, 29, 1, 0, 5}}, {{Source::Kind::item, 7}, {9102, 0, 29, 1, 0, 12}},
             {{Source::Kind::item, 7}, {9119, 0, 29, 2, 0, 12}}, {{Source::Kind::item, 8}, {14027, 0, 99, 0, 0, 24}},
             {{Source::Kind::item, 8}, {14027, 1, 124, 0, 0, 24}}, {{Source::Kind::item, 9}, {9334, 0, 99, 0, 0, 26}},
             {{Source::Kind::item, 9}, {9334, 1, 124, 0, 0, 26}}, {{Source::Kind::item, 10}, {9331, 0, 99, 0, 0, 20}},
             {{Source::Kind::item, 10}, {9331, 1, 124, 0, 0, 20}}, {{Source::Kind::item, 10}, {7493, 0, 29, 1, 0, 7}},
             {{Source::Kind::item, 10}, {9104, 0, 29, 3, 0, 8}}, {{Source::Kind::item, 11}, {9100, 0, 29, 1, 0, 10}},
             {{Source::Kind::item, 11}, {9118, 0, 29, 2, 0, 11}}, {{Source::Kind::item, 13}, {7516, 0, 189, 2, 0, 5}},
             {{Source::Kind::item, 14}, {13364, 0, 29, 1, 0, 3}}, {{Source::Kind::item, 14}, {9099, 0, 29, 1, 0, 9}},
             {{Source::Kind::item, 14}, {9106, 0, 29, 3, 0, 10}},
             {{Source::Kind::item, 15}, {7597, 0, 189, 768, 0, 14}},
             {{Source::Kind::item, 16}, {9100, 0, 29, 1, 0, 10}},
             {{Source::Kind::item, 22}, {14827, 0, 141, 0, 0, 13, true, 4}},
         },
         {.attributes = {74, 277, 171, 110, 85},
          .attributes_up = {19, 163, 83, 49, 19}, .health = 3001, .mana = 3000,
          .resistances = {2566, 0, 0, 0, 10, 0, 0}, .resistances_up = {40, 0, 0, 0, 0, 0, 0},
          .power = 445, .power_up = 108, .ranged_power = 381, .ranged_power_up = 108, .ranged_power_percent = 0.0F,
          .damage = {137.30951F, 184.77951F, 81.56472F, 107.82472F, 179.71907F, 233.24907F},
          .times = {2100, 2600, 1696},
          .crits = {7.30092F, 7.30092F, 14.22092F},
          .block_value = 2, .block = 0.0F, .dodge = 11.54132F, .parry = 3.72F, .expertise = 0,
          .spell_crit = 5.527F, .healing = 0, .spell_damage = {0, 0, 0, 0, 0, 0, 0},
          .spell_factor = {1.01F, 1.01F, 1.01F, 1.01F, 1.01F, 1.01F, 1.01F},
          .mana_regen = 10.11125F, .mana_regen_casting = 0.0F,
          .ratings = {0, 5, 12, 0, 0, 0, 0, 0, 14, 14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
    };
    return characters;
}

} // namespace cm::stats::test
