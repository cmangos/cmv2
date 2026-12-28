// SPDX-License-Identifier: MIT
// End to end on localhost, in one process and one thread: TLS 1.3 with pinned keys, enrolment, handshake, messages.
#include <boost/test/unit_test.hpp>

#include <cm/link/Connection.h>
#include <cm/link/msg/StoreCentre.h>

#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/write.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace cm::link;
using namespace std::chrono_literals;
namespace asio = boost::asio;
using tcp = asio::ip::tcp;

namespace
{

// An empty payload: a frame header with nothing after it.
struct Empty
{
    static void fields(auto&, auto&) {}
    bool operator==(const Empty&) const = default;
};

Timing fast_timing()
{
    Timing timing;
    timing.handshake_timeout = 2s;
    timing.heartbeat_interval = 20ms;
    timing.missed_heartbeats = 5;
    timing.request_timeout = 2s;
    timing.linger = 50ms;
    return timing;
}

// The error message of a failed connection, for test logs.
std::string why(const cm::expected<std::shared_ptr<Connection>, Error>& result)
{
    return result.has_value() ? std::string{} : result.error().message;
}

KeyPair new_key()
{
    auto key = KeyPair::generate();
    BOOST_REQUIRE(key.has_value());
    return *key;
}

TlsContext tls_for(const KeyPair& key)
{
    auto context = make_tls_context(key);
    BOOST_REQUIRE(context.has_value());
    return *context;
}

// A TLS client driven by hand: sends `bytes` once, then reads forever and never writes again (no heartbeats).
struct RawClient
{
    explicit RawClient(asio::io_context& io, const TlsContext& tls) : stream(io, *tls) {}

    void start(const tcp::endpoint& endpoint, std::vector<std::uint8_t> bytes)
    {
        out = std::move(bytes);
        stream.lowest_layer().async_connect(endpoint, [this](const boost::system::error_code& error) {
            if (error)
                return void(closed = true);
            stream.async_handshake(asio::ssl::stream_base::client, [this](const boost::system::error_code& e) {
                if (e)
                    return void(closed = true);
                asio::async_write(stream, asio::buffer(out),
                                  [this](const boost::system::error_code&, std::size_t) { read(); });
            });
        });
    }

    void read()
    {
        stream.async_read_some(asio::buffer(buffer), [this](const boost::system::error_code& error, std::size_t n) {
            if (error)
                return void(closed = true);
            received.insert(received.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(n));
            read();
        });
    }

    // The frames received so far.
    std::vector<Frame> frames() const
    {
        FrameDecoder decoder;
        decoder.feed(received);
        std::vector<Frame> all;
        for (;;)
        {
            auto next = decoder.next();
            if (!next || !next->has_value())
                return all;
            all.push_back(std::move(**next));
        }
    }

    asio::ssl::stream<tcp::socket> stream;
    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, 4096> buffer{};
    std::vector<std::uint8_t> received;
    bool closed = false;
};

// A TLS server driven by hand: accepts one client, reads its first frame (Hello), answers `reply` (built for
// request id 1, the first request of a client), then reads until the client closes.
struct RawServer
{
    RawServer(asio::io_context& io, const TlsContext& tls)
        : acceptor(io, tcp::endpoint{asio::ip::make_address("127.0.0.1"), 0}), stream(io, *tls)
    {
    }

    void start(std::vector<std::uint8_t> bytes)
    {
        reply = std::move(bytes);
        acceptor.async_accept(stream.lowest_layer(), [this](const boost::system::error_code& error) {
            if (error)
                return void(closed = true);
            stream.async_handshake(asio::ssl::stream_base::server, [this](const boost::system::error_code& e) {
                if (e)
                    return void(closed = true);
                read();
            });
        });
    }

    void read()
    {
        stream.async_read_some(asio::buffer(buffer), [this](const boost::system::error_code& error, std::size_t n) {
            if (error)
                return void(closed = true);
            received.insert(received.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(n));
            if (!answered && received.size() >= frame_header_size)
            {
                answered = true;
                asio::async_write(stream, asio::buffer(reply), [](const boost::system::error_code&, std::size_t) {});
            }
            read();
        });
    }

    tcp::acceptor acceptor;
    asio::ssl::stream<tcp::socket> stream;
    std::vector<std::uint8_t> reply;
    std::array<std::uint8_t, 4096> buffer{};
    std::vector<std::uint8_t> received;
    bool answered = false;
    bool closed = false;
};

struct Link
{
    Link()
    {
        authority = std::make_shared<MemoryAuthority>([this] { return now; });
        server_options.name = "auth-test";
        server_options.role = PeerRole::login;
        server_options.software = "cm_auth test";
        server_options.timing = fast_timing();
        server_options.transport = Transport::network; // these tests speak TLS over TCP by hand; LocalTests.cpp: the other way
    }

