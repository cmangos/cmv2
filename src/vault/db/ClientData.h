// SPDX-License-Identifier: MIT
// What a client asks the server to keep for it (link/msg/StoreClient.h): its settings, its keys, its macros, its windows, in numbered
// slots, and the tutorials its account has seen. Kept as they came, and never read here.
//
//   account_client_data      a slot of an account, in the common database: the client has one such file for all the realms, and copies
//                            that differ from one realm to the next would bring an older one back
//   account_tutorial         the tutorials it has seen, a bit each, there too; no row: none
//   character_client_data    a slot of a character, in the database of its realm
//
// Those of an account are kept apart for each game (`client_family`, "tbc-2.4.3"): their files are not the same. A character has one
// game, that of its realm.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreClient.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::vault
{

struct ClientAccount
{
    std::int64_t account = 0;
    std::string family;
};

using ClientSlots = std::vector<link::msg::ClientDataEntry>;

// The slots of `mask` that hold something, in their order; their bytes when `with_data`.
[[nodiscard]] cm::expected<ClientSlots, store::Error> account_slots(
    store::Database& db, ClientAccount const& of, std::uint32_t mask, bool with_data);
// Nothing of a character that is not a living one of this account and this realm.
[[nodiscard]] cm::expected<ClientSlots, store::Error> character_slots(
    store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character, std::uint32_t mask, bool with_data);

// The whole of a slot; a size of 0 empties it.
[[nodiscard]] cm::expected<void, store::Error> write_account_slot(
    store::Database& db, ClientAccount const& of, link::msg::ClientDataSet const& slot);
// False, and nothing is written: not a living character of this account and this realm.
[[nodiscard]] cm::expected<bool, store::Error> write_character_slot(
    store::Database& db, std::int64_t realm, std::int64_t account, link::msg::ClientDataSet const& slot);

[[nodiscard]] cm::expected<std::vector<std::uint8_t>, store::Error> tutorials_of(store::Database& db, ClientAccount const& of);
[[nodiscard]] cm::expected<void, store::Error> write_tutorials(store::Database& db, ClientAccount const& of, std::vector<std::uint8_t> bits);

// Of an account that is erased, in every game; its characters' go with them (Erase.h).
[[nodiscard]] cm::expected<void, store::Error> erase_client_data(store::Database& db, std::int64_t account);

} // namespace cm::vault
