// SPDX-License-Identifier: MIT
// Each thing that stands in the way, alone, then all of them at once: the first of the order is told.
#include "game/spells/Checks.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace cm::spells;
using cm::gamedata::Spell;
using cm::gamedata::SpellData;
using cm::spells::test::made;
using cm::spells::test::some_data;

namespace
{

struct Bag final : Belongings
{
    std::map<std::uint32_t, std::uint32_t> items;
    std::vector<Equipped> equipped;
    bool tool = false;

    [[nodiscard]] std::uint32_t count(std::uint32_t item) const override
    {
        auto const found = items.find(item);
        return found == items.end() ? 0 : found->second;
    }
    [[nodiscard]] bool has_tool(std::uint32_t type, std::uint32_t mask) const override { return tool && type == 2 && mask == 1; }
    [[nodiscard]] std::span<const Equipped> worn() const override { return equipped; }
};
struct SomeAuras final : Auras
{
    std::set<std::uint32_t> spells;
    std::uint32_t bits = 0;

    [[nodiscard]] bool has(std::uint32_t spell) const override { return spells.contains(spell); }
    [[nodiscard]] std::uint32_t states() const override { return bits; }
};

// Someone who may cast a spell at an enemy, with nothing in the way.
struct Scene
{
    SpellData data = some_data();
    Spell spell = made([](auto& s) {
        s.effect = {2, 0, 0};
        s.implicit_target_a = {6, 0, 0};
        s.range_index = 4;
        s.casting_time_index = 14;
        s.interrupt_flags = interrupt::moving;
        s.mana_cost = 100;
        s.prevention_type = prevention::silence;
        s.start_recovery_category = 133;
        s.start_recovery_time = 1500;
    });
    Caster caster;
    CasterState state;
    Cooldowns cooldowns;
    TargetState target;
    Request request;
    Bag bag;
    SomeAuras auras;
    SomeAuras target_auras;

    Scene()
    {
        state.powers.now[0] = 1000;
        state.powers.health = 1000;
        state.belongings = &bag;
        state.auras = &auras;
        target.aimed.attackable = true;
        target.distance = 20;
        target.aim.target_reach = 1.5F;
        target.auras = &target_auras;
        request.target = &target;
        request.cast_ms = 3000;
    }
    Scene(Scene const&) = delete;
    Scene& operator=(Scene const&) = delete;
    ~Scene() = default;

    [[nodiscard]] Refusal ask() const { return check(data, spell, caster, state, cooldowns, request); }
};

struct Obstacle
{
    CastResult expected;
    std::function<void(Scene&)> put;
};
// In the order they are told. Two that cannot be there together are not both here: see `alone_of_its_kind`.
std::vector<Obstacle> obstacles()
{
    using enum CastResult;
    return {
        {not_known, [](Scene& s) { s.state.known = false; }},
        {caster_dead, [](Scene& s) { s.state.alive = false; }},
        {spell_in_progress, [](Scene& s) { s.state.casting = true; }},
        {totems, [](Scene& s) { s.spell.totem[1] = 5175; }},
        {totem_category, [](Scene& s) { s.spell.required_totem_category[0] = 2; }},
        {reagents, [](Scene& s) { s.spell.reagent[3] = 17030; s.spell.reagent_count[3] = 1; }},
        {equipped_item_class, [](Scene& s) { s.spell.equipped_item_class = 2; s.spell.equipped_item_subclass = 0x8000; }},
        {no_ammo, [](Scene& s) { s.spell.attributes |= attribute::ranged_slot; s.bag.equipped = {{17, 2, 2, 15}}; s.state.ammunition = false; }},
        {no_combo_points, [](Scene& s) { s.spell.attributes_ex |= attribute_ex::finishing_damage; }},
        {out_of_range, [](Scene& s) { s.target.distance = 33.1F; }},
        {not_ready, [](Scene& s) { s.cooldowns.start(1000, 0, {.spell_ms = 9}, 0); }},
        {no_power, [](Scene& s) { s.state.powers.now[0] = 99; }},
        {no_pet, [](Scene& s) { s.spell.implicit_target_a = {5, 0, 0}; }},
        {charmed, [](Scene& s) { s.state.charmed = true; }},
        {stunned, [](Scene& s) { s.state.stunned = true; }},
        {silenced, [](Scene& s) { s.state.silenced = true; }},
        {fleeing, [](Scene& s) { s.state.fleeing = true; }},
        {confused, [](Scene& s) { s.state.confused = true; }},
        {not_mounted, [](Scene& s) { s.state.mounted = true; }},
        {not_standing, [](Scene& s) { s.state.standing = false; }},
        {only_nighttime, [](Scene& s) { s.spell.attributes |= attribute::by_night; s.state.day = true; }},
        {only_underwater, [](Scene& s) { s.spell.aura_interrupt_flags |= aura_interrupt::not_swimming; s.state.swimming = false; }},
        {moving, [](Scene& s) { s.state.moving = true; }},
        {only_shapeshift, [](Scene& s) { s.spell.shapeshift_mask = {1, 0}; }},
        {only_stealthed, [](Scene& s) { s.spell.attributes |= attribute::stealthed; }},
        {affecting_combat, [](Scene& s) { s.spell.attributes |= attribute::out_of_combat; s.state.in_combat = true; }},
        {caster_aurastate, [](Scene& s) { s.spell.caster_aura_state = 2; }},
        {reputation, [](Scene& s) { s.spell.min_faction = 942; s.spell.min_reputation = 6; s.state.reputation = std::uint8_t{5}; }},
        {requires_area, [](Scene& s) { s.state.area_needed = 3703; }},
        {incorrect_area, [](Scene& s) { s.state.wrong_area = true; }},
        {only_outdoors, [](Scene& s) { s.spell.attributes |= attribute::outdoors; s.state.outdoors = false; }},
        {not_here, [](Scene& s) { s.spell.attributes_ex_d |= attribute_ex_d::flying_area; s.state.can_fly = false; }},
        {only_battlegrounds, [](Scene& s) { s.spell.attributes_ex_c |= attribute_ex_c::battleground; s.state.battleground = false; }},
        {not_in_raid_instance, [](Scene& s) { s.spell.attributes_ex_f |= attribute_ex_f::not_in_raid; s.state.raid = true; }},
        {target_aurastate, [](Scene& s) { s.spell.target_aura_state = 4; }},
        {target_affecting_combat, [](Scene& s) { s.spell.attributes_ex |= attribute_ex::peaceful_target; s.target.in_combat = true; }},
        {nothing_to_dispel, [](Scene& s) { s.spell.effect = {38, 0, 0}; s.target.to_dispel = std::uint8_t{0}; }},
        {bad_targets, [](Scene& s) { s.target.aimed.attackable = false; }},
        {target_is_player, [](Scene& s) { s.spell.target_creature_type = 1U << 2U; s.target.player = true; }},
        {highlevel, [](Scene& s) { s.spell.max_target_level = 10; s.target.level = 11; }},
        {targets_dead, [](Scene& s) { s.target.aimed.alive = false; }},
        {line_of_sight, [](Scene& s) { s.target.in_sight = false; }},
        {unit_not_infront, [](Scene& s) { s.spell.facing_caster_flags = 1; s.target.in_front = false; }},
        {not_behind, [](Scene& s) {
             s.spell.attributes_ex |= attribute_ex::starts_attack;
             s.spell.attributes_ex_b |= attribute_ex_b::attack_after_cast;
             s.target.behind = false;
         }},
        {aura_bounced, [](Scene& s) { s.target.better_aura = true; }},
        {requires_spell_focus, [](Scene& s) { s.spell.requires_spell_focus = 1; }},
    };
}
// Whether the scene is refused, and how.
CastResult why(std::function<void(Scene&)> const& put)
{
    Scene scene;
    put(scene);
    return scene.ask().result;
}

} // namespace

