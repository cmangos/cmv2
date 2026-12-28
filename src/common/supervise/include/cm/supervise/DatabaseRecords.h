// SPDX-License-Identifier: MIT
// ChildStore in the program's own database, on every engine (cm::store).
//
// The tables are the program's: its migrations make them (supervise_tables). Unsigned 64-bit ids are stored as their two's
// complement.
//
//   supervise_profile   what this machine allows (name, kind, program, data directory, expansion, game port)
//   supervise_child     the children: id, kind, profile, realm, pid and process tag, keys, restart policy, stop ordered. `keys`
//                       packs one entry per identity: its kind (1 byte), then its fingerprint (32 bytes).
//   supervise_state     values the supervisor chooses itself and keeps (listen_port)
#pragma once

#include <cm/store/Database.h>
#include <cm/store/Tables.h>
#include <cm/supervise/Records.h>

#include <string_view>
#include <vector>

namespace cm::supervise
{

// For the program's migrations: create_table() of each.
[[nodiscard]] std::vector<store::Table> supervise_tables();
// And for a later one: the web page is a kind of process too.
[[nodiscard]] std::vector<store::Operation> supervise_changes_for_web();

class DatabaseChildStore final : public ChildStore
{
public:
    // `db` must outlive the store, and have the tables.
    explicit DatabaseChildStore(store::Database& db) noexcept : m_db(db) {}

    StoreResult<std::vector<Profile>> profiles() override;
    StoreResult<std::optional<Profile>> profile(std::string_view name) override;
    StoreResult<void> put_profile(const Profile& profile) override;
    StoreResult<bool> remove_profile(std::string_view name) override;

    StoreResult<std::vector<ChildRecord>> children() override;
    StoreResult<void> put_child(const ChildRecord& child) override;
    StoreResult<void> remove_child(std::uint64_t id) override;

    StoreResult<std::optional<std::uint16_t>> listen_port() override;
    StoreResult<void> set_listen_port(std::uint16_t port) override;

private:
    store::Database& m_db;
};

} // namespace cm::supervise
