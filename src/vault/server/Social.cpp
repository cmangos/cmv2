// SPDX-License-Identifier: MIT
#include "vault/server/Social.h"

#include "vault/db/Calendar.h"
#include "vault/db/Contacts.h"
#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"
#include "vault/db/Mirrors.h"

#include <cm/link/Idempotent.h>

#include <chrono>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

namespace
{

constexpr std::chrono::milliseconds ask_again{1000};

} // namespace

struct Social::Impl : std::enable_shared_from_this<Impl>
{
    // What a change gives: its answer, and what it changed. Not local to serve_once: Visual Studio does not find T there.
    template <class Reply>
    struct Made
    {
        Reply reply;
        News news;
    };

    Impl(Bases& given_bases, cm::log::Log& given_log, std::function<std::int64_t()> now)
        : bases(given_bases), log(given_log), unix_now(std::move(now))
    {
    }

    Bases& bases;
    cm::log::Log& log;
    std::function<std::int64_t()> unix_now;
    std::shared_ptr<link::Connection> social;
    bool stopped = false;
    link::KeyedResults<msg::GroupEdit> group_edits;
    link::KeyedResults<msg::GuildEdit> guild_edits;

    // `otherwise`: what is answered when the database cannot do it now.
    template <class T>
    void serve(link::Connection& from, cm::expected<typename T::Reply, store::Error> (*work)(store::Database&, T const&),
        std::optional<typename T::Reply> const& otherwise = {})
    {
        from.on<T>([weak = weak_from_this(), work, otherwise](T const& asked, link::Responder<T> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return answer.fail(link::Errc::unavailable, "the store stops");
            if (!self->bases.knows(asked.realm))
                return answer.fail(link::Errc::unavailable, "no such realm here", ask_again);
            auto const reply = std::make_shared<typename T::Reply>();
            self->bases.change(
                asked.realm,
                [reply, work, asked](store::Database& on) -> Bases::Status {
                    auto done = work(on, asked);
                    if (!done)
                        return cm::unexpected(done.error());
                    *reply = std::move(*done);
                    return {};
                },
                [self, reply, answer, otherwise](Bases::Status const& status) {
                    if (status)
                        return (void)answer.reply(*reply);
                    self->log.debug("the social service: {}", store::describe(status.error()));
                    if (otherwise)
                        return (void)answer.reply(*otherwise);
                    answer.fail(link::Errc::unavailable, "the database of its realm does not answer now", ask_again);
                });
        });
    }

    // A change, once for its key. What it changed is told before it is answered.
    template <class T>
    void serve_once(link::Connection& from, link::KeyedResults<T>& answers,
        std::function<cm::expected<typename T::Reply, store::Error>(store::Database&, News&, T const&)> work)
    {
        from.on<T>([weak = weak_from_this(), &answers, work = std::move(work), sender = from.peer().id](T const& asked, link::Responder<T> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return answer.fail(link::Errc::unavailable, "the store stops");
            if (!self->bases.knows(asked.realm))
                return answer.fail(link::Errc::unavailable, "no such realm here", ask_again);
            if (answers.begin(sender, asked.key, answer) != link::KeyStart::run)
                return;
            auto const made = std::make_shared<Made<typename T::Reply>>();
            self->bases.change(
                asked.realm,
                [made, work, asked](store::Database& on) -> Bases::Status {
                    made->news = {};
                    auto done = work(on, made->news, asked);
                    if (!done)
                        return cm::unexpected(done.error());
                    made->reply = std::move(*done);
                    return {};
                },
                [self, made, &answers, sender, key = asked.key](Bases::Status const& status) {
                    if (!status)
                    {
                        self->log.debug("the social service: {}", store::describe(status.error()));
                        return answers.finish(sender, key, cm::unexpected(link::Error{link::Errc::unavailable, "the database of its realm does not answer now", ask_again}));
                    }
                    self->tell_all(made->news);
                    bool const last_word = made->reply.result != decltype(made->reply.result)::unavailable;
                    answers.finish(sender, key, std::move(made->reply), last_word);
                });
        });
    }

    void tell_all(News const& news) const
    {
        if (social && !stopped)
            (void)(tell(news.contacts) && tell(news.groups) && tell(news.guilds) && tell(news.tickets));
    }

    template <class T>
    [[nodiscard]] bool tell(std::vector<T> const& all) const
    {
        for (auto const& one : all)
            if (auto const sent = social->notify(one); !sent)
            {
                log.warning("the social service was not told what changed: {}; its link starts again", sent.error().message);
                social->close();
                return false;
            }
        return true;
    }
};

Social::Social(Bases& bases, cm::log::Log& log, std::function<std::int64_t()> unix_now)
    : m_impl(std::make_shared<Impl>(bases, log, std::move(unix_now)))
{
}

Social::~Social()
{
    stop();
}

void Social::accept(std::shared_ptr<link::Connection> connection)
{
    auto& social = m_impl->social;
    if (m_impl->stopped)
        return connection->close();
    if (social)
        social->close(); // it came again before the end of its old link was seen
    social = std::move(connection);
    m_impl->log.info("the social service is connected ({})", social->local() ? "same machine" : "network");
    m_impl->serve<msg::ContactsLoad>(*social, contacts_of);
    m_impl->serve<msg::ContactWrite>(*social, write_contact, msg::ContactWritten{.status = msg::ContactWriteStatus::unavailable, .contact = {}});
    m_impl->serve<msg::MirrorLoad>(*social, mirrors_of);
    m_impl->serve<msg::GuildLogQuery>(*social, guild_log);
    m_impl->serve<msg::CalendarAsk>(*social, ask_calendar);
    m_impl->serve_once<msg::GroupEdit>(*social, m_impl->group_edits, edit_group);
    m_impl->serve_once<msg::GuildEdit>(*social, m_impl->guild_edits,
        [now = m_impl->unix_now](store::Database& on, News& news, msg::GuildEdit const& asked) { return edit_guild(on, news, asked, now()); });
    social->on_close([weak = std::weak_ptr{m_impl}, which = std::weak_ptr{social}](link::Error const& error) {
        auto const self = weak.lock();
        if (!self || self->social != which.lock())
            return;
        self->social.reset();
        if (!self->stopped)
            self->log.info("the social service is gone: {}", error.message);
    });
}

bool Social::connected() const noexcept
{
    return m_impl->social != nullptr;
}

void Social::tell(News const& news)
{
    m_impl->tell_all(news);
}

void Social::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    if (m_impl->social)
        m_impl->social->goodbye(link::GoodbyeReason::shutdown, "the store stops");
}

} // namespace cm::vault
