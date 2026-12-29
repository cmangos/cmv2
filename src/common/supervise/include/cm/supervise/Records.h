// SPDX-License-Identifier: MIT
// What a supervisor keeps between two runs, behind one small interface: the profiles this machine allows, the
// children it runs (so that a restarted supervisor re-adopts them), and the port of its local link (chosen at first
// start and kept: running children reconnect to it after a restart).
//
//   MemoryChildStore   in memory, for the tests (one store shared by two supervisors stands for a restart);
//   DatabaseChildStore in the program's own database (DatabaseRecords.h).
//
// Calls come from one thread at a time (the supervisor's). Every call may fail (disk full, locked database): the
// error says why, and the caller logs it.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Supervision.h>
#include <cm/store/Error.h>
#include <cm/supervise/Profiles.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::supervise
{

struct StoreError
{
    std::string message;
    store::Error cause{}; // NOLINT(readability-redundant-member-init): that of the database, when it is one's
};

template <class T>
using StoreResult = cm::expected<T, StoreError>;

// What happens when a child ends without being told to (crash, freeze, exit), or dies while its supervisor is away.
enum class Restart : std::uint8_t
{
    never,      // a node's game process: the end is reported (a confirmed death) and the child forgotten; the login service
                // decides whether to start a replacement, with a new process id
    on_failure, // the supervisor's services: restarted with growing delays, given up after too many failures
};

// One key of a child, with the kind of identity it is.
struct ChildKey
{
    link::ProcessKind kind = link::ProcessKind::map;
    link::Fingerprint key;

    bool operator==(const ChildKey&) const = default;
};

// A child this supervisor runs (or will restart).
struct ChildRecord
{
    std::uint64_t id = 0; // given by whoever orders it: a process id (the login service), a service id (the supervisor)
    link::ProcessKind kind = link::ProcessKind::map;
    std::string profile;
    std::uint32_t realm = 0;       // a game process's realm (1-255); 0: none (a centre service)
    std::uint32_t pid = 0;         // 0 while waiting to be (re)started
    std::uint64_t process_tag = 0; // tells the process from a later one with the same pid (Platform.h); 0: unknown
    std::vector<ChildKey> keys;    // its keys once it has connected to its supervisor (one per identity)
    Restart restart = Restart::never;
    bool stop_ordered = false; // its stop was ordered: it ends, and is never restarted

    bool operator==(const ChildRecord&) const = default;
};

class ChildStore
{
public:
    virtual ~ChildStore() = default;

    // ---- Profiles allowed on this machine (by name) ----
    [[nodiscard]] virtual StoreResult<std::vector<Profile>> profiles() = 0;
    [[nodiscard]] virtual StoreResult<std::optional<Profile>> profile(std::string_view name) = 0;
    [[nodiscard]] virtual StoreResult<void> put_profile(const Profile& profile) = 0; // insert or replace
    [[nodiscard]] virtual StoreResult<bool> remove_profile(std::string_view name) = 0; // false: there was none

    // ---- Children (by id) ----
    [[nodiscard]] virtual StoreResult<std::vector<ChildRecord>> children() = 0;
    [[nodiscard]] virtual StoreResult<void> put_child(const ChildRecord& child) = 0; // insert or replace
    // The same, then `kept`: it is found again by a supervisor that comes after us, whatever happens to us now; or cannot be kept (the
    // error returned, or logged by a store that writes later). At once, or later on the supervisor's thread.
    // NOLINTNEXTLINE(performance-unnecessary-value-param): kept beyond the call by those that write later
    [[nodiscard]] virtual StoreResult<void> put_child_then(const ChildRecord& child, std::function<void()> kept)
    {
        auto done = put_child(child);
        kept();
        return done;
    }
    [[nodiscard]] virtual StoreResult<void> remove_child(std::uint64_t id) = 0;

    // ---- The port of the local link ----
    [[nodiscard]] virtual StoreResult<std::optional<std::uint16_t>> listen_port() = 0;
    [[nodiscard]] virtual StoreResult<void> set_listen_port(std::uint16_t port) = 0;
};

class MemoryChildStore final : public ChildStore
{
public:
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
    std::map<std::string, Profile, std::less<>> m_profiles;
    std::map<std::uint64_t, ChildRecord> m_children;
    std::optional<std::uint16_t> m_port;
};

} // namespace cm::supervise
