// SPDX-License-Identifier: MIT
// Two programs of one machine: the local socket taken by itself, and every way back to the network.
#include "Support.h"

#include <cm/paths/Private.h>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/local/stream_protocol.hpp>

#include <filesystem>
#include <fstream>
#include <string>

using namespace cm::link;
using namespace cm::link::test;
using namespace std::chrono_literals;
namespace asio = boost::asio;
namespace fs = std::filesystem;

namespace
{

fs::path socket_of(std::uint16_t port)
{
    return cm::paths::shared_dir().value() / (std::to_string(port) + ".sock");
}

// To listen there: without the file that a killed program may have left.
asio::local::stream_protocol::endpoint free_place(fs::path const& path)
{
    std::error_code none;
    fs::remove(path, none);
    return asio::local::stream_protocol::endpoint{path.string()};
}

// Somebody listens there.
bool answers(fs::path const& path)
{
    asio::io_context io;
    asio::local::stream_protocol::socket socket{io};
    boost::system::error_code error;
    socket.connect(asio::local::stream_protocol::endpoint{path.string()}, error);
    return !error;
}

bool there(fs::path const& path)
{
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}

struct Pair
{
    Pair()
    {
        server.options.transport = Transport::automatic;
        server.on_accept = [](std::shared_ptr<Connection> const& connection) {
            connection->on<probe::Echo>([](probe::Echo asked, Responder<probe::Echo> responder) {
                BOOST_TEST(responder.reply({std::move(asked.data)}).has_value());
            });
        };
    }
    // Connects, and says something both ways.
    std::shared_ptr<Connection> talk(ClientOptions options, std::size_t size = 100)
    {
        auto connected = connect_once(io, tls_for(key), std::move(options));
        BOOST_REQUIRE_MESSAGE(connected.has_value(), (connected ? std::string{} : connected.error().message));
        auto const data = pattern(size);
        std::optional<bool> same;
        (*connected)->request<probe::Echo>({data}, [&](auto const& reply) { same = reply && reply->data == data; });
        BOOST_REQUIRE(run_until(io, [&] { return same.has_value(); }));
        BOOST_TEST(*same);
        return *connected;
    }

    asio::io_context io;
    KeyPair key = new_key();
    TestServer server{io};
};

} // namespace

BOOST_AUTO_TEST_SUITE(local_socket)

BOOST_FIXTURE_TEST_CASE(is_taken_by_itself, Pair)
{
    server.listen();
    auto const path = socket_of(server.port());
    BOOST_TEST(there(path));
    auto const link = talk(server.client_options(key));
    BOOST_TEST(link->local());
    BOOST_TEST(link->stats().local);
    BOOST_REQUIRE(server.accepted.size() == 1U);
    BOOST_TEST(server.accepted.front()->local());
    // Who is there is known as well as on the network.
    BOOST_TEST(link->peer().key.to_string() == server.key.fingerprint().to_string());
    BOOST_TEST(server.accepted.front()->peer().key.to_string() == key.fingerprint().to_string());
    BOOST_TEST(server.accepted.front()->remote_endpoint().address().is_loopback());
    // Much more than one read, both ways.
    BOOST_TEST(talk(server.client_options(key), 5'000'000)->local());
    server.stop();
    BOOST_TEST(!there(path)); // nothing is left
}

BOOST_FIXTURE_TEST_CASE(either_side_may_want_the_network, Pair)
{
    server.listen();
    auto options = server.client_options(key);
    options.transport = Transport::network;
    BOOST_TEST(!talk(options)->local());
    server.stop();

    server.options.transport = Transport::network;
    server.listen();
    BOOST_TEST(!answers(socket_of(server.port()))); // the file of a killed program may lie there
    BOOST_TEST(!talk(server.client_options(key))->local());
}

BOOST_FIXTURE_TEST_CASE(a_key_nobody_knows_is_refused_there_too, Pair)
{
    server.listen();
    auto options = server.client_options(key);
    auto const refused = connect_once(io, tls_for(new_key()), options); // not the one that was pinned
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().code == Errc::unavailable));
    BOOST_TEST(server.accepted.empty());
}

