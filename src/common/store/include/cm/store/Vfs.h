// SPDX-License-Identifier: MIT
// The store's VFS: a thin shim over SQLite's default VFS that measures the syncs (fsync) of each file and, for tests
// only, injects faults.
//
// Open a database through it with OpenOptions::vfs = cm::store::vfs::install(). Everything is forwarded to the
// default VFS (same files, same locks: connections with and without the shim share a database safely). It adds:
// - per-file counters (syncs and their time, writes and bytes), read with stats_of() on the connection's thread;
// - faults, armed at run time for the files under one directory: a slow sync, a sync or a write that fails with an
//   I/O error, a full disk (a write that grows a file fails with SQLITE_FULL). Unarmed, they cost one atomic load.
//
//     vfs::set_faults({.sync_delay = std::chrono::seconds(2)}, dir);  // every sync under `dir` takes 2 s more
//     ...
//     vfs::clear_faults();
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>

namespace cm::store
{

class Database;

namespace vfs
{

// Registers the shim once (thread-safe) and returns its name, for OpenOptions::vfs. Not the default VFS.
[[nodiscard]] char const* install();

struct FileStats
{
    std::uint64_t syncs = 0;
    std::uint64_t sync_ns = 0;     // total time spent in syncs
    std::uint64_t sync_max_ns = 0; // the longest one
    std::uint64_t writes = 0;
    std::uint64_t bytes_written = 0;
};

struct ConnectionStats
{
    bool measured = false; // false: the connection does not use the shim (all zeros)
    FileStats database;    // the main database file
    FileStats wal;         // its WAL (or rollback journal), once opened
};

// The counters of a connection's files since they were opened. On the connection's thread.
[[nodiscard]] ConnectionStats stats_of(Database& db);

struct Faults
{
    std::chrono::milliseconds sync_delay{0}; // added to every sync
    bool fail_sync = false;                  // a sync returns SQLITE_IOERR_FSYNC
    bool fail_write = false;                 // a write or truncate returns SQLITE_IOERR_WRITE
    bool disk_full = false;                  // a write past the end of a file returns SQLITE_FULL
};

// Arms faults for the files whose path starts with `scope` (a directory, made absolute); an empty scope: every
// file opened through the shim. Replaces the previous faults. For tests.
void set_faults(Faults const& faults, std::filesystem::path const& scope = {});
void clear_faults();

} // namespace vfs
} // namespace cm::store
