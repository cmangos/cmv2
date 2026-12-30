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
// In the order they are told.
std::vector<Obstacle> obstacles()
{
    using enum CastResult;
    return {
        {not_known, [](Scene& s) { s.state.known = false; }},
        {spell_in_progress, [](Scene& s) { s.state.casting = true; }},
        {not_ready, [](Scene& s) { s.cooldowns.start(1000, 0, {.spell_ms = 9}, 0); }},
        {caster_dead, [](Scene& s) { s.state.alive = false; }},
        {not_standing, [](Scene& s) { s.state.standing = false; }},
        {affecting_combat, [](Scene& s) { s.spell.attributes |= attribute::out_of_combat; s.state.in_combat = true; }},
        {only_outdoors, [](Scene& s) { s.spell.attributes |= attribute::outdoors; s.state.outdoors = false; }},
        {only_nighttime, [](Scene& s) { s.spell.attributes |= attribute::by_night; s.state.day = true; }},
        {only_shapeshift, [](Scene& s) { s.spell.shapeshift_mask = {1, 0}; }},
        {only_stealthed, [](Scene& s) { s.spell.attributes |= attribute::stealthed; }},
        {caster_aurastate, [](Scene& s) { s.spell.caster_aura_state = 2; }},
        {no_combo_points, [](Scene& s) { s.spell.attributes_ex |= attribute_ex::finishing_damage; }},
        {moving, [](Scene& s) { s.state.moving = true; }},
        {target_aurastate, [](Scene& s) { s.spell.target_aura_state = 4; }},
        {line_of_sight, [](Scene& s) { s.target.in_sight = false; }},
        {targets_dead, [](Scene& s) { s.target.aimed.alive = false; }},
        {bad_targets, [](Scene& s) { s.spell.target_creature_type = 1U << 2U; }},
        {target_affecting_combat, [](Scene& s) { s.spell.attributes_ex |= attribute_ex::peaceful_target; s.target.in_combat = true; }},
        {highlevel, [](Scene& s) { s.spell.max_target_level = 10; s.target.level = 11; }},
        {requires_area, [](Scene& s) { s.state.area_needed = 3703; }},
        {not_mounted, [](Scene& s) { s.state.mounted = true; }},
        {equipped_item_class, [](Scene& s) { s.spell.equipped_item_class = 2; s.spell.equipped_item_subclass = 0x8000; }},
        {reagents, [](Scene& s) { s.spell.reagent[3] = 17030; s.spell.reagent_count[3] = 1; }},
        {totems, [](Scene& s) { s.spell.totem[1] = 5175; }},
        {totem_category, [](Scene& s) { s.spell.required_totem_category[0] = 2; }},
        {requires_spell_focus, [](Scene& s) { s.spell.requires_spell_focus = 1; }},
        {out_of_range, [](Scene& s) { s.target.distance = 33.1F; }},
        {unit_not_infront, [](Scene& s) { s.spell.facing_caster_flags = 1; s.target.in_front = false; }},
        {no_power, [](Scene& s) { s.state.powers.now[0] = 99; }},
        {stunned, [](Scene& s) { s.state.stunned = true; }},
    };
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

// All that come after one are there too: it is the one told.
BOOST_AUTO_TEST_CASE(always_the_first)
{
    auto const all = obstacles();
    for (std::size_t first = 0; first < all.size(); ++first)
    {
        Scene scene;
        for (std::size_t i = first; i < all.size(); ++i)
            all[i].put(scene);
        BOOST_TEST((scene.ask().result == all[first].expected),
                   to_string(all[first].expected) << ", not " << to_string(scene.ask().result));
    }
}

BOOST_AUTO_TEST_CASE(what_the_sentence_needs)
{
    auto const with = [](std::function<void(Scene&)> const& put) {
        Scene scene;
        put(scene);
        return scene.ask();
    };
    BOOST_TEST((with([](Scene& s) { s.state.area_needed = 3703; }) == Refusal{CastResult::requires_area, 3703U}));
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
    stab.attributes_ex_c = attribute_ex_c::off_hand_weapon | attribute_ex_c::main_hand_weapon;
    BOOST_TEST(!item_refusal(data, stab, bag));
    bag.equipped.pop_back();
    BOOST_TEST((item_refusal(data, stab, bag).result == CastResult::equipped_item_class_offhand));
    bag.equipped = {{16, 2, 15, 13}};
    BOOST_TEST((item_refusal(data, stab, bag).result == CastResult::equipped_item_class_mainhand));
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

BOOST_AUTO_TEST_SUITE_END()
