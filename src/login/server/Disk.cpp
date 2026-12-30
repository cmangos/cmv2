// SPDX-License-Identifier: MIT
#include "login/server/Disk.h"

#include <format>
#include <optional>
#include <string_view>
#include <utility>

namespace cm::login
{

void warn_of_realms(cm::log::Log& log, std::vector<RealmEntry> const& realms)
{
    for (auto const& realm : realms)
    {
        auto const problem = realm_problem(realm);
        if (!problem)
            continue;
        std::string_view why;
        switch (*problem)
        {
            case RealmProblem::name_too_long: why = "its name is too long"; break;
            case RealmProblem::address_too_long: why = "its address is too long (31 characters at most, the port included)"; break;
            case RealmProblem::nul_character: why = "its name or its address holds a zero byte"; break;
        }
        log.warning("realm {} is shown to nobody: {}", realm.id, why);
    }
}

cm::expected<std::unique_ptr<Disk>, store::Error> Disk::open(store::Place const& place, AccountMemory& accounts,
    RealmMemory& realms, RuleMemory& rules, Clock const& clock, cm::log::Log& log, DiskOptions options)
{
    std::unique_ptr<Disk> disk{new Disk(accounts, realms, rules, clock, log)};
    options.writer.on_state = [&log, given = std::move(options.writer.on_state)](store::WriterState const& state) {
        if (state.health == store::WriterHealth::degraded)
            log.error("the database takes nothing now ({}: {}): logins go on from memory, their writes wait, the administration is refused",
                store::to_string(state.reason), state.detail);
        else if (state.health == store::WriterHealth::healthy)
            log.warning("the database can be written again");
        if (given)
            given(state);
    };
    auto writer = store::Writer::open(place, std::move(options.writer));
    if (!writer)
        return cm::unexpected(std::move(writer).error());
    disk->m_writer = std::move(*writer);
    auto readers = store::ReadPool::open(place, {.readers = options.readers}, disk->m_writer.get());
    if (!readers)
        return cm::unexpected(std::move(readers).error());
    disk->m_readers = std::move(*readers);
    return disk;
}

Disk::~Disk()
{
    stop();
}

store::Ticket Disk::post(store::Job job)
{
    auto const ticket = m_writer->post(std::move(job));
    auto last = m_last_ticket.load(std::memory_order_relaxed);
    while (last < ticket && !m_last_ticket.compare_exchange_weak(last, ticket, std::memory_order_acq_rel))
    {
    }
    return ticket;
}

// Refuses when nothing can be written now.
bool Disk::refuse(Done& done, store::Executor const& executor)
{
    auto const now = state();
    if (now.health == store::WriterHealth::healthy)
        return false;
    m_refused.fetch_add(1, std::memory_order_relaxed);
    executor([done = std::move(done), why = std::format("the database cannot be written now ({}{}{})", store::to_string(now.reason),
                                          now.detail.empty() ? "" : ": ", now.detail)]() mutable {
        done(cm::unexpected(store::Error{store::ErrorKind::busy, 0, std::move(why)}));
    });
    return true;
}

void Disk::change(Body body, Done done, store::Executor executor)
{
    if (refuse(done, executor))
        return;
    auto const changes = std::make_shared<std::optional<db::ImageChanges>>();
    store::Job job;
    job.urgent = true; // somebody waits for it
    job.body = [this, body = std::move(body), changes](store::Database& db) -> Status {
        changes->reset(); // an earlier run's, undone with its batch
        db::begin_tracking();
        auto const ran = body(db);
        auto touched = db::end_tracking(db, m_clock.unix_now());
        if (!ran)
            return ran;
        if (!touched)
            return cm::unexpected(touched.error());
        changes->emplace(std::move(*touched));
        return {};
    };
    // On the writer's completion thread, in the order of the commits: memory follows the database in the same order.
    job.done = [this, changes, done = std::move(done), executor = std::move(executor)](store::JobResult result) mutable {
        if (result.status && *changes)
        {
            m_accounts.apply(**changes);
            if ((*changes)->realms)
            {
                warn_of_realms(m_log, (*changes)->realms->realms);
                m_realms.set((*changes)->realms->realms);
            }
            if ((*changes)->rules)
                m_rules.set(*(*changes)->rules);
        }
        executor([done = std::move(done), status = std::move(result.status)]() mutable { done(std::move(status)); });
    };
    post(std::move(job));
}

void Disk::look(Body body, Done done, store::Executor executor)
{
    if (refuse(done, executor)) // it would wait for writes that do not come
        return;
    m_readers->read([body = std::move(body)](store::Database& db) { return body(db); },
        [done = std::move(done)](Status status) { done(std::move(status)); }, std::move(executor),
        m_last_ticket.load(std::memory_order_acquire));
}

void Disk::glance(Body body, Done done, store::Executor executor)
{
    m_readers->read([body = std::move(body)](store::Database& db) { return body(db); },
        [done = std::move(done)](Status status) { done(std::move(status)); }, std::move(executor));
}

void Disk::stop()
{
    if (m_stopped.exchange(true))
        return;
    if (m_writer)
    {
        m_writer->stop();
        if (auto const lost = m_writer->stats().abandoned_jobs; lost > 0)
            m_log.error("{} writes lost: the database took nothing until the end", lost);
    }
    if (m_readers)
        m_readers->stop();
}

} // namespace cm::login
