// SPDX-License-Identifier: MIT
// The rows of a character that only the map that holds it writes: all that it is but its name, its looks and its items. Each table is
// written by what its description says (schema/character/): one row put whole, rows put and deleted by their key, all of them
// replaced, or those of a parent.
//
// In the transaction of a save (Saves.h), which refuses before what is not in this list. What a row cannot be is an error of
// ErrorKind::constraint: the save is refused.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreData.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>

// Parents first, as gen::all_row_domains.
#define CM_VAULT_OWN_ROWS(X)                                                                                                               \
    X(character_place)                                                                                                                     \
    X(character_progress)                                                                                                                  \
    X(character_sheet)                                                                                                                     \
    X(character_outfit)                                                                                                                    \
    X(character_bits)                                                                                                                      \
    X(character_spell)                                                                                                                     \
    X(character_talent)                                                                                                                    \
    X(character_glyph)                                                                                                                     \
    X(character_spell_cooldown)                                                                                                            \
    X(character_aura)                                                                                                                      \
    X(character_aura_effect)                                                                                                               \
    X(character_skill)                                                                                                                     \
    X(character_skill_forgotten)                                                                                                           \
    X(character_reputation)                                                                                                                \
    X(character_action)                                                                                                                    \
    X(character_taxi_node)                                                                                                                 \
    X(character_taxi_path)                                                                                                                 \
    X(character_equipment_set)                                                                                                             \
    X(character_equipment_set_item)                                                                                                        \
    X(character_corpse)

namespace cm::vault
{

[[nodiscard]] cm::expected<void, store::Error> write_own_changes(
    store::Database& db, std::int64_t character, link::msg::gen::CharacterChanges const& changes);
// The whole character: what is not in it goes. What the store keeps beside (when it left) stays.
[[nodiscard]] cm::expected<void, store::Error> write_own_rows(
    store::Database& db, std::int64_t character, link::msg::gen::CharacterRows const& rows);
// Added to `out`, in the order of their keys.
[[nodiscard]] cm::expected<void, store::Error> read_own_rows(
    store::Database& db, std::int64_t character, link::msg::gen::CharacterRows& out);

} // namespace cm::vault