BOOST_AUTO_TEST_SUITE(checks)

BOOST_AUTO_TEST_CASE(nothing_in_the_way)
{
    Scene const scene;
    BOOST_TEST((scene.ask() == Refusal{}));
}

BOOST_AUTO_TEST_CASE(each_alone)
{
    for (auto const& obstacle : obstacles())
    {
        Scene scene;
        obstacle.put(scene);
        BOOST_TEST((scene.ask().result == obstacle.expected), to_string(obstacle.expected) << ", not " << to_string(scene.ask().result));
    }
}

// All that come after one are there too, in each version: it is the one told.
BOOST_AUTO_TEST_CASE(always_the_first)
{
    using cm::link::Expansion;
    auto const all = obstacles();
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        for (std::size_t first = 0; first < all.size(); ++first)
        {
            Scene scene;
            scene.data.version = version;
            for (std::size_t i = first; i < all.size(); ++i)
                all[i].put(scene);
            BOOST_TEST((scene.ask().result == all[first].expected),
                       to_string(all[first].expected) << ", not " << to_string(scene.ask().result));
        }
}

// Two of them alone, whichever: the first again, so that no third hides a mistake.
BOOST_AUTO_TEST_CASE(the_first_of_two)
{
    auto const all = obstacles();
    for (std::size_t first = 0; first < all.size(); ++first)
        for (std::size_t second = first + 1; second < all.size(); ++second)
        {
            Scene scene;
            all[second].put(scene);
            all[first].put(scene);
            // What is cast on a pet looks at no other target.
            if (scene.spell.implicit_target_a[0] == 5 && all[first].expected != CastResult::no_pet && all[second].expected != CastResult::no_pet)
                continue;
            BOOST_TEST((scene.ask().result == all[first].expected),
                       to_string(all[first].expected) << " before " << to_string(all[second].expected) << ", not " << to_string(scene.ask().result));
        }
}

// Those that cannot stand beside another of the list: each between its neighbours.
BOOST_AUTO_TEST_CASE(alone_of_its_kind)
{
    using enum CastResult;
    auto const pacify = [](Scene& s) { s.state.pacified = true; s.spell.prevention_type = prevention::pacify; };
    BOOST_TEST((why([&](Scene& s) { pacify(s); s.state.fleeing = true; }) == pacified));
    BOOST_TEST((why([&](Scene& s) { pacify(s); s.state.stunned = true; }) == stunned));
    auto const dry = [](Scene& s) { s.spell.aura_interrupt_flags = aura_interrupt::swimming; s.state.swimming = true; };
    BOOST_TEST((why([&](Scene& s) { dry(s); s.state.moving = true; }) == only_abovewater));
    BOOST_TEST((why([&](Scene& s) { dry(s); s.state.standing = false; }) == not_standing));
    // A target too near, or none.
    auto const near = [](Scene& s) { s.spell.range_index = 34; s.target.distance = 9; };
    BOOST_TEST((why([&](Scene& s) { near(s); s.cooldowns.start(1000, 0, {.spell_ms = 9}, 0); }) == too_close));
    BOOST_TEST((why([&](Scene& s) { near(s); s.spell.attributes_ex = attribute_ex::finishing; }) == no_combo_points));
    auto const nobody = [](Scene& s) { s.request.target = nullptr; };
    BOOST_TEST((why([&](Scene& s) { nobody(s); s.state.area_needed = 1; }) == requires_area));
    BOOST_TEST((why([&](Scene& s) { nobody(s); s.spell.requires_spell_focus = 1; }) == bad_implicit_targets));
    auto const myself = [](Scene& s) {
        s.spell.implicit_target_a = {21, 0, 0};
        s.spell.attributes_ex = attribute_ex::not_on_caster;
        s.target.aimed = {.itself = true, .helpable = true};
    };
    BOOST_TEST((why([&](Scene& s) { myself(s); s.spell.target_aura_spell = 7; }) == bad_targets));
    // Too low for the rank: a help, so on a friend.
    auto const child = [](Scene& s) {
        s.spell.effect = {6, 0, 0};
        s.spell.implicit_target_a = {21, 0, 0};
        s.spell.spell_level = 60;
        s.target.level = 49;
        s.target.aimed.helpable = true;
    };
    BOOST_TEST((why([&](Scene& s) { child(s); s.target.aimed.alive = false; }) == lowlevel));
    BOOST_TEST((why([&](Scene& s) { child(s); s.target.aimed.helpable = false; }) == bad_targets));
    // The global cooldown, then the cost.
    BOOST_TEST((why([](Scene& s) { s.cooldowns.start(1, 0, {.global_category = 133, .global_ms = 9}, 0); s.state.powers.now[0] = 0; }) == not_ready));
}

