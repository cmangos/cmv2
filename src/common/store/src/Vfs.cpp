// SPDX-License-Identifier: MIT
#include <cm/store/Vfs.h>

#include <cm/store/Database.h>

#include <sqlite3.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <new>
#include <string>
#include <system_error>
#include <thread>

namespace cm::store::vfs
{

namespace
{

constexpr char const* shim_name = "cm-store";

// --- Faults ---------------------------------------------------------------------------------------------------

struct FaultState
{
    std::atomic<bool> armed{false}; // the fast path: false, nothing else is read
    std::mutex mutex;
    Faults faults;
    // The same directory by its two names: a link (macOS), a short name (Windows) may be in the one SQLite gives.
    std::string scope;
    std::string scope_as_given;
};

FaultState& fault_state()
{
    static FaultState state;
    return state;
}

// The faults that apply to `path` now, or nothing.
bool faults_for(std::string const& path, Faults& out)
{
    auto& state = fault_state();
    if (!state.armed.load(std::memory_order_acquire))
        return false;
    std::lock_guard const lock{state.mutex};
    if (!state.scope.empty() && !path.starts_with(state.scope) && !path.starts_with(state.scope_as_given))
        return false;
    out = state.faults;
    return true;
}

// --- Files ----------------------------------------------------------------------------------------------------

struct Counters
{
    std::atomic<std::uint64_t> syncs{0};
    std::atomic<std::uint64_t> sync_ns{0};
    std::atomic<std::uint64_t> sync_max_ns{0};
    std::atomic<std::uint64_t> writes{0};
    std::atomic<std::uint64_t> bytes_written{0};
};

// The shim's file: SQLite's base first (its pMethods point to ours), then our state, then the real file of the
// default VFS, in the same allocation (szOsFile covers both).
struct ShimFile
{
    sqlite3_file base;
    sqlite3_file* real = nullptr;
    std::string* path = nullptr;
    Counters counters;
};

constexpr std::size_t shim_size = (sizeof(ShimFile) + alignof(std::max_align_t) - 1) & ~(alignof(std::max_align_t) - 1);

ShimFile* shim_of(sqlite3_file* file) noexcept
{
    return reinterpret_cast<ShimFile*>(file); // NOLINT: SQLite's C inheritance, base is the first member
}

sqlite3_file* real_of(sqlite3_file* file) noexcept
{
    return shim_of(file)->real;
}

sqlite3_vfs* real_vfs = nullptr;
sqlite3_vfs shim_vfs{};
sqlite3_io_methods shim_methods{};

int shim_close(sqlite3_file* file)
{
    auto* shim = shim_of(file);
    int const rc = shim->real->pMethods != nullptr ? shim->real->pMethods->xClose(shim->real) : SQLITE_OK;
    delete shim->path;
    shim->~ShimFile();
    return rc;
}

int shim_read(sqlite3_file* file, void* buffer, int amount, sqlite3_int64 offset)
{
    auto* real = real_of(file);
    return real->pMethods->xRead(real, buffer, amount, offset);
}

int shim_write(sqlite3_file* file, void const* buffer, int amount, sqlite3_int64 offset)
{
    auto* shim = shim_of(file);
    auto* real = shim->real;
    Faults faults;
    if (faults_for(*shim->path, faults))
    {
        if (faults.fail_write)
            return SQLITE_IOERR_WRITE;
        if (faults.disk_full)
        {
            sqlite3_int64 size = 0;
            if (real->pMethods->xFileSize(real, &size) != SQLITE_OK || offset + amount > size)
                return SQLITE_FULL;
        }
    }
    int const rc = real->pMethods->xWrite(real, buffer, amount, offset);
    if (rc == SQLITE_OK)
    {
        shim->counters.writes.fetch_add(1, std::memory_order_relaxed);
        shim->counters.bytes_written.fetch_add(static_cast<std::uint64_t>(amount), std::memory_order_relaxed);
    }
    return rc;
}

int shim_truncate(sqlite3_file* file, sqlite3_int64 size)
{
    auto* shim = shim_of(file);
    Faults faults;
    if (faults_for(*shim->path, faults) && faults.fail_write)
        return SQLITE_IOERR_TRUNCATE;
    return shim->real->pMethods->xTruncate(shim->real, size);
}

int shim_sync(sqlite3_file* file, int flags)
{
    auto* shim = shim_of(file);
    auto const start = std::chrono::steady_clock::now();
    Faults faults;
    if (faults_for(*shim->path, faults))
    {
        if (faults.sync_delay.count() > 0)
            std::this_thread::sleep_for(faults.sync_delay);
        if (faults.fail_sync)
            return SQLITE_IOERR_FSYNC;
    }
    int const rc = shim->real->pMethods->xSync(shim->real, flags);
    auto const ns = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    auto& counters = shim->counters;
    counters.syncs.fetch_add(1, std::memory_order_relaxed);
    counters.sync_ns.fetch_add(ns, std::memory_order_relaxed);
    auto previous = counters.sync_max_ns.load(std::memory_order_relaxed);
    while (ns > previous && !counters.sync_max_ns.compare_exchange_weak(previous, ns, std::memory_order_relaxed))
    {
    }
    return rc;
}

int shim_file_size(sqlite3_file* file, sqlite3_int64* size)
{
    auto* real = real_of(file);
    return real->pMethods->xFileSize(real, size);
}

int shim_lock(sqlite3_file* file, int level)
{
    auto* real = real_of(file);
    return real->pMethods->xLock(real, level);
}

int shim_unlock(sqlite3_file* file, int level)
{
    auto* real = real_of(file);
    return real->pMethods->xUnlock(real, level);
}

int shim_check_reserved_lock(sqlite3_file* file, int* out)
{
    auto* real = real_of(file);
    return real->pMethods->xCheckReservedLock(real, out);
}

int shim_file_control(sqlite3_file* file, int op, void* arg)
{
    auto* real = real_of(file);
    return real->pMethods->xFileControl(real, op, arg);
}

int shim_sector_size(sqlite3_file* file)
{
    auto* real = real_of(file);
    return real->pMethods->xSectorSize(real);
}

int shim_device_characteristics(sqlite3_file* file)
{
    auto* real = real_of(file);
    return real->pMethods->xDeviceCharacteristics(real);
}

int shim_shm_map(sqlite3_file* file, int page, int size, int extend, void volatile** out)
{
    auto* real = real_of(file);
    return real->pMethods->xShmMap(real, page, size, extend, out);
}

int shim_shm_lock(sqlite3_file* file, int offset, int n, int flags)
{
    auto* real = real_of(file);
    return real->pMethods->xShmLock(real, offset, n, flags);
}

void shim_shm_barrier(sqlite3_file* file)
{
    auto* real = real_of(file);
    real->pMethods->xShmBarrier(real);
}

int shim_shm_unmap(sqlite3_file* file, int delete_flag)
{
    auto* real = real_of(file);
    return real->pMethods->xShmUnmap(real, delete_flag);
}

int shim_fetch(sqlite3_file* file, sqlite3_int64 offset, int amount, void** out)
{
    auto* real = real_of(file);
    return real->pMethods->xFetch(real, offset, amount, out);
}

int shim_unfetch(sqlite3_file* file, sqlite3_int64 offset, void* page)
{
    auto* real = real_of(file);
    return real->pMethods->xUnfetch(real, offset, page);
}

// --- The VFS --------------------------------------------------------------------------------------------------

int shim_open(sqlite3_vfs*, sqlite3_filename name, sqlite3_file* file, int flags, int* out_flags)
{
    auto* shim = new (file) ShimFile{};
    shim->base.pMethods = nullptr; // until the real open succeeds: SQLite then does not call xClose
    shim->real = reinterpret_cast<sqlite3_file*>(reinterpret_cast<unsigned char*>(file) + shim_size); // NOLINT
    shim->real->pMethods = nullptr;
    int const rc = real_vfs->xOpen(real_vfs, name, shim->real, flags, out_flags);
    if (rc != SQLITE_OK || shim->real->pMethods == nullptr)
    {
        if (shim->real->pMethods != nullptr)
            shim->real->pMethods->xClose(shim->real);
        shim->~ShimFile();
        return rc != SQLITE_OK ? rc : SQLITE_CANTOPEN;
    }
    try
    {
        shim->path = new std::string(name != nullptr ? name : "");
    }
    catch (std::bad_alloc const&)
    {
        shim->real->pMethods->xClose(shim->real);
        shim->~ShimFile();
        return SQLITE_NOMEM;
    }
    shim->base.pMethods = &shim_methods;
    return SQLITE_OK;
}

int shim_delete(sqlite3_vfs*, char const* name, int sync_dir)
{
    return real_vfs->xDelete(real_vfs, name, sync_dir);
}

int shim_access(sqlite3_vfs*, char const* name, int flags, int* out)
{
    return real_vfs->xAccess(real_vfs, name, flags, out);
}

int shim_full_pathname(sqlite3_vfs*, char const* name, int size, char* out)
{
    return real_vfs->xFullPathname(real_vfs, name, size, out);
}

void* shim_dl_open(sqlite3_vfs*, char const* name)
{
    return real_vfs->xDlOpen(real_vfs, name);
}

void shim_dl_error(sqlite3_vfs*, int size, char* out)
{
    real_vfs->xDlError(real_vfs, size, out);
}

using Symbol = void (*)();
Symbol shim_dl_sym(sqlite3_vfs*, void* handle, char const* name)
{
    return real_vfs->xDlSym(real_vfs, handle, name);
}

void shim_dl_close(sqlite3_vfs*, void* handle)
{
    real_vfs->xDlClose(real_vfs, handle);
}

int shim_randomness(sqlite3_vfs*, int size, char* out)
{
    return real_vfs->xRandomness(real_vfs, size, out);
}

int shim_sleep(sqlite3_vfs*, int microseconds)
{
    return real_vfs->xSleep(real_vfs, microseconds);
}

int shim_current_time(sqlite3_vfs*, double* out)
{
    return real_vfs->xCurrentTime(real_vfs, out);
}

int shim_get_last_error(sqlite3_vfs*, int size, char* out)
{
    return real_vfs->xGetLastError(real_vfs, size, out);
}

int shim_current_time_int64(sqlite3_vfs*, sqlite3_int64* out)
{
    return real_vfs->xCurrentTimeInt64(real_vfs, out);
}

int shim_set_system_call(sqlite3_vfs*, char const* name, sqlite3_syscall_ptr call)
{
    return real_vfs->xSetSystemCall(real_vfs, name, call);
}

sqlite3_syscall_ptr shim_get_system_call(sqlite3_vfs*, char const* name)
{
    return real_vfs->xGetSystemCall(real_vfs, name);
}

char const* shim_next_system_call(sqlite3_vfs*, char const* name)
{
    return real_vfs->xNextSystemCall(real_vfs, name);
}

char const* do_install()
{
    real_vfs = sqlite3_vfs_find(nullptr);
    if (real_vfs == nullptr)
        return nullptr;

    shim_methods.iVersion = 3;
    shim_methods.xClose = shim_close;
    shim_methods.xRead = shim_read;
    shim_methods.xWrite = shim_write;
    shim_methods.xTruncate = shim_truncate;
    shim_methods.xSync = shim_sync;
    shim_methods.xFileSize = shim_file_size;
    shim_methods.xLock = shim_lock;
    shim_methods.xUnlock = shim_unlock;
    shim_methods.xCheckReservedLock = shim_check_reserved_lock;
    shim_methods.xFileControl = shim_file_control;
    shim_methods.xSectorSize = shim_sector_size;
    shim_methods.xDeviceCharacteristics = shim_device_characteristics;
    shim_methods.xShmMap = shim_shm_map;
    shim_methods.xShmLock = shim_shm_lock;
    shim_methods.xShmBarrier = shim_shm_barrier;
    shim_methods.xShmUnmap = shim_shm_unmap;
    shim_methods.xFetch = shim_fetch;
    shim_methods.xUnfetch = shim_unfetch;

    shim_vfs.iVersion = std::min(real_vfs->iVersion, 3);
    shim_vfs.szOsFile = static_cast<int>(shim_size) + real_vfs->szOsFile;
    shim_vfs.mxPathname = real_vfs->mxPathname;
    shim_vfs.zName = shim_name;
    shim_vfs.xOpen = shim_open;
    shim_vfs.xDelete = shim_delete;
    shim_vfs.xAccess = shim_access;
    shim_vfs.xFullPathname = shim_full_pathname;
    shim_vfs.xDlOpen = shim_dl_open;
    shim_vfs.xDlError = shim_dl_error;
    shim_vfs.xDlSym = shim_dl_sym;
    shim_vfs.xDlClose = shim_dl_close;
    shim_vfs.xRandomness = shim_randomness;
    shim_vfs.xSleep = shim_sleep;
    shim_vfs.xCurrentTime = shim_current_time;
    shim_vfs.xGetLastError = shim_get_last_error;
    if (shim_vfs.iVersion >= 2)
        shim_vfs.xCurrentTimeInt64 = shim_current_time_int64;
    if (shim_vfs.iVersion >= 3)
    {
        shim_vfs.xSetSystemCall = shim_set_system_call;
        shim_vfs.xGetSystemCall = shim_get_system_call;
        shim_vfs.xNextSystemCall = shim_next_system_call;
    }
    if (sqlite3_vfs_register(&shim_vfs, 0) != SQLITE_OK)
        return nullptr;
    return shim_name;
}

FileStats read_counters(sqlite3_file* file) noexcept
{
    FileStats out;
    if (file == nullptr || file->pMethods != &shim_methods)
        return out;
    auto const& counters = shim_of(file)->counters;
    out.syncs = counters.syncs.load(std::memory_order_relaxed);
    out.sync_ns = counters.sync_ns.load(std::memory_order_relaxed);
    out.sync_max_ns = counters.sync_max_ns.load(std::memory_order_relaxed);
    out.writes = counters.writes.load(std::memory_order_relaxed);
    out.bytes_written = counters.bytes_written.load(std::memory_order_relaxed);
    return out;
}

} // namespace

char const* install()
{
    static char const* const name = do_install();
    return name;
}

ConnectionStats stats_of(Database& db)
{
    ConnectionStats out;
    if (db.handle() == nullptr)
        return out;
    sqlite3_file* main = nullptr;
    sqlite3_file* journal = nullptr;
    if (sqlite3_file_control(db.handle(), "main", SQLITE_FCNTL_FILE_POINTER, static_cast<void*>(&main)) != SQLITE_OK)
        main = nullptr;
    if (sqlite3_file_control(db.handle(), "main", SQLITE_FCNTL_JOURNAL_POINTER, static_cast<void*>(&journal)) != SQLITE_OK)
        journal = nullptr;
    out.measured = main != nullptr && main->pMethods == &shim_methods;
    out.database = read_counters(main);
    out.wal = read_counters(journal);
    return out;
}

void set_faults(Faults const& faults, std::filesystem::path const& scope)
{
    auto& state = fault_state();
    std::string prefix;
    std::string as_given;
    if (!scope.empty())
    {
        std::error_code ec;
        as_given = std::filesystem::absolute(scope, ec).make_preferred().string();
        auto const canonical = std::filesystem::weakly_canonical(scope, ec);
        prefix = ec ? as_given : canonical.string();
    }
    std::lock_guard const lock{state.mutex};
    state.faults = faults;
    state.scope = std::move(prefix);
    state.scope_as_given = std::move(as_given);
    state.armed.store(true, std::memory_order_release);
}

void clear_faults()
{
    auto& state = fault_state();
    std::lock_guard const lock{state.mutex};
    state.armed.store(false, std::memory_order_release);
    state.faults = {};
    state.scope.clear();
    state.scope_as_given.clear();
}

} // namespace cm::store::vfs
