// SPDX-License-Identifier: MIT
// What a player does of their characters at the character screen: see them, make one, delete or rename one of their own.
//
// The one who asks may ask again without knowing what became of the first time: this service fell, or its answer was lost. What
// was done is then answered as done. A character is never made twice, and a name never lost.
#pragma once

#include "vault/db/Characters.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreScreen.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <vector>

namespace cm::vault
{

// How long a creation asked again is known to be the same one.
inline constexpr std::int64_t same_creation_s = 60;

[[nodiscard]] cm::expected<std::vector<link::msg::CharacterSummary>, store::Error> screen_of(
    store::Database& db, std::int64_t realm, std::int64_t account);
[[nodiscard]] cm::expected<link::msg::CharacterCreated, store::Error> create_at_screen(
    store::Database& db, link::msg::CharacterCreate const& asked, CreationRules const& rules, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::CharacterDeleted, store::Error> delete_at_screen(
    store::Database& db, News& news, link::msg::CharacterDelete const& asked, std::int64_t now);
// Only a character whose player was asked for another name (ask_for_a_name).
[[nodiscard]] cm::expected<link::msg::CharacterRenamed, store::Error> rename_at_screen(
    store::Database& db, News& news, link::msg::CharacterRename const& asked, link::msg::NamingRules const& rules);

} // namespace cm::vault
