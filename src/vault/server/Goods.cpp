// SPDX-License-Identifier: MIT
#include "vault/server/Goods.h"

#include "vault/db/Auctions.h"
#include "vault/db/Characters.h"
#include "vault/db/Ids.h"
#include "vault/db/Mail.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <limits>
#include <string>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

namespace
{

constexpr std::chrono::seconds ask_again{1};

link::Error not_now()
{
    return {link::Errc::unavailable, "the database of its realm does not answer now", ask_again};
}

// Whether an answer is the last word: otherwise the same request, asked again, is done.
template <class Reply>
bool is_final(Reply const&)
{
    return true;
}
bool is_final(msg::EconomyReply const& reply)
{
    return reply.result != msg::EconomyResult::unavailable;
}

} // namespace

Goods::Goods(cm::log::Log& log, Bases& bases, Holders const& holders, std::function<std::int64_t()> unix_now,
    std::chrono::milliseconds look_every, Tell tell)
    : m_log(log), m_bases(bases), m_holders(holders), m_unix_now(std::move(unix_now)), m_look_every(look_every), m_tell(std::move(tell))
{
}

template <class T>
void Goods::once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers, Work<T> work)
{
    connection->on<T>([this, still = std::weak_ptr{m_alive}, from, &answers, work = std::move(work)](
                          T const& wanted, link::Responder<T> const& responder) {
        if (still.expired() || answers.begin(from.process, wanted.key, responder) != link::KeyStart::run)
            return;
        auto const expansion = m_bases.expansion(from.realm);
        if (!expansion)
            return answers.finish(from.process, wanted.key, cm::unexpected(not_now()));
        auto const made = std::make_shared<Made<T>>();
        m_bases.change(
            from.realm,
            [made, work, wanted, map = MapOf{from.process, from.realm, *expansion}](store::Database& db) -> Bases::Status {
                auto done = work(db, map, wanted);
                if (!done)
                    return cm::unexpected(done.error());
                *made = std::move(*done);
                return {};
            },
            [this, made, &answers, from, key = wanted.key](Bases::Status const& status) {
                if (!status)
                    return answers.finish(from.process, key, cm::unexpected(not_now()));
                bool const last_word = is_final(made->reply);
                answers.finish(from.process, key, std::move(made->reply), last_word);
                for (auto const& told : made->told)
                    tell(from.realm, told);
            });
    });
}

template <class T>
void Goods::act_once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers)
{
    once<T>(connection, from, answers, [now = m_unix_now](store::Database& db, MapOf const& map, T const& wanted) {
        auto const at = now();
        auto done = [&] {
            if constexpr (requires { auction(db, map, wanted, at); })
                return auction(db, map, wanted, at);
            else
                return mail(db, map, wanted, at);
        }();
        return std::move(done).transform([](Acted&& acted) { return Made<T>{std::move(acted.reply), std::move(acted.told)}; });
    });
}

template <class T>
void Goods::read(std::shared_ptr<link::Connection> const& connection, MapOf const& from, Work<T> work)
{
    connection->on<T>([this, still = std::weak_ptr{m_alive}, from, work = std::move(work)](T const& wanted, link::Responder<T> const& responder) {
        if (still.expired())
            return;
        auto const made = std::make_shared<Made<T>>();
        m_bases.look(
            from.realm,
            [made, work, wanted, from](store::Database& db) -> Bases::Status {
                auto done = work(db, from, wanted);
                if (!done)
                    return cm::unexpected(done.error());
                *made = std::move(*done);
                return {};
            },
            [made, responder](Bases::Status const& status) {
                if (status)
                    (void)responder.reply(made->reply);
                else
                    responder.fail(link::Errc::unavailable, "it cannot be read now", ask_again);
            });
    });
}

