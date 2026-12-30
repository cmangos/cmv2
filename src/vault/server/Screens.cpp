// SPDX-License-Identifier: MIT
#include "vault/server/Screens.h"

#include "vault/server/Kept.h"
#include "vault/server/Tickets.h"

#include <algorithm>
#include <format>
#include <optional>

namespace cm::vault
{

namespace msg = link::msg;

struct Screens::Impl : std::enable_shared_from_this<Impl>
{
    Impl(Bases& given_bases, cm::log::Log& given_log, Handlers given) : bases(given_bases), log(given_log), handlers(std::move(given)) {}

    Bases& bases;
    cm::log::Log& log;
    Handlers handlers;
    std::shared_ptr<link::Connection> relay;
    std::map<std::uint64_t, KeptOwner> sessions;
    std::shared_ptr<Kept> kept = std::make_shared<Kept>(bases, log);
    std::shared_ptr<Tickets> tickets = std::make_shared<Tickets>(bases, log, handlers.now, handlers.on_news);
    std::uint64_t version = 0;
    bool stopped = false;

    // Theirs, and the realm's data are here.
    template <class T>
    bool may_ask(T const& asked, link::Responder<T> const& answer)
    {
        if (stopped)
            return answer.fail(link::Errc::unavailable, "the store stops"), false;
        auto const known = sessions.find(asked.session);
        if (known == sessions.end() || known->second.account != asked.account)
            return answer.fail(link::Errc::refused, "not the account of an open session"), false;
        if (!bases.knows(asked.realm))
            return answer.fail(link::Errc::unavailable, "no such realm here"), false;
        known->second.realm = asked.realm;
        return true;
    }

    template <class T>
    void refuse(link::Responder<T> const& answer, store::Error const& error) const
    {
        log.debug("the character screen: {}", store::describe(error));
        answer.fail(link::Errc::unavailable, "the database cannot do it now");
    }

    // A change, and how many characters the account has after it, in one: the login service hears them in the order of the changes.
    template <class T, class Work>
    void change(T const& asked, link::Responder<T> const& answer, Work work)
    {
        struct Result
        {
            typename T::Reply reply;
            std::int64_t count = 0;
            News news;
        };
        auto const result = std::make_shared<Result>();
        bases.change(asked.realm,
            [result, asked, work = std::move(work)](store::Database& on) -> Bases::Status {
                result->news = {};
                auto done = work(on, result->news, asked);
                if (!done)
                    return cm::unexpected(done.error());
                result->reply = std::move(*done);
                auto const counted = accounts_of(on, asked.realm, asked.account);
                if (!counted)
                    return cm::unexpected(counted.error());
                result->count = counted->empty() ? 0 : counted->front().second;
                return {};
            },
            [self = shared_from_this(), result, answer, realm = asked.realm, account = asked.account](Bases::Status const& status) {
                if (!status)
                    return self->refuse(answer, status.error());
                self->handlers.on_news(result->news);
                self->handlers.on_count(realm, account, result->count);
                (void)answer.reply(result->reply);
            });
    }