BOOST_AUTO_TEST_CASE(what_the_sentence_needs)
{
    auto const with = [](std::function<void(Scene&)> const& put) {
        Scene scene;
        put(scene);
        return scene.ask();
    };
    BOOST_TEST((with([](Scene& s) { s.state.area_needed = 3703; }) == Refusal{CastResult::requires_area, 3703U}));
    // Always a 0 for a spell that recovers, and nothing for an item.
    BOOST_TEST((with([](Scene& s) { s.cooldowns.start(1000, 0, {.spell_ms = 9}, 0); }) == Refusal{CastResult::not_ready, 0U}));
    BOOST_TEST((with([](Scene& s) { s.cooldowns.start(1, 0, {.global_category = 133, .global_ms = 9}, 0); }) == Refusal{CastResult::not_ready, 0U}));
    BOOST_TEST((with([](Scene& s) { s.request.item = 118; s.cooldowns.start(1000, 118, {.spell_ms = 9}, 0); }) == Refusal{CastResult::item_not_ready}));
    BOOST_TEST((with([](Scene& s) { s.spell.reagent[0] = 17030; s.spell.reagent_count[0] = 2; s.bag.items[17030] = 1; }) ==
                Refusal{CastResult::reagents, 17030U}));
    BOOST_TEST((with([](Scene& s) { s.spell.reagent[0] = 17030; s.spell.reagent_count[0] = 2; s.bag.items[17030] = 2; }) == Refusal{}));
    BOOST_TEST((with([](Scene& s) { s.spell.totem[0] = 5175; }) == Refusal{CastResult::totems, 5175U}));
    BOOST_TEST((with([](Scene& s) { s.spell.totem[0] = 5175; s.bag.items[5175] = 1; }) == Refusal{}));
    BOOST_TEST((with([](Scene& s) { s.spell.required_totem_category[0] = 2; }) == Refusal{CastResult::totem_category, 2U}));
    BOOST_TEST((with([](Scene& s) { s.spell.required_totem_category[0] = 2; s.bag.tool = true; }) == Refusal{}));
    BOOST_TEST((with([](Scene& s) { s.spell.requires_spell_focus = 4; }) == Refusal{CastResult::requires_spell_focus, 4U}));
    BOOST_TEST((with([](Scene& s) { s.state.silenced = true; s.state.mechanic = 9; }) == Refusal{CastResult::prevented_by_mechanic, 9U}));
    BOOST_TEST((with([](Scene& s) { s.spell.equipped_item_class = 4; s.spell.equipped_item_subclass = 0x40; }) ==
                Refusal{CastResult::equipped_item_class, 4U, 0x40U}));
}

BOOST_AUTO_TEST_CASE(what_is_held)
{
    auto const data = some_data();
    auto stab = made([](auto& s) { s.equipped_item_class = 2; s.equipped_item_subclass = 0x8000; });
    Bag bag;
    bag.equipped = {{15, 2, 7, 13}};
    BOOST_TEST((item_refusal(data, stab, bag) == Refusal{CastResult::equipped_item_class, 2U, 0x8000U}));
    bag.equipped.push_back({16, 2, 15, 13}); // a dagger in the other hand will do
    BOOST_TEST(!item_refusal(data, stab, bag));
    // A hand by its name: it is there that the dagger must be, any other weapon will not do.
    stab.attributes_ex_c = attribute_ex_c::main_hand_weapon;
    BOOST_TEST((item_refusal(data, stab, bag) == Refusal{CastResult::equipped_item_class_mainhand, 2U, 0x8000U}));
    bag.equipped = {{15, 2, 15, 13}, {16, 2, 7, 13}};
    BOOST_TEST(!item_refusal(data, stab, bag));
    stab.attributes_ex_c = attribute_ex_c::off_hand_weapon;
    BOOST_TEST((item_refusal(data, stab, bag) == Refusal{CastResult::equipped_item_class_offhand, 2U, 0x8000U}));
    stab.attributes_ex_c = attribute_ex_c::off_hand_weapon | attribute_ex_c::main_hand_weapon;
    BOOST_TEST((item_refusal(data, stab, bag).result == CastResult::equipped_item_class_offhand));
    bag.equipped = {{15, 2, 15, 13}, {16, 2, 15, 13}};
    BOOST_TEST(!item_refusal(data, stab, bag));
    bag.equipped = {{16, 2, 15, 13}};
    BOOST_TEST((item_refusal(data, stab, bag).result == CastResult::equipped_item_class_mainhand));
    // A class of items and none of its kinds: nothing is asked.
    stab.equipped_item_subclass = 0;
    BOOST_TEST(!item_refusal(data, stab, Bag{}));
    // A shot, whatever its row says of weapons.
    auto const shot = made([](auto& s) { s.attributes = attribute::ranged_slot; s.equipped_item_class = 2; s.equipped_item_subclass = 0x4000C; });
    auto const volley = made([](auto& s) { s.attributes = attribute::ranged_slot; });
    BOOST_TEST((item_refusal(data, shot, bag) == Refusal{CastResult::equipped_item_class, 2U, 0x4000CU}));
    BOOST_TEST((item_refusal(data, volley, bag).result == CastResult::equipped_item_class));
    bag.equipped = {{17, 4, 8, 28}}; // a relic
    BOOST_TEST((item_refusal(data, volley, bag).result == CastResult::equipped_item_class));
    bag.equipped = {{17, 2, 2, 15}}; // a bow
    BOOST_TEST(!item_refusal(data, shot, bag));
    BOOST_TEST(!item_refusal(data, volley, bag));
    auto const wall = made([](auto& s) { s.equipped_item_class = 4; s.equipped_item_subclass = 0x40; });
    bag.equipped = {{16, 4, 6, 14}};
    BOOST_TEST(!item_refusal(data, wall, bag));
    // On an item: whose it is and what it is, the effect will look at.
    auto const oil = made([](auto& s) { s.equipped_item_class = 2; s.targets = 0x10; });
    BOOST_TEST(!item_refusal(data, oil, Bag{}));
}

