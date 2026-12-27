// SPDX-License-Identifier: MIT
#include <cm/link/Drain.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>

#include <algorithm>

namespace cm::link
{

namespace asio = boost::asio;
using std::chrono::milliseconds;

namespace
{

struct Waiter : std::enable_shared_from_this<Waiter>
{
    explicit Waiter(const asio::any_io_executor& executor) : strand(asio::make_strand(executor)), timer(strand) {}

    void finish(bool drained)
    {
        if (finished)
            return;
        finished = true;
        timer.cancel();
        auto handler = std::move(done);
        if (handler)
            handler(drained);
    }

    asio::strand<asio::any_io_executor> strand;
    asio::steady_timer timer;
    std::size_t remaining = 0;
    bool finished = false;
    std::function<void(bool)> done;
};

struct PeerDrain : std::enable_shared_from_this<PeerDrain>
{
    explicit PeerDrain(const asio::any_io_executor& executor) : timer(asio::make_strand(executor)) {}

    [[nodiscard]] std::size_t not_drained() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(peers, [](const std::shared_ptr<Connection>& peer) {
            return peer->is_open() && !peer->peer_draining();
        }));
    }

    void poll()
    {
        auto const left = not_drained();
        if (left == 0 || std::chrono::steady_clock::now() >= deadline)
        {
            auto handler = std::move(done);
            if (handler)
                handler(left);
            return;
        }
        timer.expires_after(milliseconds{10});
        timer.async_wait([self = shared_from_this()](const boost::system::error_code& error) {
            if (!error)
                self->poll();
        });
    }

    asio::steady_timer timer;
    std::vector<std::shared_ptr<Connection>> peers;
    std::chrono::steady_clock::time_point deadline;
    std::function<void(std::size_t)> done;
};

} // namespace

void wait_drained(const asio::any_io_executor& executor, std::vector<DrainSource> sources, milliseconds timeout,
                  std::function<void(bool drained)> done)
{
    auto waiter = std::make_shared<Waiter>(executor);
    waiter->done = std::move(done);
    waiter->remaining = sources.size();
    asio::post(waiter->strand, [waiter, timeout, sources = std::move(sources)] {
        if (waiter->remaining == 0)
            return waiter->finish(true);
        waiter->timer.expires_after(timeout);
        waiter->timer.async_wait([waiter](const boost::system::error_code& error) {
            if (!error)
                waiter->finish(false);
        });
        for (auto const& source : sources)
            source([waiter] {
                asio::post(waiter->strand, [waiter] {
                    if (waiter->remaining == 0)
                        return;
                    --waiter->remaining;
                    if (waiter->remaining == 0)
                        waiter->finish(true);
                });
            });
    });
}

void answer_drains(const std::shared_ptr<Connection>& connection, std::vector<DrainSource> sources,
                   milliseconds timeout, std::function<void(bool drained)> done)
{
    std::weak_ptr<Connection> weak = connection;
    connection->on_drain([weak, sources = std::move(sources), timeout, done = std::move(done)](const std::string&) {
        auto link = weak.lock();
        if (!link || link->draining())
            return; // the answer to our own drain
        wait_drained(link->get_executor(), sources, timeout, [weak, done](bool drained) {
            if (auto open = weak.lock())
                open->goodbye(GoodbyeReason::drain, drained ? "drained" : "drain timed out");
            if (done)
                done(drained);
        });
    });
}

// NOLINTNEXTLINE(performance-unnecessary-value-param): the links are held until the end
void drain_peers(const asio::any_io_executor& executor, std::vector<std::shared_ptr<Connection>> peers,
                 milliseconds timeout, std::function<void(std::size_t not_drained)> done)
{
    auto drain = std::make_shared<PeerDrain>(executor);
    for (auto const& peer : peers)
        if (peer && peer->is_open())
        {
            peer->goodbye(GoodbyeReason::drain, "planned stop: finish what is in flight");
            drain->peers.push_back(peer);
        }
    drain->deadline = std::chrono::steady_clock::now() + timeout;
    drain->done = std::move(done);
    asio::post(drain->timer.get_executor(), [drain] { drain->poll(); });
}

} // namespace cm::link
