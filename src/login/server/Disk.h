// SPDX-License-Identifier: MIT
// The database of the running service: the writer thread (store::Writer: every change, its commits grouped) and a few readers
// (store::ReadPool). Nobody waits for them: work is posted, its end comes back later.
//
//   post     what a login changes: memory has it already
//   change   what the administration changes: once it is durable, memory takes the new rows of what it touched, in the order of
//            the commits, then `done` runs
//   look     a long read (a list of accounts), on a reader, once every write posted before is durable
//   glance   a read of what is durable now, on a reader: it waits for no write (the status, even when the disk is stuck)
//
// When the disk takes no more (full, an error, a lock held by another program), the logins go on from memory and their writes
// wait in the queue until it is back; change() and look() are refused at once: the administration changes nothing that memory
// would show and the disk not.
#pragma once

#include "login/db/Image.h"
#include "login/protocol/RealmList.h"
#include "login/server/Memory.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/store/Connection.h>
#include <cm/store/ReadPool.h>
#include <cm/store/Writer.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace cm::login
{

struct DiskOptions
{
    std::size_t readers = 2;
    store::WriterOptions writer{};
};

// Says in the log which realms no client can be shown, and why.
void warn_of_realms(cm::log::Log& log, std::vector<RealmEntry> const& realms);

class Disk
{
public:
    using Status = cm::expected<void, store::Error>;
    // On the writer's thread, or a reader's. The writer runs it again when a disk error undid its batch: it keeps nothing from one
    // run to the next.
    using Body = std::function<Status(store::Database&)>;
    using Done = std::function<void(Status)>; // on the given executor

    // Over a database already migrated. What is given must outlive this.
    [[nodiscard]] static cm::expected<std::unique_ptr<Disk>, store::Error> open(store::Place const& place, AccountMemory& accounts,
        RealmMemory& realms, RuleMemory& rules, Clock const& clock, cm::log::Log& log, DiskOptions options = {});
    Disk(Disk const&) = delete;
    Disk& operator=(Disk const&) = delete;
    ~Disk(); // stop()

    // From any thread.
    store::Ticket post(store::Job job);
    void change(Body body, Done done, store::Executor executor);
    void look(Body body, Done done, store::Executor executor);
    void glance(Body body, Done done, store::Executor executor);

    [[nodiscard]] store::WriterState state() const { return m_writer->state(); }
    [[nodiscard]] bool degraded() const { return state().health != store::WriterHealth::healthy; }
    [[nodiscard]] store::WriterStats stats() const { return m_writer->stats(); }
    [[nodiscard]] std::size_t reads_queued() const { return m_readers->queued(); }
    // change() and look() refused.
    [[nodiscard]] std::uint64_t refused() const noexcept { return m_refused.load(std::memory_order_relaxed); }

    // Commits what is queued, then ends the threads. What a failing disk does not take is abandoned (the log says it).
    void stop();

private:
    Disk(AccountMemory& accounts, RealmMemory& realms, RuleMemory& rules, Clock const& clock, cm::log::Log& log)
        : m_accounts(accounts), m_realms(realms), m_rules(rules), m_clock(clock), m_log(log)
    {
    }
    bool refuse(Done& done, store::Executor const& executor);

    AccountMemory& m_accounts;
    RealmMemory& m_realms;
    RuleMemory& m_rules;
    Clock const& m_clock;
    cm::log::Log& m_log;
    std::unique_ptr<store::Writer> m_writer;
    std::unique_ptr<store::ReadPool> m_readers; // goes before the writer
    std::atomic<store::Ticket> m_last_ticket{0};
    std::atomic<std::uint64_t> m_refused{0};
    std::atomic<bool> m_stopped{false};
};

} // namespace cm::login