BOOST_AUTO_TEST_CASE(forms)
{
    auto const data = some_data();
    constexpr std::uint8_t cat = 1;
    constexpr std::uint8_t battle = 17;
    constexpr std::uint8_t defensive = 18;
    constexpr std::uint8_t stealth = 30;
    auto claw = made([](auto& s) { s.shapeshift_mask = {1, 0}; });
    BOOST_TEST((form_refusal(data, claw, 0) == CastResult::only_shapeshift));
    BOOST_TEST((form_refusal(data, claw, cat) == CastResult::none));
    BOOST_TEST((form_refusal(data, claw, battle) == CastResult::only_shapeshift));
    auto const charge = made([](auto& s) { s.shapeshift_mask = {1U << 16U, 0}; });
    BOOST_TEST((form_refusal(data, charge, battle) == CastResult::none));
    BOOST_TEST((form_refusal(data, charge, defensive) == CastResult::only_shapeshift));
    BOOST_TEST((form_refusal(data, charge, cat) == CastResult::only_shapeshift));
    auto const heal = made([](auto& s) { s.attributes = attribute::not_shapeshifted; });
    BOOST_TEST((form_refusal(data, heal, 0) == CastResult::none));
    BOOST_TEST((form_refusal(data, heal, cat) == CastResult::not_shapeshift));
    BOOST_TEST((form_refusal(data, heal, battle) == CastResult::none)); // a stance is still oneself
    BOOST_TEST((form_refusal(data, heal, stealth) == CastResult::none));
    auto const excluded = made([](auto& s) { s.shapeshift_exclude = {1U << 16U, 0}; });
    BOOST_TEST((form_refusal(data, excluded, battle) == CastResult::not_shapeshift));
    BOOST_TEST((form_refusal(data, excluded, 0) == CastResult::none));
    claw.attributes_ex_b = attribute_ex_b::without_its_form;
    BOOST_TEST((form_refusal(data, claw, 0) == CastResult::none));
    claw.attributes_ex_b = 0;
    claw.effect = {0, 36, 0}; // a talent that teaches it
    BOOST_TEST((form_refusal(data, claw, 0) == CastResult::none));
    auto const later = made([](auto& s) { s.shapeshift_mask = {0, 1}; });
    BOOST_TEST((form_refusal(data, later, 33) == CastResult::none));
}

BOOST_AUTO_TEST_CASE(moving)
{
    auto spell = made([](auto& s) { s.interrupt_flags = interrupt::moving; });
    BOOST_TEST(!stopped_by_moving(spell, 0)); // at once
    BOOST_TEST(stopped_by_moving(spell, 1500));
    spell.interrupt_flags = 0;
    BOOST_TEST(!stopped_by_moving(spell, 1500));
    spell.attributes_ex = attribute_ex::channelled;
    BOOST_TEST(!stopped_by_moving(spell, 0));
    spell.channel_interrupt_flags = aura_interrupt::moving;
    BOOST_TEST(stopped_by_moving(spell, 0));
    spell.channel_interrupt_flags = aura_interrupt::turning;
    BOOST_TEST(stopped_by_moving(spell, 0));
    spell.attributes_ex = 0; // no channel: its flags are not read
    BOOST_TEST(!stopped_by_moving(spell, 0));
    auto feign = made([](auto& s) { s.interrupt_flags = interrupt::moving; s.aura_interrupt_flags = aura_interrupt::moving; });
    BOOST_TEST(stopped_by_moving(feign, 0)); // at once, but its aura would not outlive a step
    feign.interrupt_flags = 0;
    BOOST_TEST(!stopped_by_moving(feign, 0));
    auto const bread = made([](auto& s) { s.aura_interrupt_flags = aura_interrupt::standing; });
    BOOST_TEST(stopped_by_moving(bread, 0));
    auto const shoot = made([](auto& s) { s.attributes_ex_b = attribute_ex_b::auto_repeat; s.interrupt_flags = interrupt::moving; });
    BOOST_TEST(!stopped_by_moving(shoot, 500));
}

// When the cast ends: what it changed by itself is not asked again, and one may have moved a little.
BOOST_AUTO_TEST_CASE(the_second_time)
{
    Scene scene;
    scene.state.casting = true;
    scene.cooldowns.start(1, 0, {.global_category = 133, .global_ms = 1500}, 0);
    scene.spell.shapeshift_mask = {1, 0};
    scene.spell.attributes = attribute::stealthed;
    scene.target.distance = 35.9F;
    scene.request.finishing = true;
    BOOST_TEST((scene.ask() == Refusal{}));
    scene.target.distance = 36.1F;
    BOOST_TEST((scene.ask().result == CastResult::out_of_range));
    scene.target.distance = 20;
    scene.target.aimed.alive = false;
    BOOST_TEST((scene.ask().result == CastResult::targets_dead));
    // The rest is asked again.
    std::set<CastResult> const once{CastResult::not_known, CastResult::spell_in_progress, CastResult::only_shapeshift, CastResult::only_stealthed};
    for (auto const& obstacle : obstacles())
    {
        Scene end;
        end.request.finishing = true;
        obstacle.put(end);
        if (obstacle.expected == CastResult::out_of_range)
            end.target.distance = 50;
        auto const expected = once.contains(obstacle.expected) ? CastResult::none : obstacle.expected;
        BOOST_TEST((end.ask().result == expected), to_string(expected) << ", not " << to_string(end.ask().result));
    }
}

BOOST_AUTO_TEST_CASE(cast_by_an_item)
{
    Scene scene;
    scene.request.item = 118;
    scene.state.powers.now[0] = 0; // it costs nothing
    BOOST_TEST((scene.ask() == Refusal{}));
    scene.cooldowns.start(1000, 118, {.spell_ms = 5}, 0);
    BOOST_TEST((scene.ask().result == CastResult::item_not_ready));
    scene.spell.attributes = attribute::recovery_on_event;
    BOOST_TEST((scene.ask().result == CastResult::not_ready));
}