    ~Link()
    {
        if (listener)
            listener->stop();
        for (auto const& raw : raws)
        {
            boost::system::error_code ignored;
            raw->stream.lowest_layer().close(ignored);
        }
        for (auto const& connection : accepted)
            connection->close();
        for (auto const& connection : clients)
            connection->close();
        accepted.clear();
        clients.clear();
        io.run_for(200ms);
    }

    template <class Predicate>
    bool run_until(Predicate predicate, std::chrono::milliseconds limit = 5s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (!predicate())
        {
            if (std::chrono::steady_clock::now() > end)
                return false;
            if (io.stopped())
                io.restart();
            io.run_one_for(10ms);
        }
        return true;
    }

    void run_for(std::chrono::milliseconds duration)
    {
        auto const end = std::chrono::steady_clock::now() + duration;
        run_until([&] { return std::chrono::steady_clock::now() >= end; }, duration + 1s);
    }

    void listen()
    {
        auto result = Listener::listen(io.get_executor(), server_tls, {asio::ip::make_address("127.0.0.1"), 0},
                                       authority, server_options, [this](std::shared_ptr<Connection> connection) {
                                           on_accept(*connection);
                                           connection->on_close([this](const Error& error) {
                                               server_closed = error;
                                           });
                                           accepted.push_back(std::move(connection));
                                       });
        BOOST_REQUIRE(result.has_value());
        listener = *result;
    }

    ClientOptions client_options(std::string token = {})
    {
        ClientOptions options;
        options.host = "127.0.0.1";
        options.port = listener->local_endpoint().port();
        options.server_key = server_key.fingerprint();
        options.name = "pc2";
        options.enrol_token = std::move(token);
        options.software = "cm_node test";
        options.timing = fast_timing();
        return options;
    }

    // Connects and waits for the outcome.
    cm::expected<std::shared_ptr<Connection>, Error> connect(ClientOptions options, const TlsContext& tls)
    {
        std::optional<cm::expected<std::shared_ptr<Connection>, Error>> outcome;
        Connection::connect(io.get_executor(), tls, std::move(options),
                            [&](cm::expected<std::shared_ptr<Connection>, Error> result) {
                                if (result)
                                {
                                    on_connect(**result);
                                    (*result)->on_close([this](const Error& error) { client_closed = error; });
                                    clients.push_back(*result);
                                }
                                outcome = std::move(result);
                            });
        BOOST_REQUIRE(run_until([&] { return outcome.has_value(); }));
        return std::move(*outcome);
    }

    // Owned here: its handlers must have run before it goes.
    RawClient& raw_client()
    {
        raws.push_back(std::make_unique<RawClient>(io, client_tls));
        return *raws.back();
    }

    bool refused(Refusal reason) const
    {
        auto const all = authority->refusals();
        return std::find(all.begin(), all.end(), reason) != all.end();
    }

    asio::io_context io;
    MemoryAuthority::Clock::time_point now = MemoryAuthority::Clock::now();
    KeyPair server_key = new_key();
    KeyPair client_key = new_key();
    TlsContext server_tls = tls_for(server_key);
    TlsContext client_tls = tls_for(client_key);
    std::shared_ptr<MemoryAuthority> authority;
    ServerOptions server_options;
    std::shared_ptr<Listener> listener;
    std::function<void(Connection&)> on_accept = [](Connection&) {};
    std::function<void(Connection&)> on_connect = [](Connection&) {};
    std::vector<std::shared_ptr<Connection>> accepted;
    std::vector<std::shared_ptr<Connection>> clients;
    std::optional<Error> server_closed;
    std::optional<Error> client_closed;
    std::vector<std::unique_ptr<RawClient>> raws;
};

} // namespace

BOOST_AUTO_TEST_SUITE(tls_link)

