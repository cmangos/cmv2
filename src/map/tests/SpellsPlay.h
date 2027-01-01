// SPDX-License-Identifier: MIT
// A world where the players know spells: a few of them, as the clients have them but for what does not matter here; and tables of ours.
#pragma once

#include "map/World.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Effects.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"

#include "game/client/packets/Chat.h"
#include "game/client/packets/Spells.h"
#include "game/spells/Attributes.h"
#include "game/client/packets/Update.h"
#include "game/client/packets/World.h"

#include <boost/test/data/monomorphic.hpp>
#include <boost/test/data/test_case.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

namespace cm::link
{

inline std::ostream& boost_test_print_type(std::ostream& to, Expansion version)
{
    return to << to_string(version);
}

} // namespace cm::link

namespace cm::map::test
{

using namespace std::chrono_literals;
using client::Field;
using client::Opcode;
using link::Expansion;

inline auto const each_version = boost::unit_test::data::make(std::array{Expansion::classic, Expansion::tbc, Expansion::wotlk});

inline constexpr std::uint8_t warrior = 1;
inline constexpr std::uint8_t priest = 5;
inline constexpr float home_x = -8949.95F;
inline constexpr float home_y = -132.493F;
inline constexpr float home_z = 83.5312F;

namespace id
{
inline constexpr std::uint32_t lesser_heal = 2050;
inline constexpr std::uint32_t fortitude = 1243;
inline constexpr std::uint32_t fortitude_2 = 1244;
inline constexpr std::uint32_t prayer_of_fortitude = 21562;
inline constexpr std::uint32_t renew = 139;
inline constexpr std::uint32_t battle_stance = 2457;
inline constexpr std::uint32_t defensive_stance = 71;
inline constexpr std::uint32_t of_battle_stance = 21156;
inline constexpr std::uint32_t of_defensive_stance = 7376;
inline constexpr std::uint32_t sprint = 2983;
inline constexpr std::uint32_t hearthstone = 8690;
inline constexpr std::uint32_t evocation = 12051;
inline constexpr std::uint32_t fireball = 133;
inline constexpr std::uint32_t quick_heals = 14908;   // a passive: half a second less for the heals
inline constexpr std::uint32_t great_strength = 20262; // a passive: 10 % more stamina
inline constexpr std::uint32_t in_battle = 60001;      // a passive that acts in battle stance alone
inline constexpr std::uint32_t with_a_sword = 60002;   // with a sword in hand
inline constexpr std::uint32_t teaches = 60003;        // renew
inline constexpr std::uint32_t gives_mana = 60004;
inline constexpr std::uint32_t hides = 60005;          // recovers from its end on
inline constexpr std::uint32_t drink = 60006;
inline constexpr std::uint32_t curse = 60007;          // on a friend, for the tests: slower
inline constexpr std::uint32_t stacking = 60008;
inline constexpr std::uint32_t plate = 750;            // lets one wear it
inline constexpr std::uint32_t strike = 78;
inline constexpr std::uint32_t strike_2 = 284; // takes its place
inline constexpr std::uint32_t presence = 6562; // a passive for its group too
inline constexpr std::uint32_t of_its_pet = 60010; // a passive that acts on its pet alone
inline constexpr std::uint32_t grows = 60011;      // a passive: two more of agility a level
inline constexpr std::uint32_t skilled = 60012;    // a passive: five of defense
inline constexpr std::uint32_t ghost = 8326;
inline constexpr std::uint32_t wisp = 20584;
inline constexpr std::uint32_t resurrection = 2006;
inline constexpr std::uint32_t jumper_cables = 8342; // a part of what it had
inline constexpr std::uint32_t slow_fall = 130;
inline constexpr std::uint32_t safe_fall = 1860;
inline constexpr std::uint32_t duel = 7266;
inline constexpr std::uint32_t begs = 7267;
inline constexpr std::uint32_t sleep = 60013;    // on an enemy: until it is struck
inline constexpr std::uint32_t mud_too = 60014;  // on an enemy, whatever strikes it
inline constexpr std::uint32_t bandage = 60015;  // a channel that a blow ends
inline constexpr std::uint32_t with_blood = 60016; // costs health
inline constexpr std::uint32_t like_a_tick = 60017;  // two that harm and disturb no cast
inline constexpr std::uint32_t quiet = 60018;
inline constexpr std::uint32_t cat = 768;
inline constexpr std::uint32_t bear = 5487;
inline constexpr std::uint32_t furor = 17060; // a passive
inline constexpr std::uint32_t vitality = 60131;    // a passive: a quarter more of energy
inline constexpr std::uint32_t anger = 60132;       // a passive: 17 tenths of rage for five seconds
inline constexpr std::uint32_t butchery = 60133;    // a passive: 20 of runic power, likewise
inline constexpr std::uint32_t quick_runes = 60130; // a passive: those of blood come back twice as fast
inline constexpr std::uint32_t steady = 60019;       // a cast that no blow puts back
inline constexpr std::uint32_t frostbolt = 116;       // it flies: slower, then harmed; in 3.3.5a, healed for less too
inline constexpr std::uint32_t shock = 8042;          // it does not: harmed, then slower
inline constexpr std::uint32_t drains = 60020;        // health: nothing does it yet
inline constexpr std::uint32_t barrier = 60021;
inline constexpr std::uint32_t mana_barrier = 60022;
inline constexpr std::uint32_t lucky = 60023;         // passives: half of its spells are critical
inline constexpr std::uint32_t resists_fire = 60024;
inline constexpr std::uint32_t takes_less = 60025;    // a tenth
inline constexpr std::uint32_t burns_more = 60026;    // half as much again
inline constexpr std::uint32_t fire_power = 60027;
inline constexpr std::uint32_t resists_frost = 60028;
inline constexpr std::uint32_t resists_snares = 60030;
inline constexpr std::uint32_t together = 60031;      // harms, and gives mana to who casts it: both or none
inline constexpr std::uint32_t holds = 60032;         // a channel: slower while it lasts
inline constexpr std::uint32_t on_anyone = 60033;     // harms a unit of whatever side
inline constexpr std::uint32_t shot = 60029;          // with a bow: 50 more, at 40 yards a second
inline constexpr std::uint32_t incinerate = 29722;    // has a rule that no row says
inline constexpr std::uint32_t flurry = 60040;       // strikes 30 % faster
inline constexpr std::uint32_t until_it_strikes = 60041; // an aura that ends when its player strikes
inline constexpr std::uint32_t defends = 60042;      // a passive: it can parry and block
inline constexpr std::uint32_t pain = 589;            // every 3 s, for 15 s
inline constexpr std::uint32_t immolate = 348;        // it too, then harmed at once
inline constexpr std::uint32_t venom = 60200;         // up to three times on someone
inline constexpr std::uint32_t withers = 60201;       // a twentieth of its health
inline constexpr std::uint32_t at_once = 60202;       // and when it is put, since 2.4.3
inline constexpr std::uint32_t drain_life = 689;      // a channel, every second
inline constexpr std::uint32_t shadow_power = 60203;  // passives
inline constexpr std::uint32_t resists_shadow = 60204;
inline constexpr std::uint32_t shadow_shield = 60205;
inline constexpr std::uint32_t critical_pains = 60206; // 3.3.5a: the ticks of that spell may be
inline constexpr std::uint32_t agony = 980;            // a script's
inline constexpr std::uint32_t bleeds = 60207;         // as a Rend
inline constexpr std::uint32_t no_shadow = 60208;      // no damage of it
inline constexpr std::uint32_t with_the_swing = 60480; // mud, in place of the next swing
inline constexpr std::uint32_t mine = 60481;           // two ranks of what one puts on oneself
inline constexpr std::uint32_t mine_2 = 60482;
inline constexpr std::uint32_t once_only = 60009; // makes the next spell quicker, and stacks: nothing counts its charges
inline constexpr std::uint32_t sinister = 60300;   // with a weapon: as much as it for a normal speed and 68, and a point of combo
inline constexpr std::uint32_t backstab = 60301;   // as much and 150, then half as much again of all that, and a point
inline constexpr std::uint32_t eviscerate = 60302; // finishes: 54, and 170 for each point
inline constexpr std::uint32_t hamstring = 60303;  // blocked, it does nothing
inline constexpr std::uint32_t off_handed = 60304;
inline constexpr std::uint32_t bash = 60305;       // stops a cast
inline constexpr std::uint32_t overpower = 60306;  // neither dodged, nor parried, nor blocked; finishes
inline constexpr std::uint32_t premeditation = 60307; // two points, for a time
inline constexpr std::uint32_t slice = 60308;      // finishes, on oneself: lasts by the points
inline constexpr std::uint32_t hammer = 60309;     // of light: from afar, with no weapon
inline constexpr std::uint32_t takes_more = 60310; // half as much again, of all schools
inline constexpr std::uint32_t untouchable = 60311; // immune to what is physical
inline constexpr std::uint32_t heroic = 60313;     // in place of the next swing: 30 more
inline constexpr std::uint32_t nimble = 60312;     // a passive: dodges, and strikes critically, ten times more in a hundred
inline constexpr std::uint32_t avenges = 60800;     // passives, that set something off. When it strikes critically, before that is told...
inline constexpr std::uint32_t avenged = 60801;     // ...stronger, on oneself
inline constexpr std::uint32_t unbridled = 60802;   // when it strikes...
inline constexpr std::uint32_t gives_rage = 60803;  // ...ten of rage
inline constexpr std::uint32_t enlightens = 60804;  // on an enemy: who strikes it...
inline constexpr std::uint32_t enlightened = 60805; // ...has mana, through walls
inline constexpr std::uint32_t burns_back = 60806;  // on oneself, twice: who strikes it takes 30
inline constexpr std::uint32_t arcane_mind = 60807; // when a spell of its harms...
inline constexpr std::uint32_t arcane_power = 60808; // ...an aura on oneself
inline constexpr std::uint32_t sparks = 60809;      // when it strikes...
inline constexpr std::uint32_t growth = 60830;      // half as big again
inline constexpr std::uint32_t growth_too = 60831;  // three tenths more: with the other, eight
inline constexpr std::uint32_t spark = 60810;       // ...a spell that harms
inline constexpr std::uint32_t illuminated = 60811; // a heal: three fifths of what it cost
inline constexpr std::uint32_t begins_nothing = 60812; // when it strikes, a spell that is not done here
inline constexpr std::uint32_t for_nothing = 60813; // the same, as something one casts
inline constexpr std::uint32_t suffers = 60814;     // a shock makes the pain last
inline constexpr std::uint32_t warms_up = 60815;    // ten of rage every few seconds
inline constexpr std::uint32_t slowly = 60816;      // ten of rage when a tick of its harms
inline constexpr std::uint32_t sends_back = 60817;  // an aura that nothing does here, though what it sets off besides is
inline constexpr std::uint32_t only_counts = 60818; // an event only spends its charge: nobody says what it is for
inline constexpr std::uint32_t retorts = 60819;     // a passive: ten of rage when it is dodged
inline constexpr std::uint32_t shoots = 61400;      // with a bow, again and again
inline constexpr std::uint32_t soul_shield = 17; // on a friend: 100 of any damage; then no other for a while
inline constexpr std::uint32_t red_potion = 61403;  // 40 of health; blue_potion: 40 of mana
inline constexpr std::uint32_t blue_potion = 61404;
inline constexpr std::uint32_t weakened_soul = 6788;
inline constexpr std::uint32_t wand = 61401;        // with a wand, likewise: a step or another spell ends it
// Each should cast a spell every five seconds, and names none.
inline constexpr std::uint32_t names_none = 61300;       // besides what it does, as a cat's form
inline constexpr std::uint32_t names_none_alone = 61301; // and does nothing else
inline constexpr std::uint32_t names_none_but_holds = 61302; // and says how much
} // namespace id

// What the client does not say of these.
inline constexpr std::string_view small_procs = "* 60800 0 on=crit\n* 60804 0 cast=60805 to=other\n* 60811 0 of=cost part=60\n* 60814 0 bits=11:1 to=other do=renew cast_bits=6:8000\n* 60817 0 cast=60803\n* 60818 0 do=spend\n* 60819 0 on=dodge\n";

inline gamedata::Spell spell(std::uint32_t number, std::string_view name)
{
    gamedata::Spell out;
    out.id = number;
    out.name = name;
    out.equipped_item_class = -1;
    out.range_index = 1;
    out.spell_level = 1;
    out.start_recovery_category = 133;
    out.start_recovery_time = 1500;
    out.school_mask = 2;
    return out;
}

struct Effect
{
    std::uint8_t effect = 0;
    std::uint8_t target = 0;
    std::int32_t amount = 0;
    std::uint16_t aura = 0;
    std::int32_t misc = 0;
    std::uint32_t period = 0;
    std::int32_t trigger = 0;
};
inline void add(gamedata::Spell& to, Effect const& effect)
{
    auto const i = static_cast<std::size_t>(std::ranges::find(to.effect, 0) - to.effect.begin());
    to.effect.at(i) = effect.effect;
    to.implicit_target_a.at(i) = effect.target;
    to.effect_base_points.at(i) = effect.amount - 1;
    to.effect_die_sides.at(i) = 1;
    to.effect_aura.at(i) = effect.aura;
    to.effect_misc_value.at(i) = effect.misc;
    to.effect_aura_period.at(i) = effect.period;
    to.effect_trigger_spell.at(i) = effect.trigger;
}

inline Magic small_magic(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t a_friend = 21;
    constexpr std::uint8_t an_enemy = 6;
    std::vector<gamedata::Spell> all;
    auto const make = [&](std::uint32_t number, std::string_view name, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        BOOST_REQUIRE_MESSAGE(!std::ranges::contains(all, number, &gamedata::Spell::id), name << ": the number " << number << " is that of another spell of these tests");
        auto& out = all.emplace_back(spell(number, name));
        for (auto const& one : effects)
            add(out, one);
        return out;
    };
    all.reserve(256);

    auto& heal = make(id::lesser_heal, "Lesser Heal", {{.effect = 10, .target = a_friend, .amount = 50}});
    heal.casting_time_index = 16;
    heal.interrupt_flags = 0x0F;
    heal.prevention_type = 1;
    heal.mana_cost = 30;
    heal.range_index = 5;
    heal.spell_class_set = 6;
    heal.spell_class_mask = {0x400, 0, 0};
    for (auto const& [number, level, amount] : {std::tuple{id::fortitude, 1, 3}, std::tuple{id::fortitude_2, 12, 8}, std::tuple{id::prayer_of_fortitude, 48, 54}})
    {
        auto& one = make(number, "Power Word: Fortitude", {{.effect = 6, .target = a_friend, .amount = amount, .aura = 29, .misc = 2}});
        one.duration_index = 30;
        one.mana_cost = 60;
        one.range_index = 5;
        one.spell_level = static_cast<std::uint16_t>(level);
        one.spell_class_set = 6;
        one.spell_class_mask = {8, 0, 0};
    }
    auto& renew = make(id::renew, "Renew", {{.effect = 6, .target = a_friend, .amount = 9, .aura = 8, .period = 3000}});
    renew.duration_index = 8;
    renew.mana_cost = 30;
    renew.range_index = 5;
    renew.spell_class_set = 6;
    renew.spell_class_mask = {0x40, 0, 0};
    for (auto const& [number, form] : {std::pair{id::battle_stance, 17}, std::pair{id::defensive_stance, 18}})
    {
        auto& stance = make(number, form == 17 ? "Battle Stance" : "Defensive Stance", {{.effect = 6, .target = itself, .aura = 36, .misc = form}});
        stance.attributes = 0x10;
        stance.duration_index = 21;
        stance.start_recovery_time = 0;
        stance.start_recovery_category = 0;
        stance.category = 47;
        stance.category_recovery_time = 1000;
        stance.spell_class_set = 4;
        stance.attributes_ex_c = 0x100000;
    }
    make(id::of_battle_stance, "Battle Stance Passive", {{.effect = 6, .target = itself, .amount = 0, .aura = 10, .misc = 127}}).attributes = 0x1C0;
    make(id::of_defensive_stance, "Defensive Stance Passive", {{.effect = 6, .target = itself, .amount = 10, .aura = 101, .misc = 1}}).attributes = 0x1C0;
    auto& sprint = make(id::sprint, "Sprint", {{.effect = 6, .target = itself, .amount = 50, .aura = 31}});
    sprint.attributes = 0x10;
    sprint.duration_index = 8;
    sprint.recovery_time = 300'000;
    sprint.start_recovery_time = 0;
    auto& stone = make(id::hearthstone, "Hearthstone", {{.effect = 5, .target = itself}, {.effect = 77}});
    stone.implicit_target_b[0] = world::home;
    stone.casting_time_index = 7;
    stone.interrupt_flags = 31;
    stone.recovery_time = 0;
    stone.category = 89;
    stone.category_recovery_time = 3'600'000;
    auto& channel = make(id::evocation, "Evocation", {{.effect = 6, .target = itself, .amount = 100, .aura = 24, .misc = 0, .period = 2000}});
    channel.attributes_ex = 4;
    channel.channel_interrupt_flags = 0x4000 | 8;
    channel.duration_index = 31;
    auto& ball = make(id::fireball, "Fireball", {{.effect = 2, .target = an_enemy, .amount = 20}});
    ball.casting_time_index = 16;
    ball.range_index = 5;
    ball.defense_type = 1;
    ball.interrupt_flags = 0x0F;
    ball.school_mask = 4;
    ball.effect_bonus_coefficient[0] = 0.4F;
    auto& bolt = version == Expansion::wotlk
        ? make(id::frostbolt, "Frostbolt", {{.effect = 6, .target = an_enemy, .amount = -40, .aura = 33}, {.effect = 2, .target = an_enemy, .amount = 20},
                                               {.effect = 6, .target = an_enemy, .amount = -20, .aura = 118, .misc = 127}})
        : make(id::frostbolt, "Frostbolt", {{.effect = 6, .target = an_enemy, .amount = -40, .aura = 33}, {.effect = 2, .target = an_enemy, .amount = 20}});
    auto& shock = make(id::shock, "Shock", {{.effect = 2, .target = an_enemy, .amount = 20}, {.effect = 6, .target = an_enemy, .amount = -40, .aura = 33}});
    for (auto* const one : {&bolt, &shock})
    {
        one->range_index = 5;
        one->defense_type = 1;
        one->school_mask = 16;
        one->duration_index = 8;
        one->start_recovery_time = 0;
    }
    bolt.speed = 28;
    shock.mechanic = 11;
    shock.spell_class_set = 11;
    shock.spell_class_mask = {1, 0, 0};
    make(id::drains, "Drains", {{.effect = 9, .target = an_enemy, .amount = 20}}).range_index = 5;
    auto& together = make(id::together, "Together", {{.effect = 2, .target = an_enemy, .amount = 20}, {.effect = 30, .target = itself, .amount = 25, .misc = 0}});
    together.range_index = 5;
    together.defense_type = 1;
    together.attributes_ex = 0x04000000;
    together.start_recovery_time = 0;
    auto& holds = make(id::holds, "Holds", {{.effect = 6, .target = an_enemy, .amount = -40, .aura = 33}});
    holds.range_index = 5;
    holds.defense_type = 1;
    holds.attributes_ex = 4;
    holds.duration_index = 31;
    holds.start_recovery_time = 0;
    make(id::on_anyone, "On Anyone", {{.effect = 2, .target = 25, .amount = 20}}).range_index = 5;
    auto& shot = make(id::shot, "Shot", {{.effect = 58, .target = an_enemy, .amount = 50}});
    shot.range_index = 5;
    shot.defense_type = 3;
    shot.attributes = 0x12;
    shot.school_mask = 1;
    shot.speed = 40;
    shot.start_recovery_time = 0;
    auto& swung = make(id::with_the_swing, "With The Swing", {{.effect = 6, .target = an_enemy, .amount = -30, .aura = 33}});
    swung.attributes = 0x404;
    swung.power_type = 1;
    swung.mana_cost = 150;
    swung.start_recovery_time = 0;
    swung.duration_index = 8;
    for (auto const number : {id::mine, id::mine_2})
    {
        auto& one = make(number, "Mine", {{.effect = 6, .target = itself, .amount = number == id::mine ? 1 : 2, .aura = 29, .misc = 1}});
        one.spell_level = number == id::mine ? 1 : 10;
        one.rank = number == id::mine ? "Rank 1" : "Rank 2";
        one.spell_class_set = 6;
        one.spell_class_mask = {0x200000, 0, 0};
        one.duration_index = 30;
        one.start_recovery_time = 0;
    }
    auto& incinerate = make(id::incinerate, "Incinerate", {{.effect = 2, .target = an_enemy, .amount = 20}});
    incinerate.range_index = 5;
    incinerate.defense_type = 1;
    incinerate.spell_class_set = 5;
    incinerate.spell_class_mask = {0, 0x40, 0};
    auto& pain = make(id::pain, "Pain", {{.effect = 6, .target = an_enemy, .amount = 10, .aura = 3, .period = 3000}});
    pain.effect_bonus_coefficient[0] = 0.18F;
    pain.spell_class_set = 6;
    pain.spell_class_mask = {0x8000, 0, 0};
    auto& immolate = make(id::immolate, "Immolate", {{.effect = 6, .target = an_enemy, .amount = 4, .aura = 3, .period = 3000}, {.effect = 2, .target = an_enemy, .amount = 8}});
    immolate.spell_class_set = 5;
    immolate.spell_class_mask = {4, 0, 0};
    if (version == Expansion::wotlk)
        add(immolate, {.effect = 77, .target = an_enemy});
    make(id::venom, "Venom", {{.effect = 6, .target = an_enemy, .amount = 5, .aura = 3, .period = 3000}}).cumulative_aura = 3;
    make(id::withers, "Withers", {{.effect = 6, .target = an_enemy, .amount = 5, .aura = 89, .period = 3000}});
    make(id::at_once, "At Once", {{.effect = 6, .target = an_enemy, .amount = 5, .aura = 3, .period = 3000}}).attributes_ex_e = 0x200;
    auto& agony = make(id::agony, "Agony", {{.effect = 6, .target = an_enemy, .amount = 5, .aura = 3, .period = 3000}});
    agony.spell_class_set = 5;
    agony.spell_class_mask = {0x400, 0, 0};
    make(id::bleeds, "Bleeds", {{.effect = 6, .target = an_enemy, .amount = 5, .aura = 3, .period = 3000}});
    all.back().spell_class_set = 4;
    all.back().spell_class_mask = {0x20, 0, 0};
    auto& drain = make(id::drain_life, "Drain Life", {{.effect = 6, .target = an_enemy, .amount = 10, .aura = 53, .period = 1000}});
    drain.effect_amplitude[0] = 0.5F;
    drain.attributes_ex = 4;
    drain.channel_interrupt_flags = 0x4000;
    for (auto const number : {id::pain, id::immolate, id::venom, id::withers, id::at_once, id::agony, id::bleeds, id::drain_life})
    {
        auto& one = *std::ranges::find(all, number, &gamedata::Spell::id);
        one.range_index = 5;
        one.defense_type = number == id::bleeds ? 2 : 1;
        one.school_mask = 32;
        one.duration_index = number == id::drain_life ? 31 : 8;
        one.start_recovery_time = 0;
    }
    make(id::shadow_power, "Shadow Power", {{.effect = 6, .target = itself, .amount = 100, .aura = 13, .misc = 32}}).attributes = 0x40;
    make(id::resists_shadow, "Resists Shadow", {{.effect = 6, .target = itself, .amount = 150, .aura = 22, .misc = 32}}).attributes = 0x40;
    auto& of_shadow = make(id::shadow_shield, "Shadow Shield", {{.effect = 6, .target = itself, .amount = 12, .aura = 69, .misc = 32}});
    auto& no_shadow = make(id::no_shadow, "No Shadow", {{.effect = 6, .target = itself, .aura = 40, .misc = 32}});
    for (auto* const one : {&of_shadow, &no_shadow})
    {
        one->duration_index = 30;
        one->start_recovery_time = 0;
    }
    auto& critical_pains = make(id::critical_pains, "Critical Pains", {{.effect = 6, .target = itself, .aura = 286}});
    critical_pains.attributes = 0x40;
    critical_pains.spell_class_set = 6;
    critical_pains.effect_item_type[0] = 0x8040;
    critical_pains.effect_spell_class_mask_a = {0x8040, 0, 0};
    auto& barrier = make(id::barrier, "Barrier", {{.effect = 6, .target = itself, .amount = 15, .aura = 69, .misc = 127}});
    auto& costly = make(id::mana_barrier, "Mana Barrier", {{.effect = 6, .target = itself, .amount = 10, .aura = 97, .misc = 127}});
    costly.effect_amplitude[0] = 2;
    for (auto* const one : {&barrier, &costly})
    {
        one->duration_index = 30;
        one->start_recovery_time = 0;
    }
    for (bool const red : {true, false})
    {
        auto& one = red ? make(id::red_potion, "Red Potion", {{.effect = 10, .target = itself, .amount = 40}})
                        : make(id::blue_potion, "Blue Potion", {{.effect = 30, .target = itself, .amount = 40, .misc = 0}});
        one.category = 4;
        one.category_recovery_time = 10'000;
        one.start_recovery_time = 0;
    }
    auto& soul = make(id::soul_shield, "Soul Shield", {{.effect = 6, .target = a_friend, .amount = 100, .aura = 69, .misc = 127}});
    soul.attributes_ex_b = 0x280000;
    soul.spell_class_set = 6;
    soul.spell_class_mask = {1, 0, 0};
    soul.mechanic = 19;
    soul.range_index = 5;
    soul.duration_index = 30;
    soul.start_recovery_time = 0;
    if (version == Expansion::tbc)
        soul.exclude_target_aura_state = 18;
    if (version == Expansion::wotlk)
        soul.exclude_target_aura_spell = id::weakened_soul;
    auto& weakened = make(id::weakened_soul, "Weakened Soul", {{.effect = 6, .target = 25, .amount = 0, .aura = 77, .misc = 19}});
    weakened.attributes = version == Expansion::classic ? 0x04000000 : 0x24000000;
    weakened.attributes_ex_b = 4;
    weakened.mechanic = 19;
    weakened.range_index = 5;
    weakened.duration_index = 8;
    weakened.start_recovery_time = 0;
    make(id::lucky, "Lucky", {{.effect = 6, .target = itself, .amount = 50, .aura = 57}}).attributes = 0x40;
    make(id::resists_fire, "Resists Fire", {{.effect = 6, .target = itself, .amount = 150, .aura = 22, .misc = 4}}).attributes = 0x40;
    make(id::resists_frost, "Resists Frost", {{.effect = 6, .target = itself, .amount = 150, .aura = 22, .misc = 16}}).attributes = 0x40;
    make(id::resists_snares, "Resists Snares", {{.effect = 6, .target = itself, .amount = 60, .aura = 117, .misc = 11}}).attributes = 0x40;
    make(id::takes_less, "Takes Less", {{.effect = 6, .target = itself, .amount = -10, .aura = 87, .misc = 4}}).attributes = 0x40;
    make(id::burns_more, "Burns More", {{.effect = 6, .target = itself, .amount = 50, .aura = 79, .misc = 4}}).attributes = 0x40;
    make(id::fire_power, "Fire Power", {{.effect = 6, .target = itself, .amount = 100, .aura = 13, .misc = 4}}).attributes = 0x40;
    auto& quick = make(id::quick_heals, "Divine Fury", {{.effect = 6, .target = itself, .amount = -500, .aura = 107, .misc = 10}});
    quick.attributes = 0x40;
    quick.spell_class_set = 6;
    quick.effect_item_type[0] = 0x400;
    quick.effect_spell_class_mask_a = {0x400, 0, 0};
    make(id::great_strength, "Lasting", {{.effect = 6, .target = itself, .amount = 10, .aura = 137, .misc = 2}}).attributes = 0x40;
    auto& battle = make(id::in_battle, "In Battle", {{.effect = 6, .target = itself, .amount = 20, .aura = 29, .misc = 0}});
    battle.attributes = 0x40;
    battle.shapeshift_mask = {1U << 16, 0};
    auto& sword = make(id::with_a_sword, "With A Sword", {{.effect = 6, .target = itself, .amount = 7, .aura = 29, .misc = 0}});
    sword.attributes = 0x40;
    sword.equipped_item_class = 2;
    sword.equipped_item_subclass = 1 << 7;
    make(id::teaches, "Teaches", {{.effect = 36, .target = a_friend, .trigger = id::renew}}).range_index = 5;
    make(id::gives_mana, "Gives Mana", {{.effect = 30, .target = itself, .amount = 25, .misc = 0}}).start_recovery_time = 0;
    auto& hides = make(id::hides, "Hides", {{.effect = 6, .target = itself, .amount = 5, .aura = 29, .misc = 1}});
    hides.attributes = 0x02000000;
    hides.duration_index = 8;
    hides.recovery_time = 10'000;
    hides.start_recovery_time = 0;
    auto& drink = make(id::drink, "Drink", {{.effect = 6, .target = itself, .amount = 40, .aura = 24, .misc = 0, .period = 2000}});
    drink.attributes = 0x08000000;
    drink.aura_interrupt_flags = 0x40000;
    drink.duration_index = 8;
    auto& curse = make(id::curse, "Mud", {{.effect = 6, .target = a_friend, .amount = -40, .aura = 33}});
    curse.attributes = 0x04000000;
    curse.duration_index = 8;
    curse.range_index = 5;
    curse.start_recovery_time = 0;
    auto& stacking = make(id::stacking, "Stacks", {{.effect = 6, .target = itself, .amount = 2, .aura = 29, .misc = 0}});
    stacking.cumulative_aura = 3;
    stacking.duration_index = 8;
    stacking.start_recovery_time = 0;
    auto& plate = make(id::plate, "Plate Mail", {{.effect = 60}});
    plate.attributes = 0x40;
    plate.equipped_item_class = 4;
    plate.equipped_item_subclass = 0x10;
    make(id::strike, "Heroic Strike", {{.effect = 58, .target = itself}}).attributes = 0x400;
    make(id::strike_2, "Heroic Strike", {{.effect = 58, .target = itself}}).attributes = 0x400;
    auto& once = make(id::once_only, "Presence", {{.effect = 6, .target = itself, .amount = -100, .aura = 108, .misc = 10}});
    once.proc_charges = 1;
    once.cumulative_aura = 3;

    for (auto const& [number, percent] : {std::pair{id::ghost, 25}, std::pair{id::wisp, 50}})
    {
        auto& one = make(number, number == id::ghost ? "Ghost" : "Wisp Spirit",
            {{.effect = 6, .target = 0, .amount = percent, .aura = 31}, {.effect = 6, .target = 0, .amount = percent, .aura = 58}, {.effect = 6, .target = 0, .aura = 95}});
        one.attributes = 0x2D800100;
        one.attributes_ex_c = 0x100000;
        one.duration_index = 21;
    }
    for (auto const number : {id::resurrection, id::jumper_cables})
    {
        auto& one = number == id::resurrection ? make(number, "Resurrection", {{.effect = 113, .target = 0, .amount = 70, .misc = 135}})
                                               : make(number, "Jumper Cables", {{.effect = 18, .target = 0, .amount = 20}});
        one.casting_time_index = 7;
        one.interrupt_flags = 0x0F;
        one.range_index = 4;
        one.targets = 0x8000;
    }
    auto& duel = make(id::duel, "Duel", {{.effect = 83, .target = 25, .misc = 21680}});
    duel.implicit_target_b[0] = 32; // where its flag stands
    duel.range_index = 4;
    duel.start_recovery_time = 0;
    auto& begs = make(id::begs, "Beg", {{.effect = 6, .target = itself, .aura = 12}});
    begs.duration_index = 8;
    begs.start_recovery_time = 0;
    for (auto const& [number, broken_by] : {std::pair{id::sleep, 0x2U}, std::pair{id::mud_too, 0U}})
    {
        auto& one = make(number, broken_by != 0 ? "Sleep" : "Mud Too", {{.effect = 6, .target = an_enemy, .amount = -30, .aura = 33}});
        one.duration_index = 30;
        one.range_index = 5;
        one.start_recovery_time = 0;
        one.aura_interrupt_flags = broken_by;
    }
    auto& bandage = make(id::bandage, "Bandage", {{.effect = 6, .target = itself, .amount = 5, .aura = 8, .period = 1000}});
    bandage.attributes_ex = 4;
    bandage.channel_interrupt_flags = 0x3C0E;
    bandage.aura_interrupt_flags = 0x2;
    bandage.duration_index = 31;
    auto& blood = make(id::with_blood, "With Blood", {{.effect = 30, .target = itself, .amount = 5, .misc = 0}});
    blood.power_type = -2;
    blood.mana_cost = 20;
    blood.start_recovery_time = 0;
    make(id::like_a_tick, "Like A Tick", {{.effect = 2, .target = an_enemy, .amount = 5}}).attributes_ex_c = 0x02000000;
    make(id::quiet, "Quiet", {{.effect = 2, .target = an_enemy, .amount = 5}}).attributes_ex_g = 0x40;
    auto& steady = make(id::steady, "Steady", {{.effect = 10, .target = itself, .amount = 5}});
    steady.casting_time_index = 16;
    steady.interrupt_flags = 0x0F;
    steady.attributes_ex_f = 0x8000;
    for (auto const number : {id::flurry, id::until_it_strikes})
    {
        auto& one = make(number, "Flurry", {{.effect = 6, .target = itself, .amount = number == id::flurry ? 30 : 0, .aura = 138}});
        one.duration_index = 30;
        one.start_recovery_time = 0;
        one.aura_interrupt_flags = number == id::flurry ? 0U : 0x1000U;
    }
    // What strikes with a weapon.
    auto const ability = [&](std::uint32_t number, std::string_view name, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        auto& out = make(number, name, effects);
        out.attributes = 0x00050010;
        out.attributes_ex = 0x08000200;
        out.defense_type = 2;
        out.prevention_type = 2;
        out.range_index = 5;
        out.power_type = 1;
        out.mana_cost = 100;
        out.start_recovery_time = 0;
        out.school_mask = 1;
        return out;
    };
    ability(id::sinister, "Sinister", {{.effect = 121, .target = an_enemy, .amount = 68}, {.effect = 80, .target = an_enemy, .amount = 1}});
    ability(id::backstab, "Backstab",
        {{.effect = 121, .target = an_enemy, .amount = 150}, {.effect = 31, .target = an_enemy, .amount = 150}, {.effect = 80, .target = an_enemy, .amount = 1}});
    auto& evisc = ability(id::eviscerate, "Eviscerate", {{.effect = 2, .target = an_enemy, .amount = 54}, {.effect = 3, .target = itself}});
    evisc.attributes_ex = 0x00100200;
    evisc.effect_points_per_combo[0] = 170;
    ability(id::hamstring, "Hamstring", {{.effect = 2, .target = an_enemy, .amount = 45}}).attributes_ex_c = 0x8;
    ability(id::off_handed, "Off Hand", {{.effect = 58, .target = an_enemy, .amount = 20}}).attributes_ex_c = 0x01000000;
    auto& bash = ability(id::bash, "Bash", {{.effect = 68, .target = an_enemy}, {.effect = 2, .target = an_enemy, .amount = 45}});
    bash.duration_index = 32;
    auto& over = ability(id::overpower, "Overpower", {{.effect = 121, .target = an_enemy, .amount = 35}});
    over.attributes = 0x00250010;
    over.attributes_ex = 0x08100200;
    auto& ahead = ability(id::premeditation, "Premeditation", {{.effect = 80, .target = an_enemy, .amount = 2}, {.effect = 6, .target = itself, .amount = 2, .aura = 148, .misc = 1}});
    ahead.defense_type = 0;
    ahead.duration_index = 31;
    auto& slice = ability(id::slice, "Slice", {{.effect = 6, .target = itself, .amount = 20, .aura = 138}});
    slice.attributes_ex = 0x00400000;
    slice.duration_index = 33;
    auto& hammer = ability(id::hammer, "Hammer", {{.effect = 2, .target = an_enemy, .amount = 200}});
    hammer.defense_type = 3;
    hammer.school_mask = 2;
    for (auto const number : {id::shoots, id::wand})
    {
        bool const bow = number == id::shoots;
        auto& one = ability(number, bow ? "Shoots" : "Wand", {{.effect = static_cast<std::uint8_t>(bow ? 58 : 17), .target = an_enemy, .amount = bow ? 1 : 0}});
        one.attributes = bow ? 0x50012 : 0x12;
        one.attributes_ex_b = 0x20;
        one.attributes_ex_c = bow || version == Expansion::wotlk ? 0x8000 : 0x408000;
        one.interrupt_flags = bow ? 1 : 15;
        one.channel_interrupt_flags = bow ? 0 : 175116;
        one.casting_time_index = bow && version == Expansion::wotlk ? 18 : 1;
        one.range_index = 114;
        one.facing_caster_flags = 1;
        one.speed = 40;
        one.defense_type = bow ? 3 : 1;
        one.power_type = 0;
        one.mana_cost = 0;
    }
    ability(id::heroic, "Heroic", {{.effect = 58, .target = an_enemy, .amount = 30}}).attributes = 0x00050014;
    for (auto const& [number, aura, amount, misc] : {std::tuple{id::takes_more, 87, 50, 127}, std::tuple{id::untouchable, 39, 0, 1}})
    {
        auto& one = make(number, "", {{.effect = 6, .target = itself, .amount = amount, .aura = static_cast<std::uint16_t>(aura), .misc = misc}});
        one.duration_index = 30;
        one.start_recovery_time = 0;
    }
    make(id::nimble, "Nimble", {{.effect = 6, .target = itself, .amount = 10, .aura = 49}, {.effect = 6, .target = itself, .amount = 10, .aura = 52}}).attributes = 0x40;
    make(id::defends, "Parry", {{.effect = 22, .target = itself}, {.effect = 23, .target = itself}}).attributes = 0x40;
    make(id::slow_fall, "Slow Fall", {{.effect = 6, .target = itself, .aura = 105}}).attributes = 0x40; // here, a passive
    make(id::safe_fall, "Safe Fall", {{.effect = 6, .target = itself, .amount = 17, .aura = 144}}).attributes = 0x40;
    make(id::quick_runes, "Quick Runes", {{.effect = 6, .target = itself, .amount = 100, .aura = 110, .misc = 5}}).attributes = 0x40;
    make(id::vitality, "Vitality", {{.effect = 6, .target = itself, .amount = 25, .aura = 110, .misc = 3}}).attributes = 0x40;
    make(id::anger, "Anger", {{.effect = 6, .target = itself, .amount = 17, .aura = 85, .misc = 1}}).attributes = 0x40;
    make(id::butchery, "Butchery", {{.effect = 6, .target = itself, .amount = 20, .aura = 85, .misc = 6}}).attributes = 0x40;
    for (auto const& [number, form] : {std::pair{id::cat, 1}, std::pair{id::bear, 5}})
    {
        auto& one = make(number, number == id::cat ? "Cat Form" : "Bear Form", {{.effect = 6, .target = itself, .aura = 36, .misc = form}});
        one.duration_index = 21;
        one.start_recovery_time = 0;
        one.attributes_ex_b = 0x80000; // here, from any form
    }
    make(id::furor, "Furor", {{.effect = 6, .target = itself, .amount = 80, .aura = 4}}).attributes = 0x40;
    make(id::presence, "Heroic Presence", {{.effect = 35, .target = itself, .amount = 1, .aura = 54}}).attributes = 0x40;
    make(id::of_its_pet, "Of Its Pet", {{.effect = 119, .target = itself, .amount = 50, .aura = 29, .misc = 0}}).attributes = 0x40;
    auto& grows = make(id::grows, "Grows", {{.effect = 6, .target = itself, .amount = 0, .aura = 29, .misc = 1}});
    grows.attributes = 0x40;
    grows.effect_real_points_per_level[0] = 2;
    grows.base_level = 0;
    make(id::skilled, "Anticipation", {{.effect = 6, .target = itself, .amount = 5, .aura = 98, .misc = 95}}).attributes = 0x40;
    // What sets something off: 42 a spell, 43 its own damage.
    auto const passive = [&](std::uint32_t number, std::string_view name, std::uint32_t events, Effect const& effect) -> gamedata::Spell& {
        auto& out = make(number, name, {effect});
        out.attributes = 0x40;
        out.proc_type_mask = events;
        out.proc_chance = 100;
        return out;
    };
    auto const sets_off = [](std::uint32_t what) { return Effect{.effect = 6, .target = 1, .amount = 0, .aura = 42, .trigger = static_cast<std::int32_t>(what)}; };
    passive(id::avenges, "Avenges", 0x14, sets_off(id::avenged)).attributes_ex_c = 0x80000;
    passive(id::unbridled, "Unbridled", 0x14, sets_off(id::gives_rage));
    passive(id::arcane_mind, "Arcane Mind", 0x10000, sets_off(id::arcane_power));
    passive(id::sparks, "Sparks", 0x4, sets_off(id::spark));
    passive(id::illuminated, "Illuminated", 0x4000, sets_off(id::enlightened));
    passive(id::begins_nothing, "Begins Nothing", 0x4, sets_off(id::drains));
    passive(id::suffers, "Suffers", 0x10000, {.effect = 6, .target = itself, .aura = 4});
    passive(id::warms_up, "Warms Up", 0x1, sets_off(id::gives_rage));
    passive(id::retorts, "Retorts", 0x4, sets_off(id::gives_rage));
    passive(id::slowly, "Slowly", 0x40000, sets_off(id::gives_rage));
    auto& for_nothing = passive(id::for_nothing, "For Nothing", 0x4, sets_off(id::drains));
    auto& enlightens = passive(id::enlightens, "Enlightens", 0x8, sets_off(0));
    enlightens.implicit_target_a[0] = an_enemy;
    enlightens.range_index = 5;
    auto& burns_back = passive(id::burns_back, "Burns Back", 0x8, {.effect = 6, .target = itself, .amount = 30, .aura = 43});
    burns_back.proc_charges = 2;
    burns_back.school_mask = 4;
    auto& sends_back = passive(id::sends_back, "Sends Back", 0x8, {.effect = 6, .target = itself, .amount = 100, .aura = 28, .misc = 127});
    sends_back.proc_charges = 1;
    auto& only_counts = passive(id::only_counts, "Only Counts", 0x8, {.effect = 6, .target = itself, .aura = 4});
    only_counts.proc_charges = 1;
    for (auto* const one : {&for_nothing, &enlightens, &burns_back, &sends_back, &only_counts})
    {
        one->attributes = 0;
        one->duration_index = 30;
        one->start_recovery_time = 0;
    }
    make(id::avenged, "Avenged", {{.effect = 6, .target = itself, .amount = 7, .aura = 29, .misc = 0}}).duration_index = 8;
    make(id::arcane_power, "Arcane Power", {{.effect = 6, .target = itself, .amount = 7, .aura = 29, .misc = 3}}).duration_index = 8;
    make(id::gives_rage, "Gives Rage", {{.effect = 30, .target = itself, .amount = 100, .misc = 1}});
    make(id::enlightened, "Enlightened", {{.effect = 30, .target = itself, .amount = 25, .misc = 0}}).attributes_ex_b = 0x4;
    make(id::growth, "Growth", {{.effect = 6, .target = itself, .amount = 50, .aura = 61, .misc = 0}}).duration_index = 8;
    make(id::growth_too, "Growth Too", {{.effect = 6, .target = itself, .amount = 30, .aura = 61, .misc = 0}}).duration_index = 8;
    make(id::spark, "Spark", {{.effect = 2, .target = an_enemy, .amount = 5}}).range_index = 5;
    for (auto const& [number, amount, alone] : {std::tuple{id::names_none, 0, false}, std::tuple{id::names_none_alone, 0, true}, std::tuple{id::names_none_but_holds, 10, false}})
    {
        Effect const nothing{.effect = 6, .target = itself, .amount = amount, .aura = 23, .period = 5000};
        auto& one = alone ? make(number, "", {nothing}) : make(number, "", {{.effect = 6, .target = itself, .amount = 1, .aura = 29, .misc = 0}, nothing});
        one.duration_index = 30;
        one.start_recovery_time = 0;
    }
    for (std::uint32_t number = 61'000; number < 61'050; ++number) // fifty of a kind each
    {
        auto& one = make(number, "", {{.effect = 6, .target = itself, .amount = 1, .aura = 29, .misc = 0}});
        one.start_recovery_time = 0;
        one.duration_index = 30;
    }

    for (auto& one : all)
        if (one.start_recovery_time == 0) // in the client's data, both or neither
            one.start_recovery_category = 0;
    if (version == Expansion::classic)
        for (auto& one : all)
        {
            one.school = one.school_mask == 1 ? 0 : one.school_mask == 4 ? 2 : one.school_mask == 16 ? 4 : one.school_mask == 32 ? 5 : 1;
            one.school_mask = 0;
        }
    gamedata::SpellData data;
    data.version = version;
    data.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    data.cast_times = gamedata::Table<gamedata::SpellCastTime>{{{.id = 1}, {.id = 7, .base = 10'000}, {.id = 16, .base = 1500}, {.id = 18, .base = -1'000'000, .minimum = -1'000'000}}};
    data.durations = gamedata::Table<gamedata::SpellDuration>{{{.id = 8, .base = 15'000, .most = 15'000}, {.id = 21, .base = -1, .most = -1},
        {.id = 30, .base = 1'800'000, .most = 1'800'000}, {.id = 31, .base = 8000, .most = 8000}, {.id = 32, .base = 6000, .most = 6000},
        {.id = 33, .base = 6000, .most = 21'000}}};
    data.ranges = gamedata::Table<gamedata::SpellRange>{{{.id = 1}, {.id = 4, .most = 30, .most_friend = 30}, {.id = 5, .most = 40, .most_friend = 40}, {.id = 114, .least = 5, .most = 35, .most_friend = 35}}};
    if (version == Expansion::wotlk) // the potions
        data.categories = gamedata::Table<gamedata::SpellCategory>{{{.id = 4, .flags = gamedata::SpellCategory::after_combat}}};
    data.abilities = gamedata::Table<gamedata::SkillLineAbility>{{{.id = 1, .skill = 26, .spell = id::strike, .next_rank = id::strike_2, .acquired = 2},
        {.id = 2, .skill = 26, .spell = id::battle_stance, .acquired = 2}, {.id = 3, .skill = 56, .spell = id::lesser_heal, .acquired = 2},
        {.id = 4, .skill = 613, .spell = id::fortitude}, {.id = 5, .skill = 613, .spell = id::mine}, {.id = 6, .skill = 613, .spell = id::mine_2}}};
    data.index();

    gamedata::SkillData skills;
    skills.version = version;
    skills.lines = gamedata::Table<gamedata::SkillLine>{{{.id = 26, .category = 7, .name = {}}, {.id = 56, .category = 7, .name = {}},
        {.id = 95, .category = 6, .name = {}}, {.id = 162, .category = 6, .name = {}}, {.id = 186, .category = 11, .name = {}}, {.id = 613, .category = 7, .name = {}}}};
    skills.rules = gamedata::Table<gamedata::SkillRaceClassInfo>{{{.id = 1, .skill = 26, .class_mask = 1, .flags = 0x410},
        {.id = 2, .skill = 56, .class_mask = 16, .flags = 0x410}, {.id = 3, .skill = 613, .class_mask = 16, .flags = 0x410}}};
    return {std::move(skills), std::move(data)};
}

struct Told
{
    std::uint64_t session = 0;
    Opcode opcode{};
    Bytes body;
};

// The characters 1, 2... with the sessions 101, 102..., all game masters.
class Play
{
public:
    enum class With : std::uint8_t
    {
        everything,
        no_client_data,
    };
    explicit Play(Expansion given, With with = With::everything) : version(given), scope(given), shared_tables(std::make_shared<Tables>())
    {
        auto base = gamedata::BaseStats::read(CM_TABLES, version);
        BOOST_REQUIRE(base.has_value());
        shared_tables->set_growth(version, {std::move(*base), gamedata::StatTables::without_client(version)});
        shared_tables->set_start_places(gamedata::StartPlaces::parse("* * * 1 0 12 -8900 -100 80 0 9").value());
        shared_tables->set_start_bars(gamedata::StartBars::parse("* * 1 0:78 72:78 73:99999 83:item117").value());
        if (with == With::everything)
            shared_tables->set_magic(version, small_magic(version), small_procs);
        open();
    }
    void open()
    {
        world = std::make_unique<World>(version, shared_tables, log,
            World::Handlers{.send =
                                [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    if (client::present(opcode))
                                        for (auto const session : to)
                                            told.push_back({session, opcode, body});
                                },
                .logged_out = [this](Guid guid) { world->remove(guid); }, .flooded = [](Guid, std::string_view) {}, .changed = [this](Guid guid) { changed.push_back(guid); }},
            WorldRules{.margin = 0ms}); // the movements are told at once
    }

    static Character character(Guid guid, std::uint8_t class_id, std::vector<std::uint32_t> const& spells = {}, std::uint8_t level = 10, float x = home_x)
    {
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player" + std::string(1, static_cast<char>('a' + guid % 26));
        who.identity.race = 1;
        who.identity.class_id = class_id;
        who.place.zone_id = 12;
        who.place.pos_x = x;
        who.place.pos_y = home_y;
        who.place.pos_z = home_z;
        who.progress.level = level;
        who.rows.character_sheet.emplace();
        who.rows.character_sheet->spells_given = true;
        for (auto const one : spells)
            who.rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(one), .active = true, .disabled = false});
        return who;
    }
    void enter(Character who)
    {
        auto const guid = who.identity.guid;
        BOOST_REQUIRE(world->enter(100 + guid, std::move(who), {.account = 40 + guid, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
        // No chance in what is done here.
        if (auto& context = map(guid).registry().ctx(); context.find<world::Dice>() == nullptr)
            context.emplace<world::Dice>().roll = [] { return 0.999F; };
    }
    void enter(Guid guid, std::uint8_t class_id, std::vector<std::uint32_t> const& spells = {}, std::uint8_t level = 10, float x = home_x)
    {
        enter(character(guid, class_id, spells, level, x));
    }

    void say(Guid guid, Opcode opcode, Bytes const& body = {})
    {
        if (auto const number = client::wire(opcode))
            world->packet(guid, *number, body, now);
    }
    void type(Guid guid, std::string const& line)
    {
        say(guid, Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = 7, .target = {}, .text = line}).value());
    }
    // `on` 0: nobody is named.
    // `named`: another GUID than a player's.
    void cast(Guid guid, std::uint32_t what, Guid on = 0, std::uint8_t count = 1, std::uint64_t named = 0)
    {
        client::CastRequest request;
        request.spell = what;
        request.count = version == Expansion::classic ? std::uint8_t{0} : count;
        if (on != 0)
        {
            request.targets.mask = client::target_flag::unit;
            request.targets.object = named != 0 ? named : on;
        }
        say(guid, Opcode::CMSG_CAST_SPELL, client::write_cast_spell(request));
    }
    void cancel(Guid guid, Opcode opcode, std::uint32_t what)
    {
        Bytes body;
        for (int shift = 0; shift < 32; shift += 8)
            body.push_back(static_cast<std::uint8_t>(what >> shift));
        say(guid, opcode, body);
    }
    void move(Guid guid, float x, std::uint32_t flags = client::move_flag::forward, Opcode opcode = Opcode::MSG_MOVE_HEARTBEAT)
    {
        client::MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        say(guid, opcode, client::write_movement(info, guid));
    }
    void turn(int count = 1)
    {
        for (; count > 0; --count)
            world->turn(now += 100ms);
    }
    void wait(std::chrono::milliseconds time) { turn(static_cast<int>(time / 100ms)); }

    [[nodiscard]] world::MapCopy& map(Guid guid) { return *world::shared_of(*world).players.at(guid); }
    [[nodiscard]] entt::entity entity(Guid guid) { return map(guid).find(guid); }
    [[nodiscard]] std::uint32_t field(Guid guid, Field field) { return map(guid).get(entity(guid), field); }
    [[nodiscard]] std::uint32_t channel(Guid guid) { return field(guid, version == Expansion::wotlk ? Field::UNIT_FIELD_CHANNEL_SPELL : Field::UNIT_CHANNEL_SPELL); }
    // The word of a field of several.
    [[nodiscard]] std::uint32_t word(Guid guid, Field field, std::uint16_t offset)
    {
        auto const slot = client::slot(field);
        if (!slot)
            return 0;
        for (auto const& one : map(guid).fields(entity(guid)).all(true))
            if (one.index == slot->position + offset)
                return one.value;
        return 0;
    }
    [[nodiscard]] Character state(Guid guid) { return world->state(guid, now).value(); }

    [[nodiscard]] std::vector<Bytes> heard(Guid guid, Opcode opcode) const
    {
        std::vector<Bytes> out;
        for (auto const& one : told)
            if (one.session == 100 + guid && one.opcode == opcode)
                out.push_back(one.body);
        return out;
    }
    // What this one was told, but the updates of the fields and what the clocks say.
    [[nodiscard]] std::string names(Guid guid) const
    {
        std::string out;
        for (auto const& one : told)
            if (one.session == 100 + guid && one.opcode != Opcode::SMSG_UPDATE_OBJECT && one.opcode != Opcode::SMSG_TIME_SYNC_REQ && one.opcode != Opcode::SMSG_POWER_UPDATE)
                out += (out.empty() ? "" : " ") + std::string{client::to_string(one.opcode)};
        return out;
    }
    // The refusal of a cast, by its number; -1: none, 1.12.1's "done" is none.
    [[nodiscard]] int refused(Guid guid) const
    {
        auto const all = heard(guid, Opcode::SMSG_CAST_RESULT);
        if (all.empty())
            return -1;
        auto const& body = all.back();
        if (version == Expansion::classic)
            return body.at(4) == 0 ? -1 : body.at(5);
        return body.at(version == Expansion::tbc ? 4 : 5);
    }
    [[nodiscard]] int number(spells::CastResult result) const { return spells::told_as(result, version); }
    [[nodiscard]] std::vector<std::string> lines(Guid guid) const
    {
        std::vector<std::string> out;
        for (auto const& body : heard(guid, Opcode::SMSG_MESSAGECHAT))
            out.emplace_back(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, body).value().text);
        return out;
    }

    Expansion version;
    client::VersionOf scope;
    std::shared_ptr<Tables> shared_tables;
    cm::log::Log log;
    std::unique_ptr<World> world;
    // What the dice of a map say next, one after the other; then 0.999 again.
    void dice(Guid of, std::vector<float> next)
    {
        map(of).registry().ctx().get<world::Dice>().roll = [next = std::move(next), at = std::size_t{0}]() mutable { return at < next.size() ? next.at(at++) : 0.999F; };
    }

    Clock::time_point now{1000h};
    std::vector<Told> told{};
    std::vector<Guid> changed{};
};

} // namespace cm::map::test
