// SPDX-License-Identifier: MIT
// What the players write to the game masters (db/Tickets.h), as the relay asks for it (link/msg/StoreTicket.h), for the sessions that are open
// only. Each is in the base of its realm: a read sees every write answered before it; a write is done once for its key, and answered once it is
// on the disk. On the control thread of the store service.
#pragma once

#include "vault/db/News.h"
#include "vault/server/Bases.h"
#include "vault/server/Kept.h"

#include <cm/link/Connection.h>
#include <cm/link/Idempotent.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/log/Log.h>

#include <cstdint>
#include <functional>
#include <memory>

namespace cm::vault
{

class Tickets : public std::enable_shared_from_this<Tickets>
{
public:
    // `on_news`: before the answer of what made them.
    Tickets(Bases& bases, cm::log::Log& log, std::function<std::int64_t()> now, std::function<void(News const&)> on_news)
        : m_bases(bases), m_log(log), m_now(std::move(now)), m_on_news(std::move(on_news))
    {
    }

    void listen_to(link::Connection& relay, Kept::Who const& who);
    void stop() noexcept { m_stopped = true; }

private:
    template <class T>
    using Work = cm::expected<link::msg::TicketDone, store::Error> (*)(
        store::Database&, News&, std::int64_t realm, std::int64_t account, T const&, std::int64_t now);
    template <class T>
    [[nodiscard]] std::optional<KeptOwner> owner_of(Kept::Who const& who, T const& asked, link::Responder<T> const& answer) const;
    template <class T>
    void serve_once(link::Connection& relay, Kept::Who const& who, link::KeyedResults<T>& answers, Work<T> work);

    Bases& m_bases;
    cm::log::Log& m_log;
    std::function<std::int64_t()> m_now;
    std::function<void(News const&)> m_on_news;
    link::KeyedResults<link::msg::TicketCreate> m_created;
    link::KeyedResults<link::msg::TicketEdit> m_edited;
    bool m_stopped = false;
};

} // namespace cm::vault
