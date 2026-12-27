// SPDX-License-Identifier: MIT
// The planned stop: the drain.
//
//   service S, about to stop or upgrade              each peer P of S
//   drain_peers(peers, 30 s) ── Goodbye{drain} ────► answer_drains(): sends nothing new; its outboxes towards S
//     (no new sessions, no new leases:                empty themselves (writes acked, commands acked), 30 s at most
//      connection->draining() is true)
//                        ◄──────── Goodbye{drain} ─── "drained" (or "drain timed out")
//   every peer answered, or 30 s ──► Goodbye{restart} to each, then stop
//
// The answer reuses Goodbye{drain}: a side that receives a drain after it sent its own reads it as "drained". The
// link stays open throughout; only `restart` closes it.
//
//     // P, on each link to S (on its strand, in the connect handler):
//     answer_drains(connection, {drain_source(outbox), drain_source(commands)});
//     // S, when told to stop:
//     drain_peers(io.get_executor(), links, 30s, [&](std::size_t not_drained) {
//         for (auto const& link : links) link->goodbye(GoodbyeReason::restart);
//         stop();
//     });
#pragma once

#include <cm/link/Connection.h>

#include <boost/asio/any_io_executor.hpp>

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace cm::link
{

// Something that can be waited on until it is empty: it calls `on_empty` once, from any thread, when nothing of it is
// pending (at once if nothing is).
using DrainSource = std::function<void(std::function<void()> on_empty)>;

// A source from anything with when_empty(handler): DurableOutbox, CommandSender.
template <class T>
DrainSource drain_source(const std::shared_ptr<T>& source)
{
    return [source](std::function<void()> on_empty) { source->when_empty(std::move(on_empty)); };
}

// Calls `done(true)` once every source is empty, or `done(false)` after `timeout`; once, on a strand of `executor`.
void wait_drained(const boost::asio::any_io_executor& executor, std::vector<DrainSource> sources,
                  std::chrono::milliseconds timeout, std::function<void(bool drained)> done);

// The peer's side: sets connection->on_drain (call it where handlers are registered). When the other side announces
// a drain, waits for `sources` (at most `timeout`), then answers Goodbye{drain}; `done`, if given, learns whether
// everything was acked in time. A drain received after we sent ours is the answer to it: nothing is done.
void answer_drains(const std::shared_ptr<Connection>& connection, std::vector<DrainSource> sources,
                   std::chrono::milliseconds timeout = std::chrono::seconds{30},
                   std::function<void(bool drained)> done = {});

// The stopping side: sends Goodbye{drain} on every open link of `peers`, then calls `done` with the number of peers
// that neither answered (Goodbye{drain}) nor closed within `timeout`. Sending Goodbye{restart} is the caller's.
void drain_peers(const boost::asio::any_io_executor& executor, std::vector<std::shared_ptr<Connection>> peers,
                 std::chrono::milliseconds timeout, std::function<void(std::size_t not_drained)> done);

} // namespace cm::link
