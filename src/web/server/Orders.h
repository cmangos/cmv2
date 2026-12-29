// SPDX-License-Identifier: MIT
// What the page may ask of the services: the orders named here, with the arguments named here, and nothing else, whatever the page
// sends. The service decides, as for the command line: its answer is the page's.
//
// What cannot be undone goes with `yes`, which the page sends once the one who asks has typed what it is about.
//
// Left to the command line, on purpose: what the page has no screen for (delete a realm, a character), what would let a page choose a file or
// a server to connect to (where a database is), and what answers a secret (a new authenticator).
#pragma once

#include <cm/admin/Envelope.h>
#include <cm/admin/Services.h>
#include <cm/bytes/Expected.h>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cm::web
{

struct Order
{
    admin::Service to = admin::Service::supervisor;
    std::string name;
    boost::json::object args;
    bool only_reads = false; // it changes nothing
    bool watched = false;    // a page left open asks for it every few seconds: it keeps no session, and one answer serves all
};
// "ban.account name="BOB" duration="3d"", for the log: one line, without the passwords.
[[nodiscard]] std::string shown(Order const& order);
// {"name":"service.restart","args":{"service":"login"}}; refused, with why, when it is not one of those above.
[[nodiscard]] cm::expected<Order, admin::ApiError> read_order(std::string_view body);

// Carries the orders, each on its own connection. On the io_context's thread, which never waits.
class Orders
{
public:
    static constexpr std::size_t max_at_once = 8;

    Orders(boost::asio::io_context& io, std::filesystem::path data_dir, std::chrono::milliseconds patience);
    Orders(Orders const&) = delete;
    Orders& operator=(Orders const&) = delete;
    ~Orders();

    // Its answer; "no_answer": the service said nothing in time, and may do it all the same.
    [[nodiscard]] boost::asio::awaitable<admin::Result> give(Order order);
    void stop(); // those under way are answered

private:
    class Call;
    boost::asio::io_context& m_io;
    std::filesystem::path m_data_dir;
    std::chrono::milliseconds m_patience;
    std::vector<std::weak_ptr<Call>> m_calls;
    bool m_stopped = false;
};

} // namespace cm::web