BOOST_AUTO_TEST_CASE(cast_by_another_spell)
{
    Scene scene;
    scene.request.triggered = true;
    scene.state.known = false;
    scene.state.casting = true;
    scene.state.stunned = true;
    scene.state.moving = true;
    scene.state.powers.now[0] = 0;
    scene.target.distance = 90;
    BOOST_TEST((scene.ask() == Refusal{}));
    scene.target.aimed.alive = false;
    BOOST_TEST((scene.ask().result == CastResult::targets_dead));
    // One by one: what it still looks at.
    std::set<CastResult> const still{CastResult::caster_dead, CastResult::equipped_item_class, CastResult::no_ammo, CastResult::no_pet, CastResult::caster_aurastate,
        CastResult::reputation, CastResult::requires_area, CastResult::incorrect_area, CastResult::only_outdoors, CastResult::not_here,
        CastResult::only_battlegrounds, CastResult::not_in_raid_instance, CastResult::target_aurastate, CastResult::target_affecting_combat,
        CastResult::nothing_to_dispel, CastResult::bad_targets, CastResult::target_is_player, CastResult::highlevel, CastResult::targets_dead,
        CastResult::aura_bounced, CastResult::requires_spell_focus};
    for (auto const& obstacle : obstacles())
    {
        Scene one;
        one.request.triggered = true;
        obstacle.put(one);
        auto const expected = still.contains(obstacle.expected) ? obstacle.expected : CastResult::none;
        BOOST_TEST((one.ask().result == expected), to_string(expected) << ", not " << to_string(one.ask().result));
    }
    Scene other;
    other.request.triggered = true;
    other.spell.attributes = attribute::out_of_combat;
    other.state.in_combat = true;
    BOOST_TEST((other.ask() == Refusal{}));
    other.request.by_aura = true;
    BOOST_TEST((other.ask().result == CastResult::affecting_combat));
    other.state.in_combat = false;
    other.target.in_sight = false;
    BOOST_TEST((other.ask() == Refusal{}));
    other.spell.attributes_ex_e = attribute_ex_e::always_in_sight;
    BOOST_TEST((other.ask().result == CastResult::line_of_sight));
}

BOOST_AUTO_TEST_CASE(exceptions)
{
    auto const passes = [](std::function<void(Scene&)> const& put) {
        Scene scene;
        put(scene);
        auto const why = scene.ask();
        BOOST_TEST((why == Refusal{}), to_string(why.result));
    };
    passes([](Scene& s) { s.state.alive = false; s.spell.attributes = attribute::while_dead; });
    passes([](Scene& s) { s.state.standing = false; s.spell.attributes = attribute::while_sitting; });
    passes([](Scene& s) { s.state.mounted = true; s.spell.attributes = attribute::while_mounted; });
    passes([](Scene& s) { s.state.stunned = true; s.spell.attributes_ex_e = attribute_ex_e::while_stunned; });
    passes([](Scene& s) { s.state.fleeing = true; s.spell.attributes_ex_e = attribute_ex_e::while_fleeing; });
    passes([](Scene& s) { s.state.confused = true; s.spell.attributes_ex_e = attribute_ex_e::while_confused; });
    passes([](Scene& s) { s.state.pacified = true; }); // it is a spell, not a blow
    passes([](Scene& s) { s.state.silenced = true; s.spell.prevention_type = prevention::pacify; });
    passes([](Scene& s) { s.state.casting = true; s.spell.attributes = attribute::next_swing; });
    passes([](Scene& s) { s.target.in_sight = false; s.spell.attributes_ex_b = attribute_ex_b::through_walls; });
    passes([](Scene& s) { s.spell.caster_aura_state = 2; s.auras.bits = 2; });
    passes([](Scene& s) { s.spell.target_aura_state = 2; s.target_auras.bits = 2; });
    passes([](Scene& s) { s.spell.caster_aura_spell = 7; s.auras.spells = {7}; });
    passes([](Scene& s) { s.spell.exclude_target_aura_spell = 7; });
    passes([](Scene& s) { s.state.outdoors = std::nullopt; s.spell.attributes = attribute::outdoors; });

    auto const why = [](std::function<void(Scene&)> const& put) {
        Scene scene;
        put(scene);
        return scene.ask().result;
    };
    BOOST_TEST((why([](Scene& s) { s.spell.exclude_caster_aura_spell = 7; s.auras.spells = {7}; }) == CastResult::caster_aurastate));
    BOOST_TEST((why([](Scene& s) { s.spell.exclude_target_aura_spell = 7; s.target_auras.spells = {7}; }) == CastResult::target_aurastate));
    BOOST_TEST((why([](Scene& s) { s.spell.exclude_target_aura_state = 3; s.target_auras.bits = 4; }) == CastResult::target_aurastate));
    BOOST_TEST((why([](Scene& s) { s.state.warrior = true; s.spell.attributes_ex = attribute_ex::finishing; }) == CastResult::caster_aurastate));
    BOOST_TEST((why([](Scene& s) { s.state.mounted = s.state.on_taxi = true; }) == CastResult::not_on_taxi));
    BOOST_TEST((why([](Scene& s) { s.spell.effect_aura[1] = 78; s.spell.attributes = attribute::outdoors; s.state.outdoors = false; }) ==
                CastResult::no_mounts_allowed));
    BOOST_TEST((why([](Scene& s) { s.spell.target_creature_type = 1; s.target.player = true; }) == CastResult::target_is_player));
    BOOST_TEST((why([](Scene& s) { s.target.seen = false; }) == CastResult::bad_targets));
    BOOST_TEST((why([](Scene& s) { s.request.target = nullptr; }) == CastResult::bad_implicit_targets));
    BOOST_TEST((why([](Scene& s) { s.spell.implicit_target_a = {5, 0, 0}; }) == CastResult::no_pet));
    BOOST_TEST((why([](Scene& s) { s.spell.range_index = 34; s.target.distance = 9; }) == CastResult::too_close));
    BOOST_TEST((why([](Scene& s) { s.spell.power_type = power::health; s.spell.mana_cost = 1000; }) == CastResult::no_power));
    BOOST_TEST((why([](Scene& s) { s.spell.power_type = power::health; s.spell.mana_cost = 999; }) == CastResult::none));
    BOOST_TEST((why([](Scene& s) { s.spell.power_type = power::rune; s.spell.rune_cost = 7; for (auto& rune : s.state.runes) rune.ready = false; }) ==
                CastResult::no_power));
    // On a place: how far it is, without anyone there.
    BOOST_TEST((why([](Scene& s) { s.spell.implicit_target_a = {18, 0, 0}; s.request.target = nullptr; s.request.place_distance = 31.0F; }) ==
                CastResult::out_of_range));
    BOOST_TEST((why([](Scene& s) { s.spell.implicit_target_a = {18, 0, 0}; s.request.target = nullptr; s.request.place_distance = 29.0F; }) ==
                CastResult::none));
}

