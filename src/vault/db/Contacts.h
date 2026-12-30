// SPDX-License-Identifier: MIT
// The friends and the ignored of the characters: a row for each one a character has in its list, as a friend, ignored, or both. The
// social service applies them, and says how many there may be.
//
// A character that is deleted leaves every list, and loses its own; given back, it begins again without.
#pragma once

#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <optional>
#include <string>

namespace cm::vault
{

// Of the races that players have, the same in every version. Another one, that someone added: nothing is known of it.
[[nodiscard]] std::optional<link::Faction> faction_of(std::int64_t race);

// One list for each character asked, in the same order.
[[nodiscard]] cm::expected<link::msg::ContactsLoaded, store::Error> contacts_of(store::Database& db, link::msg::ContactsLoad const& asked);
// Asked again: the same row, and the same answer.
[[nodiscard]] cm::expected<link::msg::ContactWritten, store::Error> write_contact(store::Database& db, link::msg::ContactWrite const& asked);

// Parts of what is done to a character (Characters.h), in the same transaction.
[[nodiscard]] cm::expected<void, store::Error> contact_deleted(store::Database& db, News& news, std::int64_t realm, std::int64_t character);
[[nodiscard]] cm::expected<void, store::Error> contact_renamed(
    store::Database& db, News& news, std::int64_t realm, std::int64_t character, std::string const& name);

} // namespace cm::vault
