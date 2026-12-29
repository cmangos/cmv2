// SPDX-License-Identifier: MIT
#include "login/server/Trash.h"

#include "login/db/Image.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace cm::login
{

namespace
{
constexpr std::string_view no_store = "the store service, which keeps the characters, does not answer";
} // namespace

Trash::Trash(Disk& disk, store::Executor here, cm::log::Log& log, TrashTimes times, Handlers handlers)
    : m_disk(disk), m_here(std::move(here)), m_log(log), m_times(times), m_handlers(std::move(handlers))
{
}

std::string Trash::why_still_there(std::int64_t account) const
{
    std::lock_guard const lock{m_mutex};
    auto const at = m_why.find(account);
    return at == m_why.end() ? std::string{} : at->second;
}

void Trash::soon()
{
    m_next = {};
    m_asked = m_under_way;
    look();
}

void Trash::look()
{
    if (m_stopped || m_under_way || Clock::now() < m_next)
        return;
    m_under_way = true;
    m_failed = false;
    m_asked = false;
    auto const before = m_handlers.now() - m_handlers.days() * db::seconds_a_day;
    auto const all = std::make_shared<std::vector<db::Leaving>>();
    m_disk.look(
        [all, before](store::Database& on) -> Disk::Status {
            auto read = db::leaving(on, before);
            if (!read)
                return cm::unexpected(read.error());
            *all = std::move(*read);
            return {};
        },
        [this, all, before](Disk::Status const& status) {
            if (m_stopped)
                return;
            if (!status) // the disk: its log says it
            {
                m_failed = true;
                return end();
            }
            if (std::ranges::all_of(*all, &db::Leaving::marked))
                return found(std::move(*all));
            // Marked first: from then on nobody gives them back.
            m_disk.change([before](store::Database& on) -> Disk::Status { return db::mark_old_ones(on, before).transform([](std::int64_t) {}); },
                [this, all](Disk::Status const& marked) {
                    if (m_stopped)
                        return;
                    if (!marked)
                    {
                        m_failed = true;
                        return end();
                    }
                    auto const fresh = std::ranges::count(*all, false, &db::Leaving::marked);
                    m_log.info("{} accounts were in the trash for {} days: they are erased for good", fresh, m_handlers.days());
                    m_under_way = false; // what is marked now is read again, and not guessed
                    m_next = {};
                    look();
                },
                m_here);
        },
        m_here);
}

void Trash::found(std::vector<db::Leaving> leaving)
{
    m_leaving = std::move(leaving);
    m_at = 0;
    if (!m_leaving.empty() && !m_handlers.store_is_there())
    {
        if (!std::exchange(m_said_no_store, true))
            m_log.warning("{} accounts wait to be erased: {}", m_leaving.size(), no_store);
        std::lock_guard const lock{m_mutex};
        for (auto const& one : m_leaving)
            m_why.insert_or_assign(one.id, std::string{no_store});
        m_leaving.clear();
        m_failed = true;
    }
    next();
}

void Trash::next()
{
    if (m_stopped)
        return;
    if (m_at == m_leaving.size())
        return end();
    auto const account = m_leaving[m_at++];
    auto const id = static_cast<std::uint32_t>(account.id);
    if (m_handlers.plays(id)) // it is being sent away: it could still make a character
        return not_yet(account, "its player is still connected");
    m_handlers.erase_characters(id, [this, account](Erased const& erased) {
        if (m_stopped)
            return;
        if (!erased)
            return not_yet(account, erased.error());
        m_said_no_store = false;
        remove(account, *erased);
    });
}

void Trash::remove(db::Leaving const& account, std::uint32_t characters)
{
    auto const erased = std::make_shared<bool>(false);
    m_disk.change(
        [id = account.id, erased](store::Database& on) -> Disk::Status {
            auto const gone = db::erase_account(on, id);
            if (!gone)
                return cm::unexpected(gone.error());
            *erased = *gone;
            db::note_account(static_cast<std::uint32_t>(id));
            return {};
        },
        [this, account, characters, erased](Disk::Status const& status) {
            if (m_stopped)
                return;
            if (!status)
                return not_yet(account, store::describe(status.error()));
            if (*erased)
                m_log.info("account {} is erased for good, with {} characters", account.name, characters);
            {
                std::lock_guard const lock{m_mutex};
                m_why.erase(account.id);
            }
            next();
        },
        m_here);
}

void Trash::not_yet(db::Leaving const& account, std::string const& why)
{
    m_failed = true;
    bool is_new = false;
    {
        std::lock_guard const lock{m_mutex};
        auto& known = m_why[account.id];
        is_new = known != why;
        known = why;
    }
    if (is_new)
        m_log.warning("account {} is not erased yet, tried again every {} s: {}", account.name,
            std::chrono::duration_cast<std::chrono::seconds>(m_times.again).count(), why);
    next();
}

void Trash::end()
{
    m_under_way = false;
    m_leaving.clear();
    m_next = m_asked ? Clock::time_point{} : Clock::now() + (m_failed ? m_times.again : m_times.look);
}

} // namespace cm::login
