// SPDX-License-Identifier: MIT
// Where a database is, and a connection to it set up for what it is for. What the engines do each their own way when a
// service writes and reads all the time (store::Writer, store::ReadPool) is here: checkpoints, durability, full disks.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <variant>

namespace cm::store
{

// A file (SQLite), or a database of a server.
using Place = std::variant<std::filesystem::path, ServerOptions>;

enum class ConnectionRole : std::uint8_t
{
    // The only writer of a service (store::Writer): what it commits survives a power cut. SQLite: it never waits for a
    // lock, and checkpoints itself. A server that would lose the last commits in a power cut is refused.
    writer,
    // Reads only (store::ReadPool).
    reader,
};

struct ConnectionOptions
{
    ConnectionRole role = ConnectionRole::reader;
    // SQLite only.
    std::chrono::milliseconds lock_wait{5000}; // the reader; the writer never waits
    std::int64_t cache_kib = 0;                // 0: the default of SQLite
    bool measure = false;                      // time the syncs (sync_stats), through our VFS (Vfs.h)
    char const* vfs = nullptr;                 // a registered VFS; nullptr: the default one
};

// The database must exist: its migrations make it.
[[nodiscard]] cm::expected<Database, Error> connect(Place const& place, ConnectionOptions const& options);

enum class CheckpointMode : std::uint8_t
{
    passive,  // copy what it can of the journal into the database, without waiting for anybody
    truncate, // the same, then empty the journal (only when no reader is inside a read)
};

struct CheckpointResult
{
    bool busy = false;   // a reader or another connection prevented part of it: not an error, try later
    int log_frames = -1; // frames left in the journal after it
};

// A checkpoint of SQLite's journal. A server sees to its own: nothing is done.
[[nodiscard]] cm::expected<CheckpointResult, Error> checkpoint(Database& db, CheckpointMode mode);

// Told the frames of SQLite's journal after each commit of a connection, on its thread, inside the commit: quick. The
// object must outlive the connection.
struct JournalWatch
{
    void (*on_frames)(void* context, int frames) = nullptr;
    void* context = nullptr;
};
void watch_journal(Database& db, JournalWatch* watch);

// The size of SQLite's journal; nothing when unknown, and on a server.
[[nodiscard]] std::optional<std::uint64_t> journal_bytes(Place const& place);

// The syncs of a connection since it was opened (ConnectionOptions::measure).
struct SyncStats
{
    bool measured = false;
    std::uint64_t syncs = 0;   // database and journal
    std::uint64_t sync_ns = 0; // their total time
};
[[nodiscard]] SyncStats sync_stats(Database& db);

// Whether this error of `engine` says that the disk is full.
[[nodiscard]] bool is_disk_full(Engine engine, Error const& error) noexcept;

} // namespace cm::store
