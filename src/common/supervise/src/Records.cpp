// SPDX-License-Identifier: MIT
#include <cm/supervise/Records.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/DatabaseRecords.h>

#include <chrono>
#include <cstddef>
#include <utility>

namespace cm::supervise
{

// ---- MemoryChildStore ----

StoreResult<std::vector<Profile>> MemoryChildStore::profiles()
{
    std::vector<Profile> all;
    all.reserve(m_profiles.size());
    for (auto const& [name, profile] : m_profiles)
        all.push_back(profile);
    return all;
}

StoreResult<std::optional<Profile>> MemoryChildStore::profile(std::string_view name)
{
    auto const it = m_profiles.find(name);
    if (it == m_profiles.end())
        return std::optional<Profile>{};
    return std::optional<Profile>{it->second};
}

StoreResult<void> MemoryChildStore::put_profile(const Profile& profile)
{
    m_profiles.insert_or_assign(profile.name, profile);
    return {};
}

StoreResult<bool> MemoryChildStore::remove_profile(std::string_view name)
{
    auto const it = m_profiles.find(name);
    if (it == m_profiles.end())
        return false;
    m_profiles.erase(it);
    return true;
}

StoreResult<std::vector<ChildRecord>> MemoryChildStore::children()
{
    std::vector<ChildRecord> all;
    all.reserve(m_children.size());
    for (auto const& [id, child] : m_children)
        all.push_back(child);
    return all;
}

StoreResult<void> MemoryChildStore::put_child(const ChildRecord& child)
{
    m_children.insert_or_assign(child.id, child);
    return {};
}

StoreResult<void> MemoryChildStore::remove_child(std::uint64_t id)
{
    m_children.erase(id);
    return {};
}

StoreResult<std::optional<std::uint16_t>> MemoryChildStore::listen_port()
{
    return m_port;
}

StoreResult<void> MemoryChildStore::set_listen_port(std::uint16_t port)
{
    m_port = port;
    return {};
}

// ---- DatabaseChildStore ----

namespace
{

constexpr std::size_t key_entry = 1 + link::Fingerprint::size;

std::int64_t now() noexcept
{
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

StoreError failure(const store::Error& error)
{
    return StoreError{store::describe(error), error};
}

std::int64_t to_sql(std::uint64_t value) noexcept
{
    return static_cast<std::int64_t>(value);
}

std::uint64_t from_sql(std::int64_t value) noexcept
{
    return static_cast<std::uint64_t>(value);
}

std::vector<std::uint8_t> pack_keys(const std::vector<ChildKey>& keys)
{
    std::vector<std::uint8_t> packed;
    packed.reserve(keys.size() * key_entry);
    for (auto const& entry : keys)
    {
        packed.push_back(static_cast<std::uint8_t>(entry.kind));
        packed.insert(packed.end(), entry.key.digest().begin(), entry.key.digest().end());
    }
    return packed;
}

std::vector<ChildKey> unpack_keys(std::span<const std::uint8_t> packed)
{
    std::vector<ChildKey> keys;
    for (std::size_t at = 0; at + key_entry <= packed.size(); at += key_entry)
    {
        if (packed[at] > static_cast<std::uint8_t>(link::ProcessKind::web))
            continue;
        link::Sha256 digest{};
        for (std::size_t i = 0; i < digest.size(); ++i)
            digest[i] = packed[at + 1 + i];
        keys.push_back({static_cast<link::ProcessKind>(packed[at]), link::Fingerprint{digest}});
    }
    return keys;
}

Profile read_profile(const store::Statement& row)
{
    Profile profile;
    profile.name = row.text(0);
    profile.kind = static_cast<link::ProcessKind>(row.int64(1));
    profile.binary = cm::paths::from_utf8(row.text(2));
    profile.data_dir = cm::paths::from_utf8(row.text(3));
    if (auto const expansion = row.optional_int64(4))
        profile.expansion = static_cast<link::Expansion>(*expansion);
    profile.game_port = static_cast<std::uint16_t>(row.int64(5));
    return profile;
}

ChildRecord read_child(const store::Statement& row)
{
    ChildRecord child;
    child.id = from_sql(row.int64(0));
    child.kind = static_cast<link::ProcessKind>(row.int64(1));
    child.profile = row.text(2);
    child.realm = static_cast<std::uint32_t>(row.int64(3));
    child.pid = static_cast<std::uint32_t>(row.int64(4));
    child.process_tag = from_sql(row.int64(5));
    child.keys = unpack_keys(row.blob(6));
    child.restart = row.int64(7) != 0 ? Restart::on_failure : Restart::never;
    child.stop_ordered = row.int64(8) != 0;
    return child;
}

// Runs a query and collects its rows with `read`.
template <class T, class Read, class... Args>
StoreResult<std::vector<T>> collect(store::Database& db, std::string_view sql, Read read, const Args&... args)
{
    auto statement = db.query(sql, args...);
    if (!statement)
        return cm::unexpected(failure(statement.error()));
    std::vector<T> rows;
    while (true)
    {
        auto const row = statement->next();
        if (!row)
            return cm::unexpected(failure(row.error()));
        if (!*row)
            return rows;
        rows.push_back(read(*statement));
    }
}

template <class Result>
StoreResult<void> done(const Result& result)
{
    if (!result)
        return cm::unexpected(failure(result.error()));
    return {};
}

constexpr std::string_view profile_columns = "name, kind, program, data_dir, expansion, game_port";
constexpr std::string_view child_columns = "id, kind, profile, realm, pid, process_tag, identity_keys, restart, stop_ordered";

} // namespace

std::vector<store::Table> supervise_tables()
{
    using store::blob;
    using store::integer;
    using store::text;
    // As first released: what changed since is supervise_changes_for_web().
    return {
        store::table("supervise_profile",
            {text("name", link::limits::name).primary_key(), integer("kind").between(0, 4), text("program", 1024).not_empty(),
                text("data_dir", 1024).not_empty(), integer("expansion").nullable().between(0, 2),
                integer("game_port").between(0, 65535).default_value(0), integer("allowed_at")}),
        store::table("supervise_child",
            {integer("id").primary_key(), integer("kind").between(0, 4), text("profile", link::limits::name),
                integer("realm").between(0, 255), integer("pid").between(0, 4'294'967'295), integer("process_tag"),
                blob("identity_keys", 2 * key_entry), integer("restart").between(0, 1), integer("stop_ordered").between(0, 1),
                integer("updated_at")}),
        store::table("supervise_state", {text("name", 64).primary_key(), integer("value")}),
    };
}

std::vector<store::Operation> supervise_changes_for_web()
{
    auto const kind = [] {
        auto column = store::integer("kind");
        return column.between(0, 5);
    };
    return {store::change_column("supervise_profile", kind()), store::change_column("supervise_child", kind())};
}

StoreResult<std::vector<Profile>> DatabaseChildStore::profiles()
{
    return collect<Profile>(m_db, std::string{"SELECT "} + std::string{profile_columns} +
                                      " FROM supervise_profile ORDER BY name",
                            read_profile);
}

StoreResult<std::optional<Profile>> DatabaseChildStore::profile(std::string_view name)
{
    auto const rows = collect<Profile>(m_db, std::string{"SELECT "} + std::string{profile_columns} +
                                                 " FROM supervise_profile WHERE name = ?1",
                                       read_profile, name);
    if (!rows)
        return cm::unexpected(rows.error());
    if (rows->empty())
        return std::optional<Profile>{};
    return std::optional<Profile>{rows->front()};
}

StoreResult<void> DatabaseChildStore::put_profile(const Profile& profile)
{
    return done(m_db.upsert("supervise_profile", "name", "kind, program, data_dir, expansion, game_port, allowed_at", profile.name,
        profile.kind, cm::paths::to_utf8(profile.binary), cm::paths::to_utf8(profile.data_dir), profile.expansion, profile.game_port, now()));
}

StoreResult<bool> DatabaseChildStore::remove_profile(std::string_view name)
{
    auto const changed = m_db.exec("DELETE FROM supervise_profile WHERE name = ?1", name);
    if (!changed)
        return cm::unexpected(failure(changed.error()));
    return *changed != 0;
}

StoreResult<std::vector<ChildRecord>> DatabaseChildStore::children()
{
    return collect<ChildRecord>(
        m_db, std::string{"SELECT "} + std::string{child_columns} + " FROM supervise_child ORDER BY id", read_child);
}

StoreResult<void> DatabaseChildStore::put_child(const ChildRecord& child)
{
    return done(m_db.upsert("supervise_child", "id",
        "kind, profile, realm, pid, process_tag, identity_keys, restart, stop_ordered, updated_at", to_sql(child.id), child.kind,
        child.profile, child.realm, child.pid, to_sql(child.process_tag), pack_keys(child.keys),
        child.restart == Restart::on_failure, child.stop_ordered, now()));
}

StoreResult<void> DatabaseChildStore::remove_child(std::uint64_t id)
{
    return done(m_db.exec("DELETE FROM supervise_child WHERE id = ?1", to_sql(id)));
}

StoreResult<std::optional<std::uint16_t>> DatabaseChildStore::listen_port()
{
    auto const value = m_db.scalar_int64("SELECT value FROM supervise_state WHERE name = 'listen_port'");
    if (!value)
        return cm::unexpected(failure(value.error()));
    auto const port = value->value_or(0);
    if (port < 1 || port > 65535)
        return std::optional<std::uint16_t>{};
    return std::optional<std::uint16_t>{static_cast<std::uint16_t>(port)};
}

StoreResult<void> DatabaseChildStore::set_listen_port(std::uint16_t port)
{
    return done(m_db.upsert("supervise_state", "name", "value", "listen_port", port));
}

} // namespace cm::supervise