// A recovery that is nearly over, as the network makes it: let pass, and the next one runs from the asking.
BOOST_AUTO_TEST_CASE(a_little_early)
{
    auto const at = [](Time now, std::uint32_t early) {
        Scene scene;
        scene.cooldowns.start(1, 0, {.global_category = 133, .global_ms = 1500}, 0);
        scene.request.now = now;
        scene.request.early_ms = early;
        return scene.ask();
    };
    BOOST_TEST((at(1499, 0) == Refusal{CastResult::not_ready, 0U}));
    BOOST_TEST((at(1500, 0) == Refusal{}));
    BOOST_TEST((at(1099, 400) == Refusal{CastResult::not_ready, 0U})); // 401 before
    BOOST_TEST((at(1100, 400) == Refusal{}));

    Scene scene;
    scene.cooldowns.start(1000, 0, {.spell_ms = 8000}, 0);
    scene.request.early_ms = 400;
    scene.request.now = 7599;
    BOOST_TEST((scene.ask().result == CastResult::not_ready));
    scene.request.now = 7600;
    BOOST_TEST((scene.ask() == Refusal{}));
    scene.cooldowns.start(1000, 0, {.spell_ms = 8000, .global_category = 133, .global_ms = 1500}, 7600);
    BOOST_TEST(scene.cooldowns.left(scene.spell, 0, 0, 7600) == 8000);
    BOOST_TEST(scene.cooldowns.global_left(scene.spell, 7600) == 1500);
    // One that is held never ends, however early.
    scene.cooldowns.start(1000, 0, {.on_event = true}, 7600);
    scene.request.early_ms = 4000000000U;
    BOOST_TEST((scene.ask().result == CastResult::not_ready));
}

BOOST_AUTO_TEST_CASE(beside_another_spell)
{
    using enum CastResult;
    BOOST_TEST((why([](Scene& s) { s.state.casting = true; }) == spell_in_progress));
    BOOST_TEST((why([](Scene& s) { s.state.casting = true; s.spell.attributes_ex_d = attribute_ex_d::while_casting; }) == none));
    BOOST_TEST((why([](Scene& s) { s.state.casting = true; s.spell.attributes_ex_b = attribute_ex_b::auto_repeat; }) == none));
    BOOST_TEST((why([](Scene& s) { s.state.casting = true; s.spell.attributes = attribute::next_swing_quiet; }) == none));

    auto const bolt = made([](auto&) {});
    auto const beside = made([](auto& s) { s.attributes_ex_d = attribute_ex_d::while_casting; });
    auto const missiles = made([](auto& s) { s.attributes_ex = attribute_ex::channelled; });
    auto const free = made([](auto& s) { s.attributes_ex = attribute_ex::channelled; s.attributes_ex_e = attribute_ex_e::acts_during_channel; });
    auto quiet = missiles;
    quiet.attributes_ex_d = attribute_ex_d::while_casting;
    auto const swing = made([](auto& s) { s.attributes = attribute::next_swing; });
    auto const shots = made([](auto& s) { s.attributes_ex_b = attribute_ex_b::auto_repeat; });
    auto const wand = made([](auto& s) { s.attributes_ex_b = attribute_ex_b::auto_repeat; s.attributes_ex_c = attribute_ex_c::stops_auto_repeat; });
    BOOST_TEST(cuts_channel(bolt, missiles));
    BOOST_TEST(cuts_channel(missiles, missiles));
    BOOST_TEST(cuts_channel(missiles, free)); // there is one channel
    BOOST_TEST(cuts_channel(wand, missiles));
    BOOST_TEST(!cuts_channel(bolt, free));
    BOOST_TEST(!cuts_channel(bolt, quiet));
    BOOST_TEST(!cuts_channel(beside, missiles));
    BOOST_TEST(!cuts_channel(swing, missiles));
    BOOST_TEST(!cuts_channel(shots, missiles));
}

// Each client has its own idea of who counts combo points.
BOOST_AUTO_TEST_CASE(who_has_combo_points)
{
    using cm::link::Expansion;
    using enum CastResult;
    constexpr std::uint8_t warrior = 1;
    constexpr std::uint8_t rogue = 4;
    constexpr std::uint8_t druid = 11;
    auto const told = [](Expansion version, std::uint8_t class_id) {
        return why([&](Scene& s) {
            s.data.version = version;
            s.state.class_id = class_id;
            s.spell.attributes_ex = attribute_ex::finishing_duration;
        });
    };
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        BOOST_TEST((told(version, rogue) == no_combo_points));
        BOOST_TEST((told(version, druid) == caster_aurastate));
        BOOST_TEST((told(version, warrior) == caster_aurastate));
    }
    BOOST_TEST((told(Expansion::wotlk, rogue) == no_combo_points));
    BOOST_TEST((told(Expansion::wotlk, druid) == no_combo_points));
    BOOST_TEST((told(Expansion::wotlk, warrior) == caster_aurastate));
    BOOST_TEST((why([](Scene& s) { s.state.combo_points = true; s.spell.attributes_ex = attribute_ex::finishing; }) == none));
}

