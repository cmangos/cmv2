// SPDX-License-Identifier: MIT
#include "vault/server/Tickets.h"

#include "vault/db/Tickets.h"

#include <chrono>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

namespace
{

constexpr std::chrono::milliseconds ask_again{200};

} // namespace

template <class T>
std::optional<KeptOwner> Tickets::owner_of(Kept::Who const& who, T const& asked, link::Responder<T> const& answer) const
{
    if (m_stopped)
        return answer.fail(link::Errc::unavailable, "the store stops"), std::nullopt;
    auto owner = who(asked.session, asked.account);
    if (!owner)
        return answer.fail(link::Errc::refused, "not the account of an open session"), std::nullopt;
    if (owner->realm == 0)
        return answer.fail(link::Errc::unavailable, "the realm of this session is not known yet", ask_again), std::nullopt;
    return owner;
}

template <class T>
void Tickets::serve_once(link::Connection& relay, Kept::Who const& who, link::KeyedResults<T>& answers, Work<T> work)
{
    relay.on<T>([weak = weak_from_this(), who, &answers, work, sender = relay.peer().id](T const& asked, link::Responder<T> const& answer) {
        auto const self = weak.lock();
        if (!self)
            return answer.fail(link::Errc::unavailable, "the store stops");
        auto const owner = self->owner_of(who, asked, answer);
        if (!owner || answers.begin(sender, asked.key, answer) != link::KeyStart::run)
            return;
        auto const news = std::make_shared<News>();
        auto const done = std::make_shared<msg::TicketDone>();
        self->m_bases.change(
            owner->realm,
            [news, done, work, asked, owner = *owner, now = self->m_now()](store::Database& on) -> Bases::Status {
                *news = {};
                auto made = work(on, *news, owner.realm, owner.account, asked, now);
                if (!made)
                    return cm::unexpected(made.error());
                *done = *made;
                return {};
            },
            [self, news, done, &answers, sender, key = asked.key](Bases::Status const& status) {
                if (!status)
                {
                    self->m_log.debug("a ticket: {}", store::describe(status.error()));
                    return answers.finish(sender, key, cm::unexpected(link::Error{link::Errc::unavailable, "the database cannot do it now", ask_again}));
                }
                self->m_on_news(*news);
                answers.finish(sender, key, *done);
            });
    });
}

void Tickets::listen_to(link::Connection& relay, Kept::Who const& who)
{
    serve_once<msg::TicketCreate>(relay, who, m_created, open_ticket);
    serve_once<msg::TicketEdit>(relay, who, m_edited, edit_ticket);
    relay.on<msg::TicketQuery>([weak = weak_from_this(), who](msg::TicketQuery const& asked, link::Responder<msg::TicketQuery> const& answer) {
        auto const self = weak.lock();
        if (!self)
            return answer.fail(link::Errc::unavailable, "the store stops");
        auto const owner = self->owner_of(who, asked, answer);
        if (!owner)
            return;
        auto const found = std::make_shared<msg::TicketFound>();
        self->m_bases.look(
            owner->realm,
            [found, owner = *owner, character = asked.character, now = self->m_now()](store::Database& on) -> Bases::Status {
                auto its = own_ticket(on, owner.realm, owner.account, character, now);
                if (!its)
                    return cm::unexpected(its.error());
                *found = std::move(*its);
                return {};
            },
            [self, found, answer](Bases::Status const& status) {
                if (status)
                    return (void)answer.reply(*found);
                self->m_log.debug("a ticket: {}", store::describe(status.error()));
                answer.fail(link::Errc::unavailable, "the database cannot do it now", ask_again);
            });
    });
}

} // namespace cm::vault