    void listen_to(link::Connection& from)
    {
        auto const weak = weak_from_this();
        auto const who = [weak](std::uint64_t session, std::uint32_t account) -> std::optional<KeptOwner> {
            auto const self = weak.lock();
            auto const known = self ? self->sessions.find(session) : decltype(sessions)::iterator{};
            if (!self || known == self->sessions.end() || known->second.account != account)
                return std::nullopt;
            return known->second;
        };
        kept->listen_to(from, who);
        tickets->listen_to(from, who);
        from.on<msg::CharacterList>([weak](msg::CharacterList const& asked, link::Responder<msg::CharacterList> const& answer) {
            auto const self = weak.lock();
            if (!self || !self->may_ask(asked, answer))
                return;
            auto const found = std::make_shared<msg::CharacterListReply>();
            self->bases.look(asked.realm,
                [found, asked](store::Database& on) -> Bases::Status {
                    auto all = screen_of(on, asked.realm, asked.account);
                    if (!all)
                        return cm::unexpected(all.error());
                    found->characters = std::move(*all);
                    return {};
                },
                [self, found, answer](Bases::Status const& status) {
                    if (!status)
                        return self->refuse(answer, status.error());
                    (void)answer.reply(*found);
                });
        });
        from.on<msg::CharacterCreate>([weak](msg::CharacterCreate const& asked, link::Responder<msg::CharacterCreate> const& answer) {
            if (auto const self = weak.lock(); self && self->may_ask(asked, answer))
                self->change(asked, answer, [rules = self->handlers.rules(), now = self->handlers.now()](store::Database& on, News&, msg::CharacterCreate const& one) {
                    return create_at_screen(on, one, rules, now);
                });
        });
        from.on<msg::CharacterDelete>([weak](msg::CharacterDelete const& asked, link::Responder<msg::CharacterDelete> const& answer) {
            if (auto const self = weak.lock(); self && self->may_ask(asked, answer))
                self->change(asked, answer, [now = self->handlers.now()](store::Database& on, News& news, msg::CharacterDelete const& one) {
                    return delete_at_screen(on, news, one, now);
                });
        });
        from.on<msg::CharacterRename>([weak](msg::CharacterRename const& asked, link::Responder<msg::CharacterRename> const& answer) {
            if (auto const self = weak.lock(); self && self->may_ask(asked, answer))
                self->change(asked, answer, [naming = self->handlers.rules().naming](store::Database& on, News& news, msg::CharacterRename const& one) {
                    return rename_at_screen(on, news, one, naming);
                });
        });
    }
};

Screens::Screens(Bases& bases, cm::log::Log& log, Handlers handlers) : m_impl(std::make_shared<Impl>(bases, log, std::move(handlers))) {}

Screens::~Screens()
{
    stop();
}

msg::SessionTableApplied Screens::apply(msg::SessionTable const& table)
{
    auto& sessions = m_impl->sessions;
    // All of them again: which realm those that go on are on is not said there.
    auto const before = table.full ? std::exchange(sessions, {}) : decltype(m_impl->sessions){};
    for (auto const& one : table.closed)
        sessions.erase(one.session);
    for (auto const& one : table.opened)
    {
        auto const known = before.find(one.session);
        bool const goes_on = known != before.end() && known->second.account == one.account;
        sessions.insert_or_assign(one.session, KeptOwner{.account = one.account, .family = one.client_family, .realm = goes_on ? known->second.realm : 0});
    }
    m_impl->version = table.version;
    return {.version = table.version};
}

bool Screens::plays(std::uint32_t account) const noexcept
{
    return std::ranges::any_of(m_impl->sessions, [account](auto const& one) { return one.second.account == account; });
}

void Screens::accept(std::shared_ptr<link::Connection> connection)
{
    auto& relay = m_impl->relay;
    if (m_impl->stopped)
        return connection->close();
    if (relay)
        relay->close(); // it came again before the end of its old link was seen
    relay = std::move(connection);
    m_impl->log.info("the relay is connected ({})", relay->local() ? "same machine" : "network");
    m_impl->listen_to(*relay);
    relay->on_close([weak = std::weak_ptr{m_impl}, which = std::weak_ptr{relay}](link::Error const& error) {
        auto const self = weak.lock();
        if (!self || self->relay != which.lock())
            return;
        self->relay.reset();
        if (!self->stopped)
            self->log.info("the relay is gone: {}", error.message);
    });
}

void Screens::tell(News const& news)
{
    for (auto const& one : news.tickets)
        if (m_impl->relay && !m_impl->stopped)
            (void)m_impl->relay->notify(one); // lost, its player hears of it the next time that it asks
}

bool Screens::connected() const noexcept
{
    return m_impl->relay != nullptr;
}

std::size_t Screens::sessions() const noexcept
{
    return m_impl->sessions.size();
}

void Screens::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    m_impl->kept->stop();
    m_impl->tickets->stop();
    if (m_impl->relay)
        m_impl->relay->goodbye(link::GoodbyeReason::shutdown, "the store stops");
}

} // namespace cm::vault
