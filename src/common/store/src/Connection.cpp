// SPDX-License-Identifier: MIT
#include <cm/store/Connection.h>

#include <cm/store/Vfs.h>

#include "Remote.h"
#include "Text.h"

#include <sqlite3.h>

#include <system_error>

namespace cm::store
{

namespace
{

cm::expected<Database, Error> open_file(std::filesystem::path const& path, ConnectionOptions const& options)
{
    OpenOptions open;
    open.create = false;
    open.cache_kib = options.cache_kib;
    open.busy_timeout = options.lock_wait;
    open.vfs = options.vfs;
    if (options.measure)
    {
        open.vfs = vfs::install();
        if (open.vfs == nullptr)
            return cm::unexpected(Error{ErrorKind::cannot_open, 0, "cannot register the store's VFS"});
    }
    bool const writer = options.role == ConnectionRole::writer;
    open.read_only = !writer;
    if (writer)
    {
        open.synchronous = Synchronous::full;
        open.wal_autocheckpoint = 0; // the writer checkpoints, between its batches
    }
    auto db = Database::open(path, open);
    if (db && writer)
        sqlite3_busy_timeout(db->handle(), 0); // never waits: degraded and retrying instead
    return db;
}

// What a server loses in a power cut although it said "written": nothing, or an error that says what to change.
cm::expected<void, Error> check_durable(Database& db)
{
    bool const mysql = db.engine() == Engine::mysql;
    // MySQL: 1 is "at each commit". PostgreSQL: the sessions ask for synchronous_commit, but fsync is the server's.
    auto const durable = mysql ? db.scalar_int64("SELECT @@innodb_flush_log_at_trx_commit = 1")
                               : db.scalar_int64("SELECT CASE WHEN current_setting('fsync') = 'on' THEN 1 ELSE 0 END");
    if (!durable)
        return cm::unexpected(durable.error());
    if (durable->value_or(0) == 1)
        return {};
    return cm::unexpected(Error{ErrorKind::cannot_open, 0,
        mysql ? "this MySQL server can lose the last writes in a power cut: set innodb_flush_log_at_trx_commit = 1"
              : "this PostgreSQL server can lose its data in a power cut: set fsync = on"});
}

// The hook of SQLite: a C function, given the JournalWatch.
int on_wal_commit(void* context, sqlite3* /*db*/, char const* /*name*/, int frames)
{
    auto const* watch = static_cast<JournalWatch const*>(context);
    if (watch != nullptr && watch->on_frames != nullptr)
        watch->on_frames(watch->context, frames);
    return SQLITE_OK;
}

} // namespace

cm::expected<Database, Error> connect(Place const& place, ConnectionOptions const& options)
{
    if (auto const* const path = std::get_if<std::filesystem::path>(&place))
        return open_file(*path, options);
    auto server = std::get<ServerOptions>(place);
    server.create_database = false;
    auto db = Database::connect(server);
    if (db && options.role == ConnectionRole::writer)
        if (auto const durable = check_durable(*db); !durable)
            return cm::unexpected(durable.error());
    return db;
}

cm::expected<CheckpointResult, Error> checkpoint(Database& db, CheckpointMode mode)
{
    if (db.engine() != Engine::sqlite)
        return CheckpointResult{};
    int log = -1;
    int done = -1;
    int const rc = sqlite3_wal_checkpoint_v2(db.handle(), "main",
        mode == CheckpointMode::truncate ? SQLITE_CHECKPOINT_TRUNCATE : SQLITE_CHECKPOINT_PASSIVE, &log, &done);
    if (rc == SQLITE_OK)
        return CheckpointResult{false, mode == CheckpointMode::truncate ? 0 : log};
    if ((rc & 0xFF) == SQLITE_BUSY || (rc & 0xFF) == SQLITE_LOCKED)
        return CheckpointResult{true, log};
    return cm::unexpected(Error{ErrorKind::io, rc, detail::concat("checkpoint: ", sqlite3_errstr(rc))});
}

void watch_journal(Database& db, JournalWatch* watch)
{
    if (db.engine() == Engine::sqlite)
        sqlite3_wal_hook(db.handle(), watch != nullptr ? &on_wal_commit : nullptr, watch);
}

std::optional<std::uint64_t> journal_bytes(Place const& place)
{
    auto const* const path = std::get_if<std::filesystem::path>(&place);
    if (path == nullptr)
        return std::nullopt;
    auto journal = *path;
    journal += "-wal";
    std::error_code error;
    auto const size = std::filesystem::file_size(journal, error);
    if (error)
        return std::nullopt;
    return static_cast<std::uint64_t>(size);
}

SyncStats sync_stats(Database& db)
{
    if (db.engine() != Engine::sqlite)
        return {};
    auto const stats = vfs::stats_of(db);
    return {stats.measured, stats.database.syncs + stats.wal.syncs, stats.database.sync_ns + stats.wal.sync_ns};
}

bool is_disk_full(Engine engine, Error const& error) noexcept
{
    if (engine == Engine::sqlite)
        return (error.sqlite_code & 0xFF) == SQLITE_FULL;
    // The number of MySQL and MariaDB (disk full, table full); PostgreSQL says it in its message only.
    return engine == Engine::mysql && (error.sqlite_code == 1021 || error.sqlite_code == 1114);
}

} // namespace cm::store
