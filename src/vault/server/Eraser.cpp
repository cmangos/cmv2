// SPDX-License-Identifier: MIT
#include "vault/server/Eraser.h"

#include "vault/db/ClientData.h"

#include <cm/link/Limits.h>
#include <cm/link/Text.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace cm::vault
{

namespace
{

constexpr std::int64_t seconds_a_day = 86'400;

std::string why(Refusal const& refusal)
{
    return refusal.why == Refusal::Why::in_play ? "one of its characters is still in the world" : store::describe(refusal.error);
}

} // namespace

Eraser::Eraser(Bases& bases, cm::log::Log& log, std::chrono::milliseconds look_every, Handlers handlers)
    : m_bases(bases), m_log(log), m_look_every(look_every), m_handlers(std::move(handlers))
{
}

void Eraser::stop()
{
    m_stopped = true;
}

// --- Of an account ---

void Eraser::account(std::uint32_t account, std::function<void(link::msg::AccountErased)> done)
{
    auto const later = [&done](std::string reason) { done({.done = false, .characters = 0, .why_not = std::move(reason)}); };
    if (m_stopped)
        return later("the store stops");
    if (m_accounts.contains(account))
        return later("it is under way");
    if (m_handlers.plays(account)) // it could still make one
        return later("its player is still connected");
    m_accounts.insert(account);
    auto const work = std::make_shared<Work>();
    work->account = account;
    work->realms = m_bases.realms();
    work->answer.done = true;
    work->done = std::move(done);
    m_handlers.send_away(account, [this, work](bool gone) {
        if (gone)
            return next(work);
        work->answer.done = false;
        work->answer.why_not = "one of its characters is still in the world";
        end(work);
    });
}

void Eraser::next(std::shared_ptr<Work> const& work)
{
    if (m_stopped)
    {
        work->answer = {.done = false, .characters = work->answer.characters, .why_not = "the store stops"};
        return end(work);
    }
    if (work->at == work->realms.size())
        return forget_client(work);
    struct Result
    {
        Echo echo;
        ErasedSome some;
        std::int64_t left = 0; // that can be played
        std::optional<Refusal> refused;
    };
    auto const realm = work->realms[work->at].realm;
    auto const result = std::make_shared<Result>();
    m_bases.change(
        realm,
        [result, realm, account = std::int64_t{work->account}, now = m_handlers.now()](store::Database& db) -> Bases::Status {
            *result = {};
            auto const done = erase_account(db, result->echo, realm, account, now);
            if (!done && done.error().why == Refusal::Why::database && done.error().error.kind != store::ErrorKind::constraint)
                return cm::unexpected(done.error().error);
            if (done)
                result->some = *done;
            else
                result->refused = done.error();
            auto const counted = accounts_of(db, realm, account);
            if (!counted)
                return cm::unexpected(counted.error());
            result->left = counted->empty() ? 0 : counted->front().second;
            return {};
        },
        [this, work, realm, result](Bases::Status const& status) {
            // The other realms are done all the same: this one is asked for again.
            auto const failed = [&](std::string const& reason) {
                work->answer.done = false;
                if (work->answer.why_not.empty())
                    work->answer.why_not = reason;
                ++work->at;
                next(work);
            };
            if (!status)
                return failed(status.error().kind == store::ErrorKind::busy ? status.error().message // it names the realm
                                                                            : std::format("realm {}: {}", realm, store::describe(status.error())));
            if (result->refused)
                return failed(std::format("realm {}: {}", realm, why(*result->refused)));
            work->answer.characters += static_cast<std::uint32_t>(result->some.characters);
            if (result->some.characters != 0)
            {
                m_handlers.on_echo(realm, result->echo);
                m_handlers.on_count(realm, work->account, result->left);
            }
            if (!result->some.more)
                ++work->at;
            next(work);
        });
}

void Eraser::forget_client(std::shared_ptr<Work> const& work)
{
    m_bases.change_common([account = std::int64_t{work->account}](store::Database& db) { return erase_client_data(db, account); },
        [this, work](Bases::Status const& status) {
            if (!status)
            {
                work->answer.done = false;
                if (work->answer.why_not.empty())
                    work->answer.why_not = store::describe(status.error());
            }
            end(work);
        });
}

void Eraser::end(std::shared_ptr<Work> const& work)
{
    m_accounts.erase(work->account);
    work->answer.why_not = link::sanitize_text(work->answer.why_not, link::limits::text);
    if (work->answer.characters != 0)
        m_log.info("account {}: {} characters are erased for good", work->account, work->answer.characters);
    work->done(work->answer);
}

// --- Deleted long ago ---

void Eraser::tick()
{
    auto const now = Clock::now();
    if (m_stopped || now < m_look_at)
        return;
    m_look_at = now + m_look_every;
    for (auto const& one : m_bases.realms())
        if (!one.why_not)
            look(one.realm);
}

void Eraser::look(std::int64_t realm)
{
    if (!m_realms.insert(realm).second)
        return;
    auto const pass = std::make_shared<Pass>();
    pass->realm = realm;
    pass->before = m_handlers.now() - m_handlers.days() * seconds_a_day;
    auto const count = std::make_shared<std::int64_t>(0);
    m_bases.look(
        realm,
        [pass, count](store::Database& db) -> Bases::Status {
            auto const found = deleted_before(db, pass->realm, pass->before);
            if (!found)
                return cm::unexpected(found.error());
            *count = *found;
            return {};
        },
        [this, pass, count](Bases::Status const& status) {
            auto const& known = m_damaged[pass->realm];
            if (!status || *count == 0 || m_stopped)
            {
                m_realms.erase(pass->realm);
                return;
            }
            if (*count > std::ssize(known))
                m_log.info("realm {}: {} characters were deleted more than {} days ago: they are erased for good, a few at a time", pass->realm,
                    *count - std::ssize(known), m_handlers.days());
            clear(pass);
        });
}

void Eraser::clear(std::shared_ptr<Pass> const& pass)
{
    struct Result
    {
        Echo echo;
        ErasedOld old;
    };
    auto const result = std::make_shared<Result>();
    m_bases.change(
        pass->realm,
        [result, pass, now = m_handlers.now()](store::Database& db) -> Bases::Status {
            result->echo = {};
            auto done = erase_deleted(db, result->echo, pass->realm, pass->before, now, pass->after);
            if (!done)
                return cm::unexpected(done.error());
            result->old = std::move(*done);
            return {};
        },
        [this, result, pass](Bases::Status const& status) {
            if (!status)
            {
                m_realms.erase(pass->realm);
                return m_log.warning("realm {}: the characters deleted long ago are not all erased, tried again later: {}", pass->realm,
                    store::describe(status.error()));
            }
            m_handlers.on_echo(pass->realm, result->echo);
            pass->characters += result->old.characters;
            pass->after = result->old.last;
            std::ranges::move(result->old.damaged, std::back_inserter(pass->damaged));
            if (result->old.more && !m_stopped)
                return clear(pass);
            m_realms.erase(pass->realm);
            if (pass->characters != 0)
                m_log.info("realm {}: {} characters are erased for good", pass->realm, pass->characters);
            auto& known = m_damaged[pass->realm];
            std::set<std::int64_t> now;
            for (auto const& one : pass->damaged)
            {
                now.insert(one.id);
                if (!known.contains(one.id))
                    m_log.error("realm {}: character {} cannot be erased, it stays as it is: {}", pass->realm, one.id, one.why);
            }
            known = std::move(now);
        });
}

} // namespace cm::vault