void Goods::accept(std::shared_ptr<link::Connection> const& connection, ProcessId process, std::int64_t realm)
{
    m_realms[process] = realm;
    MapOf const from{.process = process, .realm = realm};
    once<msg::IdReserve>(connection, from, m_ids, [now = m_unix_now](store::Database& db, MapOf const& map, msg::IdReserve const& wanted) {
        return reserve_ids(db, map.process, wanted.kind, wanted.count, now()).transform([](msg::IdRange&& range) {
            return Made<msg::IdReserve>{range};
        });
    });
    act_once(connection, from, m_sent);
    act_once(connection, from, m_items_taken);
    act_once(connection, from, m_money_taken);
    act_once(connection, from, m_read);
    act_once(connection, from, m_returned);
    act_once(connection, from, m_deleted);
    act_once(connection, from, m_posted);
    act_once(connection, from, m_bids);
    act_once(connection, from, m_bought);
    act_once(connection, from, m_cancelled);
    read<msg::AuctionListOwner>(connection, from, [now = m_unix_now](store::Database& db, MapOf const& map, msg::AuctionListOwner const& wanted) {
        return auctions_of(db, map, wanted, now()).transform([](msg::AuctionListReply&& all) { return Made<msg::AuctionListOwner>{std::move(all)}; });
    });
    read<msg::AuctionListBidder>(connection, from, [now = m_unix_now](store::Database& db, MapOf const& map, msg::AuctionListBidder const& wanted) {
        return auctions_of(db, map, wanted, now()).transform([](msg::AuctionListReply&& all) { return Made<msg::AuctionListBidder>{std::move(all)}; });
    });
    read<msg::MailList>(connection, from, [now = m_unix_now](store::Database& db, MapOf const& map, msg::MailList const& wanted) {
        return mailbox(db, map, wanted, now()).transform([](msg::MailListReply&& box) { return Made<msg::MailList>{std::move(box)}; });
    });
    read<msg::MailPending>(connection, from, [now = m_unix_now](store::Database& db, MapOf const& map, msg::MailPending const& wanted) {
        return mail_pending(db, map, wanted, now()).transform([](msg::MailSummary&& all) { return Made<msg::MailPending>{std::move(all)}; });
    });
    read<msg::ItemText>(connection, from, [](store::Database& db, MapOf const& map, msg::ItemText const& wanted) {
        return item_text(db, map.realm, to_db(wanted.text)).transform([](msg::ItemTextReply&& text) { return Made<msg::ItemText>{std::move(text)}; });
    });
    read<msg::NameQuery>(connection, from, [](store::Database& db, MapOf const& map, msg::NameQuery const& wanted) {
        return names_of(db, map.realm, wanted.characters).transform([](msg::NameList&& names) { return Made<msg::NameQuery>{std::move(names)}; });
    });
}

void Goods::forget(ProcessId process)
{
    auto const known = m_realms.extract(process);
    if (known) // if it cannot be written now, a few rows stay that nobody reads
        m_bases.change(known.mapped(), [process](store::Database& db) { return forget_reserves(db, process); }, [](Bases::Status const&) {});
}

void Goods::tell(std::int64_t realm, Told const& told)
{
    auto const holder = m_holders.held_now(realm, told.character);
    if (!holder)
        return;
    auto const left = told.arrives_at - m_unix_now();
    msg::Notice notice;
    notice.character = told.character;
    notice.epoch = holder->epoch;
    notice.kind = left > 0 && told.kind == msg::NoticeKind::new_mail ? msg::NoticeKind::mail_pending : told.kind;
    notice.record = from_db(told.mail);
    notice.from = told.from;
    notice.amount = told.amount;
    notice.entry = told.entry;
    notice.delay = static_cast<std::uint32_t>(std::clamp<std::int64_t>(left, 0, std::numeric_limits<std::uint32_t>::max()));
    m_tell(holder->process, notice, [this, still = std::weak_ptr{m_alive}, realm, told](bool heard) {
        if (!heard && !still.expired()) // it is loading it, or it gave it back since
            m_not_heard.emplace_back(realm, told);
    });
}