BOOST_FIXTURE_TEST_CASE(pinned_keys_are_accepted_and_messages_flow, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    std::optional<msg::ProcessStatus> status;
    std::optional<msg::CommandAck> command_ack;
    on_accept = [&](Connection& connection) {
        connection.on<msg::NodeHello>([](msg::NodeHello hello, Responder<msg::NodeHello> reply) {
            BOOST_TEST(hello.hostname == "pc2.lan");
            (void)reply.reply(msg::NodeWelcome{7, {}});
        });
        connection.on<msg::ProcessStatus>([&](msg::ProcessStatus s) { status = s; });
        connection.on<msg::CommandAck>([&](msg::CommandAck ack) { command_ack = ack; });
    };
    on_connect = [](Connection& connection) {
        connection.on<msg::ProcessStart>([&connection](msg::ProcessStart start) {
            BOOST_TEST(start.profile == "tbc-all");
            (void)connection.notify(msg::CommandAck{start.command_id, CommandResult::done, 0, 4242, {}});
        });
    };
    listen();
    auto const client = connect(client_options(), client_tls);
    BOOST_REQUIRE_MESSAGE(client.has_value(), why(client));
    BOOST_REQUIRE(run_until([&] { return accepted.size() == 1; }));
    auto const& server = accepted.front();
    auto const& link = *client;

    // What the handshake settled, on both sides.
    BOOST_TEST(link->peer().name == "auth-test");
    BOOST_TEST((link->own_role() == PeerRole::node));
    BOOST_TEST((link->peer().role == PeerRole::login));
    BOOST_TEST((link->peer().key == server_key.fingerprint()));
    BOOST_TEST(link->peer_software() == "cm_auth test");
    BOOST_TEST(server->peer().name == "pc2");
    BOOST_TEST((server->peer().key == client_key.fingerprint()));
    BOOST_TEST(server->peer_software() == "cm_node test");
    BOOST_TEST(link->own_id() == server->peer().id);

    // Client → server request.
    std::optional<cm::expected<msg::NodeWelcome, Error>> welcome;
    msg::NodeHello hello;
    hello.hostname = "pc2.lan";
    link->request(hello, [&](cm::expected<msg::NodeWelcome, Error> result) { welcome = std::move(result); });
    BOOST_REQUIRE(run_until([&] { return welcome.has_value(); }));
    BOOST_REQUIRE(welcome->has_value());
    BOOST_TEST((*welcome)->node_id == 7u);

    // Client → server notification.
    msg::ProcessStatus ready{11, ProcessState::ready, NotReadyCause::none, 4242, 0, 900, false, {}, "ok"};
    ready.keys.push_back({ProcessKind::map, client_key.fingerprint().digest()});
    BOOST_TEST(link->notify(ready).has_value());
    BOOST_REQUIRE(run_until([&] { return status.has_value(); }));
    BOOST_TEST((status->state == ProcessState::ready));
    BOOST_REQUIRE(status->keys.size() == 1u);
    BOOST_TEST((Fingerprint{status->keys.front().key} == client_key.fingerprint()));

    // Server → client command, acknowledged by a notification.
    BOOST_TEST(server->notify(msg::ProcessStart{99, 11, "tbc-all", 2}).has_value());
    BOOST_REQUIRE(run_until([&] { return command_ack.has_value(); }));
    BOOST_TEST(command_ack->command_id == 99u);
    BOOST_TEST(command_ack->value == 4242u);

    // Goodbye: the server learns why.
    link->goodbye(GoodbyeReason::restart, "update");
    BOOST_REQUIRE(run_until([&] { return server_closed.has_value() && client_closed.has_value(); }));
    BOOST_TEST((server_closed->code == Errc::goodbye));
    BOOST_TEST(server_closed->message == "update");
    BOOST_TEST((server->peer_goodbye() == GoodbyeReason::restart));
    BOOST_TEST((client_closed->code == Errc::closed));
    BOOST_TEST(authority->refusals().empty());
}

BOOST_FIXTURE_TEST_CASE(wrong_server_fingerprint_is_refused, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto options = client_options();
    options.server_key = new_key().fingerprint(); // not the server's
    auto const client = connect(options, client_tls);
    BOOST_REQUIRE(!client.has_value());
    BOOST_TEST((client.error().code == Errc::key_mismatch));
    BOOST_TEST(run_until([&] { return refused(Refusal::tls_failed); }));
    BOOST_TEST(accepted.empty());
}

// Not refused for good: the key may not be registered yet. `unavailable` with the server's delay,
// reported to the authority (for the logs, never a ban).
BOOST_FIXTURE_TEST_CASE(unknown_key_without_token_is_told_to_retry, Link)
{
    listen();
    auto const client = connect(client_options(), client_tls);
    BOOST_REQUIRE(!client.has_value());
    BOOST_TEST((client.error().code == Errc::unavailable));
    BOOST_TEST((client.error().retry_after == server_options.unknown_key_retry));
    BOOST_TEST((client.error().retry_after > std::chrono::milliseconds{0}));
    BOOST_TEST(run_until([&] { return refused(Refusal::unknown_key); }));
    BOOST_TEST(accepted.empty());
}