BOOST_AUTO_TEST_CASE(in_front_and_behind)
{
    using cm::link::Expansion;
    using enum CastResult;
    // 1.12.1 says nothing of it: it is told from elsewhere.
    BOOST_TEST((why([](Scene& s) { s.target.in_front = false; }) == none));
    BOOST_TEST((why([](Scene& s) { s.target.in_front = false; s.request.facing_caster_flags = 1; }) == unit_not_infront));
    BOOST_TEST((why([](Scene& s) { s.target.in_front = true; s.request.facing_caster_flags = 1; }) == none));

    auto const stab = [](Spell& s) { s.attributes_ex = attribute_ex::starts_attack; s.attributes_ex_b = attribute_ex_b::attack_after_cast; };
    BOOST_TEST((why([&](Scene& s) { stab(s.spell); s.target.behind = false; }) == not_behind));
    BOOST_TEST((why([&](Scene& s) { stab(s.spell); }) == none));
    BOOST_TEST((why([&](Scene& s) { stab(s.spell); s.spell.attributes_ex = 0; s.target.behind = false; }) == none));
    BOOST_TEST((why([&](Scene& s) { stab(s.spell); s.spell.attributes_ex_b = 0; s.target.behind = false; }) == none));
    BOOST_TEST((why([&](Scene& s) { stab(s.spell); s.spell.implicit_target_a = {21, 0, 0}; s.target.behind = false; s.target.aimed = {.itself = true, .helpable = true}; }) == none));
    auto const pounce = made([&](auto& s) { stab(s); s.spell_class_set = 7; s.spell_class_mask = {0x20000, 0, 0}; });
    auto const ravage = made([&](auto& s) { stab(s); s.spell_class_set = 7; s.spell_class_mask = {0x10000, 0, 0}; });
    auto const mutilate = made([&](auto& s) { stab(s); s.spell_class_set = 8; s.spell_class_mask = {0, 0x200000, 0}; });
    auto const throwing = made([&](auto& s) { stab(s); s.id = 2764; });
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST(is_from_behind(pounce, version) == (version == Expansion::classic));
        BOOST_TEST(is_from_behind(mutilate, version) == (version != Expansion::wotlk));
        BOOST_TEST(is_from_behind(ravage, version));
        BOOST_TEST(!is_from_behind(throwing, version));
    }
}

BOOST_AUTO_TEST_CASE(where_it_stands)
{
    using enum CastResult;
    auto const seal = [](Scene& s) { s.spell.aura_interrupt_flags = aura_interrupt::not_swimming; };
    auto const horse = [](Scene& s) { s.spell.aura_interrupt_flags = aura_interrupt::swimming; };
    BOOST_TEST((why([&](Scene& s) { seal(s); s.state.swimming = true; }) == none));
    BOOST_TEST((why([&](Scene& s) { seal(s); }) == none)); // not known
    BOOST_TEST((why([&](Scene& s) { horse(s); s.state.swimming = false; }) == none));
    BOOST_TEST((why([&](Scene& s) { horse(s); }) == none));
    // A channel has its own flags, that nothing else reads.
    BOOST_TEST((why([](Scene& s) { s.spell.channel_interrupt_flags = aura_interrupt::swimming; s.state.swimming = true; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.channel_interrupt_flags = aura_interrupt::swimming; s.state.swimming = true; s.spell.attributes_ex = attribute_ex::channelled; }) ==
                only_abovewater));
    BOOST_TEST((why([](Scene& s) { s.spell.min_faction = 942; s.spell.min_reputation = 6; s.state.reputation = std::uint8_t{6}; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.min_faction = 942; s.spell.min_reputation = 6; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.attributes_ex_d = attribute_ex_d::flying_area; s.state.can_fly = true; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.attributes_ex_c = attribute_ex_c::battleground; s.state.battleground = true; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.attributes_ex_f = attribute_ex_f::not_in_raid; s.state.raid = false; }) == none));
    BOOST_TEST((why([](Scene& s) { s.spell.attributes = attribute::ranged_slot; s.bag.equipped = {{17, 2, 2, 15}}; }) == none));
    // A place on the ground: a wall before it.
    auto const rain = [](Scene& s) { s.spell.implicit_target_a = {18, 0, 0}; s.request.target = nullptr; s.request.place_distance = 20.0F; };
    BOOST_TEST((why([&](Scene& s) { rain(s); s.request.place_in_sight = false; }) == line_of_sight));
    BOOST_TEST((why([&](Scene& s) { rain(s); s.request.place_in_sight = false; s.spell.attributes_ex_b = attribute_ex_b::through_walls; }) == none));
}

BOOST_AUTO_TEST_CASE(a_rank_too_high)
{
    using enum CastResult;
    auto const on = [](std::uint32_t level, std::function<void(Scene&)> const& more) {
        return why([&](Scene& s) {
            s.spell.effect = {6, 0, 0};
            s.spell.implicit_target_a = {21, 0, 0};
            s.spell.spell_level = 60;
            s.target.level = level;
            s.target.aimed.helpable = true;
            more(s);
        });
    };
    BOOST_TEST((on(49, [](Scene&) {}) == lowlevel));
    BOOST_TEST((on(50, [](Scene&) {}) == none));
    BOOST_TEST((on(1, [](Scene& s) { s.spell.attributes_ex_b = attribute_ex_b::any_level_target; }) == none));
    BOOST_TEST((on(1, [](Scene& s) { s.spell.effect = {10, 0, 0}; }) == none)); // a healing
    BOOST_TEST((on(1, [](Scene& s) { s.spell.attributes = attribute::is_debuff; }) == none));
    BOOST_TEST((on(1, [](Scene& s) { s.target.aimed.itself = true; }) == none));
    BOOST_TEST((on(1, [](Scene& s) { s.spell.implicit_target_a = {6, 0, 0}; s.target.aimed.attackable = true; }) == none)); // a harm

    BOOST_TEST((on(60, [](Scene& s) { s.target.better_aura = true; }) == aura_bounced));
    BOOST_TEST((on(60, [](Scene& s) { s.target.better_aura = true; s.spell.attributes_ex_d = attribute_ex_d::never_bounces; }) == none));
}

