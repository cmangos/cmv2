// SPDX-License-Identifier: MIT
// The answer of a command whose work is done elsewhere (a database's thread): given once, on the service's thread, in time or not at
// all by the work itself.
#pragma once

#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <chrono>
#include <format>
#include <memory>
#include <string_view>
#include <utility>

namespace cm::admin
{

// Before the client of a command gives up (command_timeout).
inline constexpr std::chrono::seconds answer_limit{25};

class Later
{
public:
    // From now on, `done` gets a result: answer()'s, or "unavailable" once `limit` is over. `who`: "the database".
    [[nodiscard]] static std::shared_ptr<Later> start(
        boost::asio::io_context& io, Dispatcher::Done done, std::string_view who, std::chrono::milliseconds limit = answer_limit)
    {
        auto out = std::make_shared<Later>(io, std::move(done));
        out->m_timer.expires_after(limit);
        out->m_timer.async_wait([out, who, limit](boost::system::error_code const& error) {
            if (error)
                return;
            out->m_given_up = true;
            out->answer(cm::unexpected(make_error(code::unavailable, std::format("{} did not answer within {} s: see later whether it was done",
                                                                         who, std::chrono::duration_cast<std::chrono::seconds>(limit).count()))));
        });
        return out;
    }
    Later(boost::asio::io_context& io, Dispatcher::Done done) : m_timer(io), m_done(std::move(done)) {}

    // On the service's thread. The first one counts.
    void answer(Result result)
    {
        m_timer.cancel();
        if (auto const once = std::exchange(m_done, nullptr))
            once(std::move(result));
    }
    // From any thread: nobody waits any more. A work not begun yet had better not be.
    [[nodiscard]] bool given_up() const noexcept { return m_given_up.load(); }

private:
    boost::asio::steady_timer m_timer;
    Dispatcher::Done m_done;
    std::atomic<bool> m_given_up{false};
};

} // namespace cm::admin