BOOST_FIXTURE_TEST_CASE(enrolment_then_reconnection_with_the_pinned_key, Link)
{
    listen();
    auto const token = authority->invite(PeerRole::node);
    BOOST_REQUIRE(token.has_value());

    auto const first = connect(client_options(*token), client_tls);
    BOOST_REQUIRE_MESSAGE(first.has_value(), why(first));
    auto const pinned = authority->find(client_key.fingerprint());
    BOOST_REQUIRE(pinned.has_value());
    BOOST_TEST(pinned->name == "pc2");
    BOOST_TEST((pinned->role == PeerRole::node));
    BOOST_TEST((*first)->own_id() == pinned->id);
    (*first)->close();
    BOOST_REQUIRE(run_until([&] { return client_closed.has_value(); }));

    // Second time: no token, the key is enough.
    auto const second = connect(client_options(), client_tls);
    BOOST_REQUIRE_MESSAGE(second.has_value(), why(second));
    BOOST_TEST((*second)->own_id() == pinned->id);

    // A pinned key that still presents its (spent) token is simply recognised.
    auto const third = connect(client_options(*token), client_tls);
    BOOST_REQUIRE_MESSAGE(third.has_value(), why(third));
    BOOST_TEST((*third)->own_id() == pinned->id);
    BOOST_TEST(authority->refusals().empty());
}

BOOST_FIXTURE_TEST_CASE(a_reused_token_is_refused, Link)
{
    listen();
    auto const token = authority->invite(PeerRole::node);
    BOOST_REQUIRE(token.has_value());
    auto const first = connect(client_options(*token), client_tls);
    BOOST_REQUIRE(first.has_value());

    auto const other_key = new_key();
    auto const second = connect(client_options(*token), tls_for(other_key));
    BOOST_REQUIRE(!second.has_value());
    BOOST_TEST((second.error().code == Errc::enrol_refused));
    BOOST_TEST(run_until([&] { return refused(Refusal::used_token); }));
    BOOST_TEST(!authority->find(other_key.fingerprint()).has_value());
}

BOOST_FIXTURE_TEST_CASE(an_expired_token_is_refused, Link)
{
    listen();
    auto const token = authority->invite(PeerRole::node, std::chrono::hours{1});
    BOOST_REQUIRE(token.has_value());
    now += std::chrono::minutes{61};
    auto const client = connect(client_options(*token), client_tls);
    BOOST_REQUIRE(!client.has_value());
    BOOST_TEST((client.error().code == Errc::enrol_refused));
    BOOST_TEST(run_until([&] { return refused(Refusal::expired_token); }));
    BOOST_TEST(!authority->find(client_key.fingerprint()).has_value());
}

BOOST_FIXTURE_TEST_CASE(an_unknown_token_is_refused, Link)
{
    listen();
    auto const client = connect(client_options("AAAAAAAAAAAAAAAAAAAAAA"), client_tls);
    BOOST_REQUIRE(!client.has_value());
    BOOST_TEST((client.error().code == Errc::enrol_refused));
    BOOST_TEST(run_until([&] { return refused(Refusal::unknown_token); }));
}