void Goods::tick()
{
    for (auto const& [realm, told] : std::exchange(m_not_heard, {}))
        tell(realm, told);
    auto const now = Clock::now();
    if (now < m_look_at)
        return;
    m_look_at = now + m_look_every;
    for (auto const& one : m_bases.realms())
    {
        if (one.why_not)
            continue;
        struct Some
        {
            bool old_mail = false;
            bool auctions = false;
        };
        auto const some = std::make_shared<Some>();
        m_bases.look(
            one.realm,
            [some, realm = one.realm, at = m_unix_now()](store::Database& db) -> Bases::Status {
                auto const found = some_are_too_old(db, realm, at);
                if (!found)
                    return cm::unexpected(found.error());
                auto const over = some_auctions_are_over(db, realm, at);
                if (!over)
                    return cm::unexpected(over.error());
                *some = {*found, *over};
                return {};
            },
            [this, some, realm = one.realm](Bases::Status const& status) {
                if (status && some->old_mail)
                    clear_too_old({.realm = realm});
                if (status && some->auctions)
                    end_auctions({.realm = realm});
            });
    }
}

void Goods::clear_too_old(Pass pass)
{
    auto const done = std::make_shared<TooOld>();
    auto const realm = pass.realm;
    auto const after = pass.after; // `pass` goes to the second one
    m_bases.change(
        realm,
        [done, realm, after, at = m_unix_now()](store::Database& db) -> Bases::Status {
            auto cleared = vault::clear_too_old(db, realm, at, after);
            if (!cleared)
                return cm::unexpected(cleared.error());
            *done = std::move(*cleared);
            return {};
        },
        [this, done, pass = std::move(pass)](Bases::Status const& status) mutable {
            if (!status)
                return m_log.warning("the old mail of realm {} is not cleared, tried again later: {}", pass.realm, store::describe(status.error()));
            if (done->returned + done->gone != 0)
                m_log.info("old mail of realm {}: {} sent back, {} gone", pass.realm, done->returned, done->gone);
            for (auto const& told : done->told)
                tell(pass.realm, told);
            std::ranges::move(done->damaged, std::back_inserter(pass.damaged));
            if (!done->more)
                return say_damaged("letters that are too old", m_damaged_mails, pass);
            pass.after = done->last;
            clear_too_old(std::move(pass));
        });
}

void Goods::end_auctions(Pass pass)
{
    auto const done = std::make_shared<AuctionsOver>();
    auto const realm = pass.realm;
    auto const after = pass.after; // `pass` goes to the second one
    m_bases.change(
        realm,
        [done, realm, after, at = m_unix_now()](store::Database& db) -> Bases::Status {
            auto ended = vault::end_auctions(db, realm, at, after);
            if (!ended)
                return cm::unexpected(ended.error());
            *done = std::move(*ended);
            return {};
        },
        [this, done, pass = std::move(pass)](Bases::Status const& status) mutable {
            if (!status)
                return m_log.warning("the auctions of realm {} that are over do not end, tried again later: {}", pass.realm, store::describe(status.error()));
            if (done->sold + done->unsold != 0)
                m_log.info("auctions of realm {}: {} sold, {} not", pass.realm, done->sold, done->unsold);
            for (auto const& told : done->told)
                tell(pass.realm, told);
            std::ranges::move(done->damaged, std::back_inserter(pass.damaged));
            if (!done->more)
                return say_damaged("auctions that are over", m_damaged_auctions, pass);
            pass.after = done->last;
            end_auctions(std::move(pass));
        });
}

void Goods::say_damaged(std::string_view what, std::map<std::int64_t, std::set<std::int64_t>>& known, Pass const& pass)
{
    constexpr std::size_t named = 5;
    auto& before = known[pass.realm];
    std::set<std::int64_t> now;
    std::string list;
    std::size_t fresh = 0;
    for (auto const& one : pass.damaged)
    {
        now.insert(one.id);
        if (before.contains(one.id))
            continue;
        if (++fresh <= named)
            list += std::format("{}{} ({})", fresh == 1 ? "" : ", ", one.id, one.why);
    }
    before = std::move(now);
    if (fresh == 0)
        return;
    if (fresh > named)
        list += std::format(", and {} more", fresh - named);
    m_log.error("realm {}: {} {} cannot be ended, something of them is missing in the database. They stay there as they are, the others go on: {}",
        pass.realm, fresh, what, list);
}

void Goods::stop()
{
    m_alive.reset();
}

} // namespace cm::vault
