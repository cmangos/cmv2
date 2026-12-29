// SPDX-License-Identifier: MIT
#include "vault/server/Goods.h"

#include "vault/db/Ids.h"

#include <chrono>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

namespace
{

link::Error not_now()
{
    return {link::Errc::unavailable, "the database of its realm does not answer now", std::chrono::milliseconds{1000}};
}

} // namespace

Goods::Goods(Bases& bases, std::function<std::int64_t()> unix_now) : m_bases(bases), m_unix_now(std::move(unix_now)) {}

template <class T>
void Goods::once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers,
    std::function<cm::expected<typename T::Reply, store::Error>(store::Database&, MapOf const&, T const&)> work)
{
    connection->on<T>([this, still = std::weak_ptr{m_alive}, from, &answers, work = std::move(work)](
                          T const& wanted, link::Responder<T> const& responder) {
        if (still.expired() || answers.begin(from.process, wanted.key, responder) != link::KeyStart::run)
            return;
        auto const expansion = m_bases.expansion(from.realm);
        if (!expansion)
            return answers.finish(from.process, wanted.key, cm::unexpected(not_now()));
        auto const reply = std::make_shared<typename T::Reply>();
        m_bases.change(
            from.realm,
            [reply, work, wanted, map = MapOf{from.process, from.realm, *expansion}](store::Database& db) -> Bases::Status {
                auto made = work(db, map, wanted);
                if (!made)
                    return cm::unexpected(made.error());
                *reply = std::move(*made);
                return {};
            },
            [reply, &answers, process = from.process, key = wanted.key](Bases::Status const& status) {
                if (!status)
                    return answers.finish(process, key, cm::unexpected(not_now()));
                answers.finish(process, key, std::move(*reply));
            });
    });
}

void Goods::accept(std::shared_ptr<link::Connection> const& connection, ProcessId process, std::int64_t realm)
{
    m_realms[process] = realm;
    MapOf const from{.process = process, .realm = realm};
    once<msg::IdReserve>(connection, from, m_ids, [now = m_unix_now](store::Database& db, MapOf const& map, msg::IdReserve const& wanted) {
        return reserve_ids(db, map.process, wanted.kind, wanted.count, now());
    });
}

void Goods::forget(ProcessId process)
{
    auto const known = m_realms.extract(process);
    if (known) // if it cannot be written now, a few rows stay that nobody reads
        m_bases.change(known.mapped(), [process](store::Database& db) { return forget_reserves(db, process); }, [](Bases::Status const&) {});
}

} // namespace cm::vault