// A client of another protocol version: the server reads the frozen start of its Hello, refuses it before looking at
// its key or its token, and says which version each side speaks and which program to update. No compatibility between
// versions: a program of protocol 3 (the one before the delivery to the game side) is refused like any other.
BOOST_FIXTURE_TEST_CASE(a_client_of_another_version_is_refused_with_both_versions, Link)
{
    listen();
    auto const token = authority->invite(PeerRole::node);
    BOOST_REQUIRE(token.has_value());
    struct Case
    {
        std::uint16_t version;
        std::string software;
        std::string expected;
    };
    BOOST_REQUIRE(protocol_version == 11); // the texts below name it
    std::vector<Case> const cases{
        {12, "cm_node 12.0 (future)",
         "protocol 11 expected, 12 received from cm_node 12.0 (future): update cm_auth test (cm_auth test and "
         "cm_node 12.0 (future) must come from the same release)"},
        // Protocol 9, the one before the levels basic and detail.
        {9, "cm_node 0.9 (protocol 9)",
         "protocol 11 expected, 9 received from cm_node 0.9 (protocol 9): update cm_node 0.9 (protocol 9) (cm_auth "
         "test and cm_node 0.9 (protocol 9) must come from the same release)"},
        {3, "cm_node 0.3 (protocol 3)",
         "protocol 11 expected, 3 received from cm_node 0.3 (protocol 3): update cm_node 0.3 (protocol 3) (cm_auth "
         "test and cm_node 0.3 (protocol 3) must come from the same release)"},
        {1, "cm_node 0.1 (old)",
         "protocol 11 expected, 1 received from cm_node 0.1 (old): update cm_node 0.1 (old) (cm_auth test and "
         "cm_node 0.1 (old) must come from the same release)"},
    };
    for (auto const& c : cases)
    {
        // The token in this Hello is not burnt: the version is checked first.
        auto hello = make_frame(raw(Opcode::hello), 0, 1, msg::Hello{c.version, c.software, *token, "pc2"});
        BOOST_REQUIRE(hello.has_value());
        auto& client = raw_client();
        client.start(listener->local_endpoint(), *hello);
        BOOST_REQUIRE(run_until([&] { return client.closed; }));
        auto const frames = client.frames();
        BOOST_REQUIRE(frames.size() == 1u);
        BOOST_TEST(frames[0].is_reply());
        BOOST_TEST(frames[0].is_error());
        auto const error = decode<msg::Error>(frames[0].payload);
        BOOST_REQUIRE(error.has_value());
        BOOST_TEST((error->code == Errc::version_mismatch));
        BOOST_TEST(error->message == c.expected);
        BOOST_TEST(authority->refusal_details().back() == c.expected); // the server's own log says the same
    }
    // A protocol 1 Hello (version range [1, 1], no feature): refused the same way, its first u16 being 1.
    cm::bytes::Writer old;
    old.u16(1);
    old.u16(1);
    old.u16(0);
    old.string_u16("cm_node 0.1");
    auto old_hello = make_frame(raw(Opcode::hello), 0, 1, Empty{});
    BOOST_REQUIRE(old_hello.has_value());
    auto bytes = *old_hello;
    bytes.insert(bytes.end(), old.view().begin(), old.view().end());
    auto const size = static_cast<std::uint32_t>(bytes.size() - frame_header_size);
    for (std::size_t i = 0; i < 4; ++i)
        bytes[i] = static_cast<std::uint8_t>(size >> (8 * i));
    auto& v1 = raw_client();
    v1.start(listener->local_endpoint(), bytes);
    BOOST_REQUIRE(run_until([&] { return v1.closed; }));
    auto const frames = v1.frames();
    BOOST_REQUIRE(frames.size() == 1u);
    auto const error = decode<msg::Error>(frames[0].payload);
    BOOST_REQUIRE(error.has_value());
    BOOST_TEST((error->code == Errc::version_mismatch));
    BOOST_TEST(error->message.starts_with("protocol 11 expected, 1 received from the peer: update the peer"));

    BOOST_TEST(run_until([&] { return refused(Refusal::version_mismatch); }));
    BOOST_TEST(accepted.empty());
    BOOST_TEST(!authority->find(client_key.fingerprint()).has_value());
    // The token is still good: a client of this version enrols with it.
    auto const client = connect(client_options(*token), client_tls);
    BOOST_REQUIRE_MESSAGE(client.has_value(), why(client));
}

// The client's side: a server of another version answers with its own Welcome (its frozen start says so), or refuses
// us with version_mismatch. Either way the client fails with a message that names both versions and both programs.
BOOST_FIXTURE_TEST_CASE(a_server_of_another_version_is_refused_with_both_versions, Link)
{
    listen(); // only for client_options(): the clients go to raw servers
    BOOST_REQUIRE(protocol_version == 11); // the texts below name it
    {
        msg::Greeting future{12, "cm_auth 12.0"};
        auto welcome = make_frame(raw(Opcode::hello), frame_flags::reply, 1, future); // the rest of it is unknown
        BOOST_REQUIRE(welcome.has_value());
        RawServer server{io, server_tls};
        server.start(*welcome);
        auto options = client_options();
        options.port = server.acceptor.local_endpoint().port();
        auto const client = connect(options, client_tls);
        BOOST_REQUIRE(!client.has_value());
        BOOST_TEST((client.error().code == Errc::version_mismatch));
        BOOST_TEST(client.error().message == "cm_auth 12.0 at 127.0.0.1:" + std::to_string(options.port) +
                                                 " speaks protocol 12, this program (cm_node test) speaks 11: update "
                                                 "cm_node test");
        // What the client sent: a Hello whose frozen start names it.
        FrameDecoder decoder;
        decoder.feed(server.received);
        auto const hello = decoder.next();
        BOOST_REQUIRE((hello.has_value() && hello->has_value()));
        auto const greeting = decode_prefix<msg::Greeting>((*hello)->payload);
        BOOST_REQUIRE(greeting.has_value());
        BOOST_TEST(greeting->version == protocol_version);
        BOOST_TEST(greeting->software == "cm_node test");
        BOOST_REQUIRE(run_until([&] { return server.closed; }));
    }
    {
        // A server of protocol 8, the one before the game data of the channels: the server is the one to update.
        msg::Greeting older{8, "cm_auth 0.8"};
        auto welcome = make_frame(raw(Opcode::hello), frame_flags::reply, 1, older);
        BOOST_REQUIRE(welcome.has_value());
        RawServer server{io, server_tls};
        server.start(*welcome);
        auto options = client_options();
        options.port = server.acceptor.local_endpoint().port();
        auto const client = connect(options, client_tls);
        BOOST_REQUIRE(!client.has_value());
        BOOST_TEST((client.error().code == Errc::version_mismatch));
        BOOST_TEST(client.error().message == "cm_auth 0.8 at 127.0.0.1:" + std::to_string(options.port) +
                                                 " speaks protocol 8, this program (cm_node test) speaks 11: update "
                                                 "cm_auth 0.8");
        BOOST_REQUIRE(run_until([&] { return server.closed; }));
    }
    {
        auto refusal =
            make_frame(raw(Opcode::hello), frame_flags::reply | frame_flags::error, 1,
                       msg::Error{Errc::version_mismatch, "protocol 11 expected, 9 received from cm_node test"});
        BOOST_REQUIRE(refusal.has_value());
        RawServer server{io, server_tls};
        server.start(*refusal);
        auto options = client_options();
        options.port = server.acceptor.local_endpoint().port();
        auto const client = connect(options, client_tls);
        BOOST_REQUIRE(!client.has_value());
        BOOST_TEST((client.error().code == Errc::version_mismatch));
        BOOST_TEST(client.error().message == "127.0.0.1:" + std::to_string(options.port) +
                                                 " refused us: protocol 11 expected, 9 received from cm_node test");
        BOOST_REQUIRE(run_until([&] { return server.closed; }));
    }
}