// A server that died leaves its file: the next one of this port takes its place, and until then the network answers.
BOOST_FIXTURE_TEST_CASE(what_a_dead_server_left_is_no_obstacle, Pair)
{
    server.options.transport = Transport::network;
    server.listen();
    auto const port = server.port();
    auto const path = socket_of(port);
    {
        asio::local::stream_protocol::acceptor const dead{io, free_place(path), false};
    }
    BOOST_TEST(there(path));
    BOOST_TEST(!talk(server.client_options(key))->local());
    server.stop();

    server.options.transport = Transport::automatic;
    auto made = Listener::listen(io.get_executor(), server.tls, {asio::ip::make_address("127.0.0.1"), port}, server.authority,
        server.options, [&](std::shared_ptr<Connection> connection) { server.on_accept(server.accepted.emplace_back(std::move(connection))); });
    BOOST_REQUIRE(made.has_value());
    server.listener = *made;
    BOOST_TEST(talk(server.client_options(key))->local());
}

// The file is there, and leads to somebody else: the keys say so, and the right one is found by the network.
BOOST_FIXTURE_TEST_CASE(another_server_behind_the_socket_is_not_taken_for_ours, Pair)
{
    server.options.transport = Transport::network;
    server.listen();
    TestServer other{io};
    asio::local::stream_protocol::acceptor door{io, free_place(socket_of(server.port())), false};
    // What comes there goes to the other server, as a relay would.
    asio::local::stream_protocol::socket in{io};
    asio::local::stream_protocol::socket out{io};
    other.options.transport = Transport::automatic;
    other.listen();
    std::array<std::array<char, 4096>, 2> buffers{};
    std::function<void(asio::local::stream_protocol::socket&, asio::local::stream_protocol::socket&, std::size_t)> const carry =
        [&](auto& from, auto& to, std::size_t which) {
            from.async_read_some(asio::buffer(buffers.at(which)), [&, which](boost::system::error_code const& error, std::size_t size) {
                if (error)
                    return;
                boost::system::error_code gone;
                asio::write(to, asio::buffer(buffers.at(which), size), gone);
                if (!gone)
                    carry(from, to, which);
            });
        };
    bool came = false;
    door.async_accept(in, [&](boost::system::error_code const& error) {
        BOOST_TEST(!error);
        came = true;
        out.connect(asio::local::stream_protocol::endpoint{socket_of(other.port()).string()});
        carry(in, out, 0);
        carry(out, in, 1);
    });
    auto const link = talk(server.client_options(key));
    BOOST_TEST(came);
    BOOST_TEST(!link->local());
    BOOST_TEST(link->peer().key.to_string() == server.key.fingerprint().to_string());
    in.close();
    out.close();
    door.close();
    std::error_code ignored;
    fs::remove(socket_of(server.port()), ignored);
}

// Somebody there who never answers: the time of the handshake, no more.
BOOST_FIXTURE_TEST_CASE(a_silent_one_holds_nobody_for_ever, Pair)
{
    server.options.transport = Transport::network;
    server.listen();
    asio::local::stream_protocol::acceptor const door{io, free_place(socket_of(server.port())), false};
    auto options = server.client_options(key);
    options.timing.handshake_timeout = 300ms;
    auto const refused = connect_once(io, tls_for(key), options);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().code == Errc::timeout));
    std::error_code ignored;
    fs::remove(socket_of(server.port()), ignored);
}

#ifdef __linux__ // a second address of the machine, without setting anything
BOOST_FIXTURE_TEST_CASE(two_servers_with_one_port_on_two_addresses, Pair)
{
    server.listen();
    TestServer second{io};
    second.on_accept = server.on_accept;
    auto made = Listener::listen(io.get_executor(), second.tls, {asio::ip::make_address("127.0.0.2"), server.port()}, second.authority,
        second.options, [&](std::shared_ptr<Connection> connection) { second.on_accept(second.accepted.emplace_back(std::move(connection))); });
    BOOST_REQUIRE(made.has_value());
    second.listener = *made;
    auto options = second.client_options(key);
    options.host = "127.0.0.2";
    auto const link = talk(options); // the socket is the first one's: found out, and gone round
    BOOST_TEST(!link->local());
    BOOST_TEST(link->peer().key.to_string() == second.key.fingerprint().to_string());
    BOOST_TEST(talk(server.client_options(key))->local());
}
#endif

BOOST_AUTO_TEST_SUITE_END()