BOOST_AUTO_TEST_CASE(nothing_there_to_dispel)
{
    using enum CastResult;
    auto const cast = [](std::array<std::uint8_t, 3> effects, std::optional<std::uint8_t> found, std::uint32_t bits = 0) {
        return why([&](Scene& s) { s.spell.effect = effects; s.spell.attributes_ex_d = bits; s.target.to_dispel = found; });
    };
    constexpr auto first = attribute_ex_d::fails_with_nothing_to_dispel;
    BOOST_TEST((cast({38, 0, 0}, 0) == nothing_to_dispel));
    BOOST_TEST((cast({38, 0, 0}, 1) == none));
    BOOST_TEST((cast({38, 0, 0}, std::nullopt) == none)); // not known
    BOOST_TEST((cast({38, 108, 0}, 2) == none)); // one of the two finds something
    BOOST_TEST((cast({126, 0, 0}, 0) == nothing_to_steal));
    BOOST_TEST((cast({126, 38, 0}, 0) == nothing_to_dispel));
    BOOST_TEST((cast({2, 0, 0}, 0) == none));
    // It does something else too: it goes all the same, but for the bit of that very effect.
    BOOST_TEST((cast({2, 38, 0}, 0) == none));
    BOOST_TEST((cast({2, 38, 0}, 0, first << 1U) == nothing_to_dispel));
    BOOST_TEST((cast({2, 38, 0}, 0, first) == none));
    BOOST_TEST((cast({2, 0, 126}, 0, first << 2U) == nothing_to_steal));
}

// Stunned and the like, by one's own auras: a spell that rids of them is let pass.
BOOST_AUTO_TEST_CASE(freed_by_the_spell_itself)
{
    using enum CastResult;
    auto const hammer = made([](auto& s) { s.effect = {6, 0, 0}; s.effect_aura = {12, 0, 0}; s.mechanic = 12; s.school_mask = 2; s.dispel_type = 1; });
    auto const gag = made([](auto& s) { s.effect = {2, 6, 0}; s.effect_aura = {0, 27, 0}; s.effect_mechanic = {0, 9, 0}; s.mechanic = 3; s.school_mask = 1; });
    auto const nameless = made([](auto& s) { s.effect = {6, 0, 0}; s.effect_aura = {12, 0, 0}; s.school_mask = 1; });
    auto const immunity = [](std::uint16_t aura, std::int32_t to) {
        return made([&](auto& s) {
            s.effect = {0, 6, 0};
            s.effect_aura = {0, aura, 0};
            s.effect_misc_value = {0, to, 0};
            s.attributes_ex = attribute_ex::immunity_purges;
        });
    };
    BOOST_TEST(rids_of(immunity(77, 12), {&hammer, 0}));
    BOOST_TEST(!rids_of(immunity(77, 7), {&hammer, 0}));
    BOOST_TEST(rids_of(immunity(77, 9), {&gag, 1}));
    BOOST_TEST(!rids_of(immunity(77, 0), {&nameless, 0})); // no mechanic is none
    BOOST_TEST(rids_of(immunity(38, 12), {&hammer, 0}));
    BOOST_TEST(!rids_of(immunity(38, 27), {&hammer, 0}));
    BOOST_TEST(rids_of(immunity(39, 127), {&hammer, 0}));
    BOOST_TEST(!rids_of(immunity(39, 1), {&hammer, 0}));
    BOOST_TEST(rids_of(immunity(267, 2), {&hammer, 0}));
    BOOST_TEST(rids_of(immunity(41, 1), {&hammer, 0}));
    BOOST_TEST(!rids_of(immunity(41, 4), {&hammer, 0}));
    auto later = immunity(77, 12);
    later.attributes_ex = 0; // it keeps new ones out, and leaves what is there
    BOOST_TEST(!rids_of(later, {&hammer, 0}));
    auto stubborn = hammer;
    stubborn.attributes = attribute::no_immunities;
    BOOST_TEST(!rids_of(immunity(77, 12), {&stubborn, 0}));
    stubborn.attributes = 0;
    stubborn.attributes_ex_b = attribute_ex_b::no_school_immunities;
    BOOST_TEST(!rids_of(immunity(39, 127), {&stubborn, 0}));
    BOOST_TEST(rids_of(immunity(77, 12), {&stubborn, 0}));

    auto const held = [](Spell const& by, std::vector<Hold> const& holds, std::function<void(Scene&)> const& more = [](Scene&) {}) {
        Scene s;
        s.spell.effect = by.effect;
        s.spell.effect_aura = by.effect_aura;
        s.spell.effect_misc_value = by.effect_misc_value;
        s.spell.attributes_ex = by.attributes_ex;
        s.state.stunned = true;
        s.state.holds = holds;
        more(s);
        return s.ask();
    };
    BOOST_TEST((held(immunity(77, 12), {{&hammer, 0}}) == Refusal{}));
    BOOST_TEST((held(immunity(77, 12), {}) == Refusal{stunned})); // by what is not told
    BOOST_TEST((held(immunity(77, 7), {{&hammer, 0}}) == Refusal{prevented_by_mechanic, 12U}));
    // All that hold it must go; the one that stays is named.
    BOOST_TEST((held(immunity(77, 12), {{&hammer, 0}, {&nameless, 0}}) == Refusal{stunned}));
    BOOST_TEST((held(immunity(39, 1), {{&nameless, 0}, {&hammer, 0}}) == Refusal{prevented_by_mechanic, 12U}));
    // What silences does not stun; its effect's own mechanic goes before the spell's.
    auto const silence_too = [](Scene& s) { s.state.silenced = true; };
    BOOST_TEST((held(immunity(77, 12), {{&gag, 1}, {&hammer, 0}}, silence_too) == Refusal{prevented_by_mechanic, 9U}));
    BOOST_TEST((held(immunity(39, 127), {{&gag, 1}, {&hammer, 0}}, silence_too) == Refusal{}));
}

BOOST_AUTO_TEST_CASE(auras_that_make_it_possible)
{
    using enum CastResult;
    auto const any_state = [](Scene& s) { s.state.any_state = true; };
    auto const any_form = [](Scene& s) { s.state.any_form = true; };
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.attributes_ex = attribute_ex::finishing; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.attributes = attribute::out_of_combat; s.state.in_combat = true; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.caster_aura_state = 2; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.target_aura_state = 2; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.target_aura_spell = 2; }) == target_aurastate)); // a spell, not a state
    BOOST_TEST((why([&](Scene& s) { any_state(s); s.spell.attributes = attribute::stealthed; }) == only_stealthed));
    BOOST_TEST((why([&](Scene& s) { any_form(s); s.spell.attributes = attribute::stealthed; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_form(s); s.spell.shapeshift_mask = {1, 0}; }) == none));
    BOOST_TEST((why([&](Scene& s) { any_form(s); s.spell.caster_aura_state = 2; }) == caster_aurastate));
}

BOOST_AUTO_TEST_SUITE_END()