// The roles in Welcome: a client that expects a role (of the server, or its own) checks it.
BOOST_FIXTURE_TEST_CASE(expected_roles_are_checked, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto options = client_options();
    options.server_role = PeerRole::login;
    options.role = PeerRole::node;
    auto const good = connect(options, client_tls);
    BOOST_REQUIRE_MESSAGE(good.has_value(), why(good));

    options.role = PeerRole::map; // e.g. the map that joined with a node's invitation
    auto const wrong_role = connect(options, client_tls);
    BOOST_REQUIRE(!wrong_role.has_value());
    BOOST_TEST((wrong_role.error().code == Errc::protocol));
    BOOST_TEST(wrong_role.error().message.find("knows this key as a node, not a map") != std::string::npos);

    options.role.reset();
    options.server_role = PeerRole::node;
    auto const wrong_server = connect(options, client_tls);
    BOOST_REQUIRE(!wrong_server.has_value());
    BOOST_TEST(wrong_server.error().message.find("is a login, not a node") != std::string::npos);
}

// A frame of the wrong kind never reaches a handler and never closes the link: a request for a notification is
// answered `protocol`; a notification for a request is dropped.
BOOST_FIXTURE_TEST_CASE(frames_of_the_wrong_kind, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    server_options.timing.heartbeat_interval = 1s; // the raw client sends no heartbeat
    int hellos = 0;
    std::vector<msg::ProcessStatus> statuses;
    on_accept = [&](Connection& connection) {
        connection.on<msg::NodeHello>([&](msg::NodeHello, Responder<msg::NodeHello> reply) {
            ++hellos;
            (void)reply.reply(msg::NodeWelcome{});
        });
        connection.on<msg::ProcessStatus>([&](msg::ProcessStatus status) { statuses.push_back(status); });
    };
    listen();
    std::vector<std::uint8_t> bytes;
    auto append = [&](cm::expected<std::vector<std::uint8_t>, CodecError> frame) {
        BOOST_REQUIRE(frame.has_value());
        bytes.insert(bytes.end(), frame->begin(), frame->end());
    };
    append(make_frame(raw(Opcode::hello), 0, 1, msg::Hello{protocol_version, "raw", "", ""}));
    // Each at its type's priority (the receiver checks it): only the kind is wrong.
    auto const status = raw(msg::ProcessStatus::opcode);
    auto const node_hello = raw(msg::NodeHello::opcode);
    auto const status_flags = priority_flags(priority_of<msg::ProcessStatus>());
    auto const hello_flags = priority_flags(priority_of<msg::NodeHello>());
    append(make_frame(status, status_flags, 7, msg::ProcessStatus{}));    // a notification sent as a request
    append(make_frame(node_hello, hello_flags, 0, msg::NodeHello{}));     // a request sent as a notification
    append(make_frame(raw(Opcode::heartbeat), 0, 8, msg::Heartbeat{}));   // the library's own, as a request
    append(make_frame(node_hello, hello_flags, 9, msg::NodeHello{}));     // right: answered
    append(make_frame(status, status_flags, 0, msg::ProcessStatus{}));
    auto& client = raw_client();
    client.start(listener->local_endpoint(), bytes);
    auto const answers = [&] { // the server's heartbeats left out
        auto all = client.frames();
        std::erase_if(all, [](const Frame& f) { return f.opcode == raw(Opcode::heartbeat) && !f.is_reply(); });
        return all;
    };
    BOOST_REQUIRE(run_until([&] { return answers().size() >= 4 && statuses.size() == 1; }));
    run_for(50ms);
    auto frames = answers(); // Welcome, then the answers to requests 7, 8 and 9 (P0 first: sorted by id)
    BOOST_REQUIRE(frames.size() == 4u);
    std::sort(frames.begin() + 1, frames.end(),
              [](const Frame& a, const Frame& b) { return a.request_id < b.request_id; });
    BOOST_TEST(frames[1].request_id == 7u);
    BOOST_TEST(frames[1].is_error());
    auto const not_a_request = decode<msg::Error>(frames[1].payload);
    BOOST_REQUIRE(not_a_request.has_value());
    BOOST_TEST((not_a_request->code == Errc::protocol));
    BOOST_TEST(not_a_request->message == "ProcessStatus is a notification, not a request");
    BOOST_TEST(frames[2].request_id == 8u);
    BOOST_TEST(frames[2].is_error());
    BOOST_TEST(frames[2].opcode == raw(Opcode::heartbeat));
    BOOST_TEST(frames[3].request_id == 9u);
    BOOST_TEST(!frames[3].is_error());
    BOOST_TEST(hellos == 1); // only the right one
    BOOST_TEST(statuses.size() == 1u);
    BOOST_TEST(!server_closed.has_value());
    BOOST_TEST(!client.closed);
}

