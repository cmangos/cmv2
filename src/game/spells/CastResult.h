// SPDX-License-Identifier: MIT
// Why a spell cannot be cast, as the clients number it: each version its own way, and some have no word for a reason.
// The client writes the sentence itself; for a few of them it needs one or two numbers more (Refusal).
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cm::spells
{

// `none`: nothing stands in the way. In the order of 3.3.5a, then those it no longer has.
enum class CastResult : std::uint8_t
{
    none,
    affecting_combat,
    already_at_full_health,
    already_at_full_mana,
    already_at_full_power,
    already_being_tamed,
    already_have_charm,
    already_have_summon,
    already_open,
    aura_bounced,
    autotrack_interrupted,
    bad_implicit_targets,
    bad_targets,
    cant_be_charmed,
    cant_be_disenchanted,
    cant_be_disenchanted_skill,
    cant_be_milled,
    cant_be_prospected,
    cant_cast_on_tapped,
    cant_duel_while_invisible,
    cant_duel_while_stealthed,
    cant_stealth,
    caster_aurastate,
    caster_dead,
    charmed,
    chest_in_use,
    confused,
    dont_report,
    equipped_item,
    equipped_item_class,
    equipped_item_class_mainhand,
    equipped_item_class_offhand,
    error,
    fizzle,
    fleeing,
    food_lowlevel,
    highlevel,
    hunger_satiated,
    immune,
    incorrect_area,
    interrupted,
    interrupted_combat,
    item_already_enchanted,
    item_gone,
    item_not_found,
    item_not_ready,
    level_requirement,
    line_of_sight,
    lowlevel,
    low_castlevel,
    mainhand_empty,
    moving,
    need_ammo,
    need_ammo_pouch,
    need_exotic_ammo,
    need_more_items,
    nopath,
    not_behind,
    not_fishable,
    not_flying,
    not_here,
    not_infront,
    not_in_control,
    not_known,
    not_mounted,
    not_on_taxi,
    not_on_transport,
    not_ready,
    not_shapeshift,
    not_standing,
    not_tradeable,
    not_trading,
    not_unsheathed,
    not_while_ghost,
    not_while_looting,
    no_ammo,
    no_charges_remain,
    no_champion,
    no_combo_points,
    no_dueling,
    no_endurance,
    no_fish,
    no_items_while_shapeshifted,
    no_mounts_allowed,
    no_pet,
    no_power,
    nothing_to_dispel,
    nothing_to_steal,
    only_abovewater,
    only_daytime,
    only_indoors,
    only_mounted,
    only_nighttime,
    only_outdoors,
    only_shapeshift,
    only_stealthed,
    only_underwater,
    out_of_range,
    pacified,
    possessed,
    reagents,
    requires_area,
    requires_spell_focus,
    rooted,
    silenced,
    spell_in_progress,
    spell_learned,
    spell_unavailable,
    stunned,
    targets_dead,
    target_affecting_combat,
    target_aurastate,
    target_dueling,
    target_enemy,
    target_enraged,
    target_friendly,
    target_in_combat,
    target_is_player,
    target_is_player_controlled,
    target_not_dead,
    target_not_in_party,
    target_not_looted,
    target_not_player,
    target_no_pockets,
    target_no_weapons,
    target_no_ranged_weapons,
    target_unskinnable,
    thirst_satiated,
    too_close,
    too_many_of_item,
    totem_category,
    totems,
    try_again,
    unit_not_behind,
    unit_not_infront,
    wrong_pet_food,
    not_while_fatigued,
    target_not_in_instance,
    not_while_trading,
    target_not_in_raid,
    target_freeforall,
    no_edible_corpses,
    only_battlegrounds,
    target_not_ghost,
    transform_unusable,
    wrong_weather,
    damage_immune,
    prevented_by_mechanic,
    play_time,
    reputation,
    min_skill,
    not_in_arena,
    not_on_shapeshift,
    not_on_stealthed,
    not_on_damage_immune,
    not_on_mounted,
    too_shallow,
    target_not_in_sanctuary,
    target_is_trivial,
    bm_or_invisgod,
    expert_riding_requirement,
    artisan_riding_requirement,
    not_idle,
    not_inactive,
    partial_playtime,
    no_playtime,
    not_in_battleground,
    not_in_raid_instance,
    only_in_arena,
    target_locked_to_raid_instance,
    on_use_enchant,
    not_on_ground,
    custom_error,
    cant_do_that_right_now,
    too_many_sockets,
    invalid_glyph,
    unique_glyph,
    glyph_socket_locked,
    no_valid_targets,
    item_at_max_charges,
    not_in_barbershop,
    fishing_too_low,
    item_enchant_trade_window,
    summon_pending,
    max_sockets,
    pet_can_rename,
    target_cannot_be_resurrected,
    training_points,
    disenchant_while_looting,
    prospect_while_looting,
    too_many_skills,
    unknown,
};

struct CastResultNumbers
{
    static constexpr std::int16_t none = -1; // the version has not got it

    CastResult result = CastResult::none;
    std::string_view name;
    std::array<std::int16_t, link::expansion_count> numbers{};
};

namespace detail
{

inline constexpr auto none = CastResultNumbers::none;
inline constexpr std::array cast_results{
    //                                                        1.12.1, 2.4.3, 3.3.5a
    CastResultNumbers{CastResult::none, "none", {none, none, none}},
    CastResultNumbers{CastResult::affecting_combat, "affecting_combat", {0x00, 0x00, 0x01}},
    CastResultNumbers{CastResult::already_at_full_health, "already_at_full_health", {0x01, 0x01, 0x02}},
    CastResultNumbers{CastResult::already_at_full_mana, "already_at_full_mana", {none, 0x02, 0x03}},
    CastResultNumbers{CastResult::already_at_full_power, "already_at_full_power", {0x02, 0x03, 0x04}},
    CastResultNumbers{CastResult::already_being_tamed, "already_being_tamed", {0x03, 0x04, 0x05}},
    CastResultNumbers{CastResult::already_have_charm, "already_have_charm", {0x04, 0x05, 0x06}},
    CastResultNumbers{CastResult::already_have_summon, "already_have_summon", {0x05, 0x06, 0x07}},
    CastResultNumbers{CastResult::already_open, "already_open", {0x06, 0x07, 0x08}},
    CastResultNumbers{CastResult::aura_bounced, "aura_bounced", {0x07, 0x08, 0x09}},
    CastResultNumbers{CastResult::autotrack_interrupted, "autotrack_interrupted", {0x08, 0x09, 0x0A}},
    CastResultNumbers{CastResult::bad_implicit_targets, "bad_implicit_targets", {0x09, 0x0A, 0x0B}},
    CastResultNumbers{CastResult::bad_targets, "bad_targets", {0x0A, 0x0B, 0x0C}},
    CastResultNumbers{CastResult::cant_be_charmed, "cant_be_charmed", {0x0B, 0x0C, 0x0D}},
    CastResultNumbers{CastResult::cant_be_disenchanted, "cant_be_disenchanted", {0x0C, 0x0D, 0x0E}},
    CastResultNumbers{CastResult::cant_be_disenchanted_skill, "cant_be_disenchanted_skill", {none, 0x0E, 0x0F}},
    CastResultNumbers{CastResult::cant_be_milled, "cant_be_milled", {none, none, 0x10}},
    CastResultNumbers{CastResult::cant_be_prospected, "cant_be_prospected", {0x0D, 0x0F, 0x11}},
    CastResultNumbers{CastResult::cant_cast_on_tapped, "cant_cast_on_tapped", {0x0E, 0x10, 0x12}},
    CastResultNumbers{CastResult::cant_duel_while_invisible, "cant_duel_while_invisible", {0x0F, 0x11, 0x13}},
    CastResultNumbers{CastResult::cant_duel_while_stealthed, "cant_duel_while_stealthed", {0x10, 0x12, 0x14}},
    CastResultNumbers{CastResult::cant_stealth, "cant_stealth", {0x11, 0x13, 0x15}},
    CastResultNumbers{CastResult::caster_aurastate, "caster_aurastate", {0x12, 0x14, 0x16}},
    CastResultNumbers{CastResult::caster_dead, "caster_dead", {0x13, 0x15, 0x17}},
    CastResultNumbers{CastResult::charmed, "charmed", {0x14, 0x16, 0x18}},
    CastResultNumbers{CastResult::chest_in_use, "chest_in_use", {0x15, 0x17, 0x19}},
    CastResultNumbers{CastResult::confused, "confused", {0x16, 0x18, 0x1A}},
    CastResultNumbers{CastResult::dont_report, "dont_report", {0x17, 0x19, 0x1B}},
    CastResultNumbers{CastResult::equipped_item, "equipped_item", {0x18, 0x1A, 0x1C}},
    CastResultNumbers{CastResult::equipped_item_class, "equipped_item_class", {0x19, 0x1B, 0x1D}},
    CastResultNumbers{CastResult::equipped_item_class_mainhand, "equipped_item_class_mainhand", {0x1A, 0x1C, 0x1E}},
    CastResultNumbers{CastResult::equipped_item_class_offhand, "equipped_item_class_offhand", {0x1B, 0x1D, 0x1F}},
    CastResultNumbers{CastResult::error, "error", {0x1C, 0x1E, 0x20}},
    CastResultNumbers{CastResult::fizzle, "fizzle", {0x1D, 0x1F, 0x21}},
    CastResultNumbers{CastResult::fleeing, "fleeing", {0x1E, 0x20, 0x22}},
    CastResultNumbers{CastResult::food_lowlevel, "food_lowlevel", {0x1F, 0x21, 0x23}},
    CastResultNumbers{CastResult::highlevel, "highlevel", {0x20, 0x22, 0x24}},
    CastResultNumbers{CastResult::hunger_satiated, "hunger_satiated", {0x21, 0x23, 0x25}},
    CastResultNumbers{CastResult::immune, "immune", {0x22, 0x24, 0x26}},
    CastResultNumbers{CastResult::incorrect_area, "incorrect_area", {none, none, 0x27}},
    CastResultNumbers{CastResult::interrupted, "interrupted", {0x23, 0x25, 0x28}},
    CastResultNumbers{CastResult::interrupted_combat, "interrupted_combat", {0x24, 0x26, 0x29}},
    CastResultNumbers{CastResult::item_already_enchanted, "item_already_enchanted", {0x25, 0x27, 0x2A}},
    CastResultNumbers{CastResult::item_gone, "item_gone", {0x26, 0x28, 0x2B}},
    CastResultNumbers{CastResult::item_not_found, "item_not_found", {0x27, 0x29, 0x2C}},
    CastResultNumbers{CastResult::item_not_ready, "item_not_ready", {0x28, 0x2A, 0x2D}},
    CastResultNumbers{CastResult::level_requirement, "level_requirement", {0x29, 0x2B, 0x2E}},
    CastResultNumbers{CastResult::line_of_sight, "line_of_sight", {0x2A, 0x2C, 0x2F}},
    CastResultNumbers{CastResult::lowlevel, "lowlevel", {0x2B, 0x2D, 0x30}},
    CastResultNumbers{CastResult::low_castlevel, "low_castlevel", {0x2C, 0x2E, 0x31}},
    CastResultNumbers{CastResult::mainhand_empty, "mainhand_empty", {0x2D, 0x2F, 0x32}},
    CastResultNumbers{CastResult::moving, "moving", {0x2E, 0x30, 0x33}},
    CastResultNumbers{CastResult::need_ammo, "need_ammo", {0x2F, 0x31, 0x34}},
    CastResultNumbers{CastResult::need_ammo_pouch, "need_ammo_pouch", {0x30, 0x32, 0x35}},
    CastResultNumbers{CastResult::need_exotic_ammo, "need_exotic_ammo", {0x31, 0x33, 0x36}},
    CastResultNumbers{CastResult::need_more_items, "need_more_items", {0x84, 0x89, 0x37}},
    CastResultNumbers{CastResult::nopath, "nopath", {0x32, 0x34, 0x38}},
    CastResultNumbers{CastResult::not_behind, "not_behind", {0x33, 0x35, 0x39}},
    CastResultNumbers{CastResult::not_fishable, "not_fishable", {0x34, 0x36, 0x3A}},
    CastResultNumbers{CastResult::not_flying, "not_flying", {none, 0x37, 0x3B}},
    CastResultNumbers{CastResult::not_here, "not_here", {0x35, 0x38, 0x3C}},
    CastResultNumbers{CastResult::not_infront, "not_infront", {0x36, 0x39, 0x3D}},
    CastResultNumbers{CastResult::not_in_control, "not_in_control", {0x37, 0x3A, 0x3E}},
    CastResultNumbers{CastResult::not_known, "not_known", {0x38, 0x3B, 0x3F}},
    CastResultNumbers{CastResult::not_mounted, "not_mounted", {0x39, 0x3C, 0x40}},
    CastResultNumbers{CastResult::not_on_taxi, "not_on_taxi", {0x3A, 0x3D, 0x41}},
    CastResultNumbers{CastResult::not_on_transport, "not_on_transport", {0x3B, 0x3E, 0x42}},
    CastResultNumbers{CastResult::not_ready, "not_ready", {0x3C, 0x3F, 0x43}},
    CastResultNumbers{CastResult::not_shapeshift, "not_shapeshift", {0x3D, 0x40, 0x44}},
    CastResultNumbers{CastResult::not_standing, "not_standing", {0x3E, 0x41, 0x45}},
    CastResultNumbers{CastResult::not_tradeable, "not_tradeable", {0x3F, 0x42, 0x46}},
    CastResultNumbers{CastResult::not_trading, "not_trading", {0x40, 0x43, 0x47}},
    CastResultNumbers{CastResult::not_unsheathed, "not_unsheathed", {0x41, 0x44, 0x48}},
    CastResultNumbers{CastResult::not_while_ghost, "not_while_ghost", {0x42, 0x45, 0x49}},
    CastResultNumbers{CastResult::not_while_looting, "not_while_looting", {none, none, 0x4A}},
    CastResultNumbers{CastResult::no_ammo, "no_ammo", {0x43, 0x46, 0x4B}},
    CastResultNumbers{CastResult::no_charges_remain, "no_charges_remain", {0x44, 0x47, 0x4C}},
    CastResultNumbers{CastResult::no_champion, "no_champion", {0x45, 0x48, 0x4D}},
    CastResultNumbers{CastResult::no_combo_points, "no_combo_points", {0x46, 0x49, 0x4E}},
    CastResultNumbers{CastResult::no_dueling, "no_dueling", {0x47, 0x4A, 0x4F}},
    CastResultNumbers{CastResult::no_endurance, "no_endurance", {0x48, 0x4B, 0x50}},
    CastResultNumbers{CastResult::no_fish, "no_fish", {0x49, 0x4C, 0x51}},
    CastResultNumbers{CastResult::no_items_while_shapeshifted, "no_items_while_shapeshifted", {0x4A, 0x4D, 0x52}},
    CastResultNumbers{CastResult::no_mounts_allowed, "no_mounts_allowed", {0x4B, 0x4E, 0x53}},
    CastResultNumbers{CastResult::no_pet, "no_pet", {0x4C, 0x4F, 0x54}},
    CastResultNumbers{CastResult::no_power, "no_power", {0x4D, 0x50, 0x55}},
    CastResultNumbers{CastResult::nothing_to_dispel, "nothing_to_dispel", {0x4E, 0x51, 0x56}},
    CastResultNumbers{CastResult::nothing_to_steal, "nothing_to_steal", {0x4F, 0x52, 0x57}},
    CastResultNumbers{CastResult::only_abovewater, "only_abovewater", {0x50, 0x53, 0x58}},
    CastResultNumbers{CastResult::only_daytime, "only_daytime", {0x51, 0x54, 0x59}},
    CastResultNumbers{CastResult::only_indoors, "only_indoors", {0x52, 0x55, 0x5A}},
    CastResultNumbers{CastResult::only_mounted, "only_mounted", {0x53, 0x56, 0x5B}},
    CastResultNumbers{CastResult::only_nighttime, "only_nighttime", {0x54, 0x57, 0x5C}},
    CastResultNumbers{CastResult::only_outdoors, "only_outdoors", {0x55, 0x58, 0x5D}},
    CastResultNumbers{CastResult::only_shapeshift, "only_shapeshift", {0x56, 0x59, 0x5E}},
    CastResultNumbers{CastResult::only_stealthed, "only_stealthed", {0x57, 0x5A, 0x5F}},
    CastResultNumbers{CastResult::only_underwater, "only_underwater", {0x58, 0x5B, 0x60}},
    CastResultNumbers{CastResult::out_of_range, "out_of_range", {0x59, 0x5C, 0x61}},
    CastResultNumbers{CastResult::pacified, "pacified", {0x5A, 0x5D, 0x62}},
    CastResultNumbers{CastResult::possessed, "possessed", {0x5B, 0x5E, 0x63}},
    CastResultNumbers{CastResult::reagents, "reagents", {0x5C, 0x5F, 0x64}},
    CastResultNumbers{CastResult::requires_area, "requires_area", {0x5D, 0x60, 0x65}},
    CastResultNumbers{CastResult::requires_spell_focus, "requires_spell_focus", {0x5E, 0x61, 0x66}},
    CastResultNumbers{CastResult::rooted, "rooted", {0x5F, 0x62, 0x67}},
    CastResultNumbers{CastResult::silenced, "silenced", {0x60, 0x63, 0x68}},
    CastResultNumbers{CastResult::spell_in_progress, "spell_in_progress", {0x61, 0x64, 0x69}},
    CastResultNumbers{CastResult::spell_learned, "spell_learned", {0x62, 0x65, 0x6A}},
    CastResultNumbers{CastResult::spell_unavailable, "spell_unavailable", {0x63, 0x66, 0x6B}},
    CastResultNumbers{CastResult::stunned, "stunned", {0x64, 0x67, 0x6C}},
    CastResultNumbers{CastResult::targets_dead, "targets_dead", {0x65, 0x68, 0x6D}},
    CastResultNumbers{CastResult::target_affecting_combat, "target_affecting_combat", {0x66, 0x69, 0x6E}},
    CastResultNumbers{CastResult::target_aurastate, "target_aurastate", {0x67, 0x6A, 0x6F}},
    CastResultNumbers{CastResult::target_dueling, "target_dueling", {0x68, 0x6B, 0x70}},
    CastResultNumbers{CastResult::target_enemy, "target_enemy", {0x69, 0x6C, 0x71}},
    CastResultNumbers{CastResult::target_enraged, "target_enraged", {0x6A, 0x6D, 0x72}},
    CastResultNumbers{CastResult::target_friendly, "target_friendly", {0x6B, 0x6E, 0x73}},
    CastResultNumbers{CastResult::target_in_combat, "target_in_combat", {0x6C, 0x6F, 0x74}},
    CastResultNumbers{CastResult::target_is_player, "target_is_player", {0x6D, 0x70, 0x75}},
    CastResultNumbers{CastResult::target_is_player_controlled, "target_is_player_controlled", {none, 0x71, 0x76}},
    CastResultNumbers{CastResult::target_not_dead, "target_not_dead", {0x6E, 0x72, 0x77}},
    CastResultNumbers{CastResult::target_not_in_party, "target_not_in_party", {0x6F, 0x73, 0x78}},
    CastResultNumbers{CastResult::target_not_looted, "target_not_looted", {0x70, 0x74, 0x79}},
    CastResultNumbers{CastResult::target_not_player, "target_not_player", {0x71, 0x75, 0x7A}},
    CastResultNumbers{CastResult::target_no_pockets, "target_no_pockets", {0x72, 0x76, 0x7B}},
    CastResultNumbers{CastResult::target_no_weapons, "target_no_weapons", {0x73, 0x77, 0x7C}},
    CastResultNumbers{CastResult::target_no_ranged_weapons, "target_no_ranged_weapons", {none, none, 0x7D}},
    CastResultNumbers{CastResult::target_unskinnable, "target_unskinnable", {0x74, 0x78, 0x7E}},
    CastResultNumbers{CastResult::thirst_satiated, "thirst_satiated", {0x75, 0x79, 0x7F}},
    CastResultNumbers{CastResult::too_close, "too_close", {0x76, 0x7A, 0x80}},
    CastResultNumbers{CastResult::too_many_of_item, "too_many_of_item", {0x77, 0x7B, 0x81}},
    CastResultNumbers{CastResult::totem_category, "totem_category", {none, 0x7C, 0x82}},
    CastResultNumbers{CastResult::totems, "totems", {0x78, 0x7D, 0x83}},
    CastResultNumbers{CastResult::try_again, "try_again", {0x7A, 0x7F, 0x84}},
    CastResultNumbers{CastResult::unit_not_behind, "unit_not_behind", {0x7B, 0x80, 0x85}},
    CastResultNumbers{CastResult::unit_not_infront, "unit_not_infront", {0x7C, 0x81, 0x86}},
    CastResultNumbers{CastResult::wrong_pet_food, "wrong_pet_food", {0x7D, 0x82, 0x87}},
    CastResultNumbers{CastResult::not_while_fatigued, "not_while_fatigued", {0x7E, 0x83, 0x88}},
    CastResultNumbers{CastResult::target_not_in_instance, "target_not_in_instance", {0x7F, 0x84, 0x89}},
    CastResultNumbers{CastResult::not_while_trading, "not_while_trading", {0x80, 0x85, 0x8A}},
    CastResultNumbers{CastResult::target_not_in_raid, "target_not_in_raid", {0x81, 0x86, 0x8B}},
    CastResultNumbers{CastResult::target_freeforall, "target_freeforall", {0x85, 0x8A, 0x8C}},
    CastResultNumbers{CastResult::no_edible_corpses, "no_edible_corpses", {0x86, 0x8B, 0x8D}},
    CastResultNumbers{CastResult::only_battlegrounds, "only_battlegrounds", {0x87, 0x8C, 0x8E}},
    CastResultNumbers{CastResult::target_not_ghost, "target_not_ghost", {0x88, 0x8D, 0x8F}},
    CastResultNumbers{CastResult::transform_unusable, "transform_unusable", {0x8A, 0x8F, 0x90}},
    CastResultNumbers{CastResult::wrong_weather, "wrong_weather", {0x8B, 0x90, 0x91}},
    CastResultNumbers{CastResult::damage_immune, "damage_immune", {0x8C, 0x91, 0x92}},
    CastResultNumbers{CastResult::prevented_by_mechanic, "prevented_by_mechanic", {0x8D, 0x92, 0x93}},
    CastResultNumbers{CastResult::play_time, "play_time", {0x8E, 0x93, 0x94}},
    CastResultNumbers{CastResult::reputation, "reputation", {0x8F, 0x94, 0x95}},
    CastResultNumbers{CastResult::min_skill, "min_skill", {0x90, 0x95, 0x96}},
    CastResultNumbers{CastResult::not_in_arena, "not_in_arena", {none, 0x96, 0x97}},
    CastResultNumbers{CastResult::not_on_shapeshift, "not_on_shapeshift", {none, 0x97, 0x98}},
    CastResultNumbers{CastResult::not_on_stealthed, "not_on_stealthed", {none, 0x98, 0x99}},
    CastResultNumbers{CastResult::not_on_damage_immune, "not_on_damage_immune", {none, 0x99, 0x9A}},
    CastResultNumbers{CastResult::not_on_mounted, "not_on_mounted", {none, 0x9A, 0x9B}},
    CastResultNumbers{CastResult::too_shallow, "too_shallow", {none, 0x9B, 0x9C}},
    CastResultNumbers{CastResult::target_not_in_sanctuary, "target_not_in_sanctuary", {none, 0x9C, 0x9D}},
    CastResultNumbers{CastResult::target_is_trivial, "target_is_trivial", {none, 0x9D, 0x9E}},
    CastResultNumbers{CastResult::bm_or_invisgod, "bm_or_invisgod", {none, 0x9E, 0x9F}},
    CastResultNumbers{CastResult::expert_riding_requirement, "expert_riding_requirement", {none, 0x9F, 0xA0}},
    CastResultNumbers{CastResult::artisan_riding_requirement, "artisan_riding_requirement", {none, 0xA0, 0xA1}},
    CastResultNumbers{CastResult::not_idle, "not_idle", {none, 0xA1, 0xA2}},
    CastResultNumbers{CastResult::not_inactive, "not_inactive", {none, 0xA2, 0xA3}},
    CastResultNumbers{CastResult::partial_playtime, "partial_playtime", {none, 0xA3, 0xA4}},
    CastResultNumbers{CastResult::no_playtime, "no_playtime", {none, 0xA4, 0xA5}},
    CastResultNumbers{CastResult::not_in_battleground, "not_in_battleground", {none, 0xA5, 0xA6}},
    CastResultNumbers{CastResult::not_in_raid_instance, "not_in_raid_instance", {none, 0xA6, 0xA7}},
    CastResultNumbers{CastResult::only_in_arena, "only_in_arena", {none, 0xA7, 0xA8}},
    CastResultNumbers{CastResult::target_locked_to_raid_instance, "target_locked_to_raid_instance", {none, 0xA8, 0xA9}},
    CastResultNumbers{CastResult::on_use_enchant, "on_use_enchant", {none, none, 0xAA}},
    CastResultNumbers{CastResult::not_on_ground, "not_on_ground", {none, none, 0xAB}},
    CastResultNumbers{CastResult::custom_error, "custom_error", {none, none, 0xAC}},
    CastResultNumbers{CastResult::cant_do_that_right_now, "cant_do_that_right_now", {none, none, 0xAD}},
    CastResultNumbers{CastResult::too_many_sockets, "too_many_sockets", {none, none, 0xAE}},
    CastResultNumbers{CastResult::invalid_glyph, "invalid_glyph", {none, none, 0xAF}},
    CastResultNumbers{CastResult::unique_glyph, "unique_glyph", {none, none, 0xB0}},
    CastResultNumbers{CastResult::glyph_socket_locked, "glyph_socket_locked", {none, none, 0xB1}},
    CastResultNumbers{CastResult::no_valid_targets, "no_valid_targets", {none, none, 0xB2}},
    CastResultNumbers{CastResult::item_at_max_charges, "item_at_max_charges", {none, none, 0xB3}},
    CastResultNumbers{CastResult::not_in_barbershop, "not_in_barbershop", {none, none, 0xB4}},
    CastResultNumbers{CastResult::fishing_too_low, "fishing_too_low", {none, none, 0xB5}},
    CastResultNumbers{CastResult::item_enchant_trade_window, "item_enchant_trade_window", {none, none, 0xB6}},
    CastResultNumbers{CastResult::summon_pending, "summon_pending", {none, none, 0xB7}},
    CastResultNumbers{CastResult::max_sockets, "max_sockets", {none, none, 0xB8}},
    CastResultNumbers{CastResult::pet_can_rename, "pet_can_rename", {none, none, 0xB9}},
    CastResultNumbers{CastResult::target_cannot_be_resurrected, "target_cannot_be_resurrected", {none, none, 0xBA}},
    CastResultNumbers{CastResult::training_points, "training_points", {0x79, 0x7E, none}},
    CastResultNumbers{CastResult::disenchant_while_looting, "disenchant_while_looting", {0x82, 0x87, none}},
    CastResultNumbers{CastResult::prospect_while_looting, "prospect_while_looting", {0x83, 0x88, none}},
    CastResultNumbers{CastResult::too_many_skills, "too_many_skills", {0x89, 0x8E, none}},
    CastResultNumbers{CastResult::unknown, "unknown", {0x91, none, none}},
};

[[nodiscard]] consteval bool in_order() noexcept
{
    for (std::size_t i = 0; i < cast_results.size(); ++i)
        if (static_cast<std::size_t>(cast_results[i].result) != i)
            return false;
    return true;
}
static_assert(in_order(), "one line of cast_results per CastResult, in the order of the enumeration");

} // namespace detail

[[nodiscard]] constexpr std::string_view to_string(CastResult result) noexcept
{
    return detail::cast_results[static_cast<std::size_t>(result)].name;
}

// Its number in the version, or none.
[[nodiscard]] constexpr std::optional<std::uint8_t> number_of(CastResult result, link::Expansion version) noexcept
{
    auto const number = detail::cast_results[static_cast<std::size_t>(result)].numbers[static_cast<std::size_t>(version)];
    return number < 0 ? std::nullopt : std::optional{static_cast<std::uint8_t>(number)};
}

// What the version's client is told for it: the nearest it knows, its internal error at worst. Never of `none`.
[[nodiscard]] constexpr std::uint8_t told_as(CastResult result, link::Expansion version) noexcept
{
    if (auto const number = number_of(result, version))
        return *number;
    auto const instead = [&] {
        switch (result)
        {
        case CastResult::already_at_full_mana: return CastResult::already_at_full_power;
        case CastResult::totem_category: return CastResult::totems;
        case CastResult::disenchant_while_looting:
        case CastResult::prospect_while_looting: return CastResult::not_while_looting;
        case CastResult::not_while_looting: return CastResult::spell_in_progress;
        case CastResult::target_is_player_controlled: return CastResult::target_is_player;
        case CastResult::cant_do_that_right_now: return CastResult::spell_unavailable;
        default: return CastResult::error;
        }
    }();
    return number_of(instead, version).value_or(*number_of(CastResult::error, version));
}

// A refusal, and the numbers its sentence needs.
//   equipped_item_class (and _mainhand, _offhand)   the class of item, a bit for each subclass that would do
//   reagents, totems                                the item that lacks; need_more_items: and how many
//   totem_category, requires_spell_focus            their ids
//   requires_area                                   the area
//   need_exotic_ammo                                the subclass of ammunition: its number, not a bit
//   prevented_by_mechanic                           the mechanic
//   min_skill                                       the skill, the value it takes; fishing_too_low: the value alone
//   not_ready                                       0: the client forgets the recovery it held until an event. Otherwise left out
struct Refusal
{
    CastResult result = CastResult::none;
    std::optional<std::uint32_t> first{};
    std::optional<std::uint32_t> second{};

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return result != CastResult::none; } // it is refused
    friend bool operator==(Refusal const&, Refusal const&) = default;
};

} // namespace cm::spells
