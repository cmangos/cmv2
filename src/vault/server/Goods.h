// SPDX-License-Identifier: MIT
// What the maps ask about items, besides the saves of their characters: numbers for those they will make.
//
// Each is a request with a key: asked again, its answer lost, it is given the same answer and nothing is done twice. The answers are
// kept in memory only: a store that starts again is a new era, where the maps drop their characters and ask nothing of the last one.
//
// On the control thread of the store service. Nobody waits for the disk: an answer leaves once what it says is on it.
#pragma once

#include "vault/server/Holders.h"

#include <cm/link/Connection.h>
#include <cm/link/Idempotent.h>
#include <cm/link/msg/StoreMap.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>

namespace cm::vault
{

class Goods
{
public:
    Goods(Bases& bases, std::function<std::int64_t()> unix_now);
    Goods(Goods const&) = delete;
    Goods& operator=(Goods const&) = delete;
    ~Goods() = default;

    // A map of this realm. From the handler that accepts it.
    void accept(std::shared_ptr<link::Connection> const& connection, ProcessId process, std::int64_t realm);
    // It is gone, and holds nothing any more.
    void forget(ProcessId process);

private:
    // Done once for its key, on the writer's thread; `work` gives the answer.
    template <class T>
    void once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers,
        std::function<cm::expected<typename T::Reply, store::Error>(store::Database&, MapOf const&, T const&)> work);

    Bases& m_bases;
    std::function<std::int64_t()> m_unix_now;
    std::map<ProcessId, std::int64_t> m_realms; // of each map
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true); // what comes afterwards is dropped
    link::KeyedResults<link::msg::IdReserve> m_ids;
};

} // namespace cm::vault