BOOST_FIXTURE_TEST_CASE(request_timeout_and_unknown_request, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    std::vector<Responder<msg::NodeHello>> never_answered;
    on_accept = [&](Connection& connection) {
        connection.on<msg::NodeHello>(
            [&](msg::NodeHello, Responder<msg::NodeHello> reply) { never_answered.push_back(reply); });
    };
    listen();
    auto const client = connect(client_options(), client_tls);
    BOOST_REQUIRE(client.has_value());

    std::optional<cm::expected<msg::NodeWelcome, Error>> ack;
    (*client)->request(
        msg::NodeHello{}, [&](cm::expected<msg::NodeWelcome, Error> result) { ack = std::move(result); }, 100ms);
    BOOST_REQUIRE(run_until([&] { return ack.has_value(); }));
    BOOST_REQUIRE(!ack->has_value());
    BOOST_TEST((ack->error().code == Errc::timeout));
    BOOST_TEST(never_answered.size() == 1u);

    std::optional<cm::expected<msg::Holder, Error>> unknown;
    (*client)->request(msg::HolderOf{1}, [&](cm::expected<msg::Holder, Error> result) { unknown = std::move(result); });
    BOOST_REQUIRE(run_until([&] { return unknown.has_value(); }));
    BOOST_REQUIRE(!unknown->has_value());
    BOOST_TEST((unknown->error().code == Errc::unknown_opcode));

    // The late reply of the first request is ignored, and the link is still fine.
    (void)never_answered.front().reply(msg::NodeWelcome{});
    run_for(50ms);
    BOOST_TEST(!client_closed.has_value());
}

BOOST_FIXTURE_TEST_CASE(heartbeats_keep_an_idle_link_open, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto const client = connect(client_options(), client_tls);
    BOOST_REQUIRE(client.has_value());
    run_for(400ms); // 20 heartbeat intervals, 4 times the silence limit
    BOOST_TEST(!client_closed.has_value());
    BOOST_TEST(!server_closed.has_value());
}

BOOST_FIXTURE_TEST_CASE(last_received_follows_the_heartbeats, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto const client = connect(client_options(), client_tls);
    BOOST_REQUIRE(client.has_value());
    BOOST_REQUIRE(run_until([&] { return !accepted.empty(); }));
    auto const first = (*client)->last_received();
    BOOST_TEST((first.time_since_epoch().count() != 0));
    run_for(100ms); // 5 heartbeat intervals
    auto const later = (*client)->last_received();
    BOOST_TEST((later > first));
    BOOST_TEST((std::chrono::steady_clock::now() - later < 100ms));
    BOOST_TEST((std::chrono::steady_clock::now() - accepted.front()->last_received() < 100ms));
}

BOOST_FIXTURE_TEST_CASE(a_silent_peer_is_dropped, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto hello = make_frame(raw(Opcode::hello), 0, 1, msg::Hello{protocol_version, "silent", "", ""});
    BOOST_REQUIRE(hello.has_value());
    auto& silent = raw_client();
    silent.start(listener->local_endpoint(), *hello); // Hello, then nothing: no heartbeat
    std::optional<std::chrono::steady_clock::time_point> heard;
    BOOST_REQUIRE(run_until([&] {
        if (!heard && !accepted.empty())
            heard = accepted.front()->last_received(); // the Hello: the last bytes it will ever send
        return server_closed.has_value();
    }, 2s));
    BOOST_REQUIRE(heard.has_value());
    BOOST_TEST((accepted.front()->last_received() == *heard));
    BOOST_TEST((server_closed->code == Errc::timeout));
    BOOST_TEST(accepted.size() == 1u);
    BOOST_TEST(!silent.received.empty()); // it got its Welcome
    BOOST_TEST(run_until([&] { return silent.closed; }));
}

