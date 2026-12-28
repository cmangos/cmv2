// SPDX-License-Identifier: MIT
// The curves: one value a row.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

// One value a row; by class then level, 100 of them (combat ratings: by rating then level; the bases: by class).
constexpr Field curve[] = {real("Data", none, 0, 0)};

constexpr Field class_combat_rating_scalar[] = {real("Data", none, none, 1)};

constexpr Field team_contribution_points[] = {real("Data", 1)};
constexpr Field game_tables[] = {string("Name", 0), u32("NumRows", 1), u32("NumColumns", 2)}; // the shape of each curve

constexpr TableSpec all[] = {
    {"dbc_gt_chance_to_melee_crit", "gtChanceToMeleeCrit", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_chance_to_melee_crit_base", "gtChanceToMeleeCritBase", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_chance_to_spell_crit", "gtChanceToSpellCrit", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_chance_to_spell_crit_base", "gtChanceToSpellCritBase", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_combat_ratings", "gtCombatRatings", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_oct_regen_hp", "gtOCTRegenHP", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_regen_hp_per_spt", "gtRegenHPPerSpt", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_regen_mp_per_spt", "gtRegenMPPerSpt", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_oct_class_combat_rating_scalar", "gtOCTClassCombatRatingScalar", {none, none, 8}, class_combat_rating_scalar},
    {"dbc_gt_npc_mana_cost_scaler", "gtNPCManaCostScaler", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_oct_regen_mp", "gtOCTRegenMP", {none, 4, 4}, curve, 0, Ids::row_number},
    {"dbc_gt_barber_shop_cost_base", "gtBarberShopCostBase", {none, none, 4}, curve, 0, Ids::row_number},
    {"dbc_team_contribution_points", "TeamContributionPoints", {none, none, 8}, team_contribution_points},
    {"dbc_game_tables", "GameTables", {none, 12, 12}, game_tables, 0, Ids::row_number},
};

} // namespace

std::span<const TableSpec> curves() noexcept
{
    return all;
}

} // namespace cm::extract::db