BOOST_FIXTURE_TEST_CASE(garbage_before_authentication_is_refused, Link)
{
    listen();
    auto& garbage = raw_client();
    garbage.start(listener->local_endpoint(), std::vector<std::uint8_t>(64, 0xFF));
    BOOST_TEST(run_until([&] { return refused(Refusal::bad_handshake) && garbage.closed; }));
    BOOST_TEST(accepted.empty());
}

BOOST_FIXTURE_TEST_CASE(a_handshake_that_never_comes_times_out, Link)
{
    server_options.timing.handshake_timeout = 100ms;
    listen();
    tcp::socket plain{io}; // TCP only, never starts TLS
    bool connected = false;
    plain.async_connect(listener->local_endpoint(), [&](const boost::system::error_code& error) { connected = !error; });
    BOOST_REQUIRE(run_until([&] { return connected; }));
    BOOST_TEST(run_until([&] { return refused(Refusal::timeout); }));
}

BOOST_FIXTURE_TEST_CASE(a_stopped_listener_accepts_nothing, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    // Once stopped, the port is free: on a loaded machine another process may listen on it before the client comes
    // (seen once in 20 runs beside other suites), and the client then meets a stranger instead of a closed port. Such
    // an attempt proves nothing: tried again. It passes only on a refused connection.
    for (int attempt = 0; attempt < 5; ++attempt)
    {
        listen();
        auto options = client_options();
        options.timing.handshake_timeout = 4s; // Windows asks a closed port again for 2 s before it says so
        listener->stop();
        run_for(20ms);
        auto const start = std::chrono::steady_clock::now();
        auto const client = connect(options, client_tls);
        BOOST_REQUIRE(!client.has_value());
        BOOST_TEST_MESSAGE("a closed port was refused, or not, after " << std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - start) << ": " << client.error().message);
        BOOST_TEST(accepted.empty()); // ours let nobody in, whatever the client met
        if (client.error().code == Errc::connect_failed)
            return;
        // Not refused: the port must be someone else's now (ours, stopped, would leave it free).
        boost::system::error_code taken;
        asio::ip::tcp::acceptor probe{io};
        probe.open(asio::ip::tcp::v4(), taken);
        if (!taken)
            probe.bind({asio::ip::make_address("127.0.0.1"), options.port}, taken);
        BOOST_REQUIRE_MESSAGE(taken, "port " << options.port << " is free, yet the client was not refused: "
                                             << client.error().message);
        BOOST_TEST_MESSAGE("port " << options.port << " taken by another process meanwhile: again");
    }
    BOOST_FAIL("the port was taken by another process five times in a row");
}

// On Windows, the usual option of a server lets another program take its port without any error.
BOOST_FIXTURE_TEST_CASE(a_port_in_use_is_not_taken, Link)
{
    authority->pin(client_key.fingerprint(), PeerRole::node, "pc2");
    listen();
    auto const options = client_options();
    int strangers = 0;
    auto const second_at = [&](char const* address) {
        return Listener::listen(io.get_executor(), server_tls, {asio::ip::make_address(address), options.port}, authority,
                                server_options, [&](std::shared_ptr<Connection>) { ++strangers; });
    };
    BOOST_TEST(!second_at("127.0.0.1").has_value());
    auto const everywhere = second_at("0.0.0.0");
#ifdef __APPLE__
    // The system lets a program take all the addresses beside one that is taken. The clients of that one stay its own.
    BOOST_TEST(everywhere.has_value());
#else
    BOOST_TEST(!everywhere.has_value());
#endif
    BOOST_TEST(connect(options, client_tls).has_value());
    BOOST_REQUIRE(run_until([&] { return accepted.size() + static_cast<std::size_t>(strangers) == 1; }));
    BOOST_TEST(strangers == 0);
    if (everywhere)
        (*everywhere)->stop();
}

BOOST_FIXTURE_TEST_CASE(bad_arguments, Link)
{
    auto const no_authority = Listener::listen(io.get_executor(), server_tls, {asio::ip::make_address("127.0.0.1"), 0},
                                               nullptr, server_options, [](std::shared_ptr<Connection>) {});
    BOOST_REQUIRE(!no_authority.has_value());
    BOOST_TEST((no_authority.error().code == Errc::invalid_argument));
    ClientOptions options;
    auto const client = connect(options, client_tls);
    BOOST_REQUIRE(!client.has_value());
    BOOST_TEST((client.error().code == Errc::invalid_argument));
}

BOOST_AUTO_TEST_SUITE_END()
