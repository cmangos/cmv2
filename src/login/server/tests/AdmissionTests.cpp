// SPDX-License-Identifier: MIT
// The admission of the login port: the per-address limits alone (a manual clock), then the login
// server in this process (its own thread, port 0) with real sockets: the cap on logins in progress and its wait, the
// queue's bound, the per-address limits (clients bound to 127.0.0.2, .3... : other addresses), the timeouts of a slow
// or silent client, the "busy" answer a client understands, a refused login left open for its client to close.
#define BOOST_TEST_MODULE cm_login_admission
#include <boost/test/included/unit_test.hpp>

#include "Wire.h"
#include "login/protocol/testing/TestWorld.h"
#include "login/server/Admission.h"
#include "login/server/LoginServer.h"

#include <cm/log/Log.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/post.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace cm;
using namespace cm::login;
using namespace cm::login::test;
using namespace std::chrono_literals;

namespace asio = boost::asio;

namespace
{

// Another address of this machine. macOS has 127.0.0.1 only: the limits per address are then tested without a server alone.
std::string local_address(int last)
{
    return "127.0.0." + std::to_string(last);
}
bool only_one_local_address()
{
#ifdef __APPLE__
    BOOST_TEST_MESSAGE("not tested here: this system has one local address");
    return true;
#else
    return false;
#endif
}

// The login server on 127.0.0.1, port 0, its io_context on a thread of its own.
class Harness
{
public:
    explicit Harness(AdmissionSettings admission, std::chrono::seconds challenge_timeout = 10s,
        std::chrono::seconds step_timeout = 30s, std::chrono::seconds refused_timeout = 5s, std::uint32_t realms = 0)
        : m_admission(admission)
    {
        for (std::uint32_t i = 1; i <= realms; ++i)
        {
            RealmEntry realm;
            realm.id = i;
            realm.name = "Realm " + std::to_string(i);
            realm.address = "127.0.0.1:8085";
            realm.builds = {12340};
            realm.online = true;
            m_world.realms.add(std::move(realm));
        }
        m_world.settings.challenge_timeout = challenge_timeout;
        m_world.settings.step_timeout = step_timeout;
        m_world.settings.refused_timeout = refused_timeout;
        m_server = std::make_unique<LoginServer>(m_io, m_world.services(), m_admission, nullptr, m_log);
        auto const endpoint = m_server->listen("127.0.0.1", 0);
        BOOST_REQUIRE_MESSAGE(endpoint, (endpoint ? std::string{} : endpoint.error()));
        m_port = endpoint->port();
        m_thread = std::thread{[this] { m_io.run(); }};
    }
    Harness(Harness const&) = delete;
    Harness& operator=(Harness const&) = delete;
    ~Harness()
    {
        asio::post(m_io, [this] { m_server->stop(); });
        m_guard.reset();
        m_thread.join();
        m_server.reset();
    }

    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }

    // Read on the server's thread.
    [[nodiscard]] AdmissionCounters counters()
    {
        return on_server([this] { return m_server->admission_counters(); });
    }
    [[nodiscard]] AdmissionState state()
    {
        return on_server([this] { return m_server->admission_state(); });
    }
    [[nodiscard]] std::size_t open_connections()
    {
        return on_server([this] { return m_server->open_connections(); });
    }
    // Waits until `done(state())`, 5 s at most.
    [[nodiscard]] bool wait_for(std::function<bool(AdmissionState const&)> const& done)
    {
        auto const deadline = std::chrono::steady_clock::now() + 5s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (done(state()))
                return true;
            std::this_thread::sleep_for(5ms);
        }
        return false;
    }

private:
    template <typename F>
    auto on_server(F f) -> decltype(f())
    {
        std::promise<decltype(f())> promise;
        auto future = promise.get_future();
        asio::post(m_io, [&] { promise.set_value(f()); });
        return future.get();
    }

    TestWorld m_world;
    AdmissionSettings m_admission;
    cm::log::Log m_log;
    asio::io_context m_io{1};
    asio::executor_work_guard<asio::io_context::executor_type> m_guard{m_io.get_executor()};
    std::unique_ptr<LoginServer> m_server;
    std::uint16_t m_port = 0;
    std::thread m_thread;
};

// The answer to a logon challenge: the server's challenge, or its refusal.
std::optional<ChallengeAnswer> challenge(Wire& wire, std::uint64_t seed = 1)
{
    TestClient const client{8606, "player", "player", seed};
    if (!wire.send(client.logon_challenge()))
        return std::nullopt;
    return read_answer(wire, [](auto data) { return decode_challenge_answer(data); });
}

bool served(Wire& wire, std::uint64_t seed = 1)
{
    auto const answer = challenge(wire, seed);
    return answer && answer->result == AuthResult::success && answer->challenge.has_value();
}

// A login with a wrong password: true when its answer is the one the client shows ("not valid").
bool wrong_password(Wire& wire, std::uint64_t seed, std::vector<std::uint8_t>* proof_sent = nullptr)
{
    auto const answer = challenge(wire, seed);
    if (!answer || !answer->challenge)
        return false;
    TestClient client{8606, "player", "wrong", seed};
    auto const proof = client.logon_proof(*answer->challenge);
    if (!proof || !wire.send(*proof))
        return false;
    if (proof_sent != nullptr)
        *proof_sent = *proof;
    auto const bytes = wire.read_until([](auto data) { return data.size() >= 4; }, 5s);
    return bytes == std::vector<std::uint8_t>{0x01, static_cast<std::uint8_t>(AuthResult::unknown_account), 0, 0};
}

bool busy(Wire& wire, std::uint64_t seed = 1)
{
    auto const answer = challenge(wire, seed);
    return answer && answer->result == AuthResult::db_busy && wire.wait_closed(2s);
}

using Steady = std::chrono::steady_clock;
using Verdict = AddressLimits::Verdict;

Address v4(char const* text)
{
    return address_of(asio::ip::make_address(text));
}

} // namespace

BOOST_AUTO_TEST_SUITE(address_limits)

BOOST_AUTO_TEST_CASE(addresses_and_their_keys)
{
    BOOST_TEST(v4("203.0.113.7").key == "203.0.113.7");
    BOOST_TEST(!v4("203.0.113.7").loopback);
    BOOST_TEST(v4("127.0.0.2").loopback);
    BOOST_TEST(v4("::1").loopback);
    // IPv4-mapped: the IPv4 address.
    BOOST_TEST(v4("::ffff:203.0.113.7").key == "203.0.113.7");
    BOOST_TEST(v4("::ffff:127.0.0.1").loopback);
    // IPv6: the /64, whatever the rest.
    BOOST_TEST(v4("2001:db8:1:2:aaaa::1").key == "2001:db8:1:2::/64");
    BOOST_TEST(v4("2001:db8:1:2:bbbb:cccc:dddd:eeee").key == "2001:db8:1:2::/64");
    BOOST_TEST(v4("2001:db8:1:3::1").key == "2001:db8:1:3::/64");
}

BOOST_AUTO_TEST_CASE(connections_at_once_per_address)
{
    AdmissionSettings const settings{.max_per_address = 2, .per_address_per_minute = 0, .exempt_loopback = false};
    AddressLimits limits;
    auto const now = Steady::now();
    auto const a = v4("203.0.113.7");
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::pass));
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::pass));
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::too_many));
    BOOST_TEST((limits.arrive(v4("203.0.113.8"), now, settings) == Verdict::pass)); // another address
    limits.leave(a);
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::pass));
    BOOST_TEST(limits.open(a.key) == 2u);
    // The loopback: counted like any other unless exempt.
    BOOST_TEST((limits.arrive(v4("127.0.0.1"), now, settings) == Verdict::pass));
    AdmissionSettings exempt = settings;
    exempt.exempt_loopback = true;
    for (int i = 0; i < 10; ++i)
        BOOST_TEST((limits.arrive(v4("127.0.0.1"), now, exempt) == Verdict::exempt));
}

BOOST_AUTO_TEST_CASE(new_connections_per_minute_per_address)
{
    AdmissionSettings const settings{.max_per_address = 0, .per_address_per_minute = 6, .exempt_loopback = false};
    AddressLimits limits;
    auto now = Steady::now();
    auto const a = v4("2001:db8::1");
    // A burst of 6, then one every 10 s.
    for (int i = 0; i < 6; ++i)
    {
        BOOST_TEST((limits.arrive(a, now, settings) == Verdict::pass));
        limits.leave(a);
    }
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::too_fast));
    BOOST_TEST((limits.arrive(v4("2001:db8::2"), now, settings) == Verdict::too_fast)); // the same /64
    BOOST_TEST((limits.arrive(v4("2001:db8:0:1::1"), now, settings) == Verdict::pass));
    now += 9s;
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::too_fast));
    now += 2s;
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::pass));
    limits.leave(a);
    BOOST_TEST((limits.arrive(a, now, settings) == Verdict::too_fast));

    // Forgotten once its bucket is full again and nothing is open.
    BOOST_TEST(limits.tracked() == 2u);
    limits.prune(now + 30s, settings);
    BOOST_TEST(limits.tracked() == 2u); // its bucket is not full yet; the second /64 has a connection open
    limits.prune(now + 61s, settings);
    BOOST_TEST(limits.tracked() == 1u);
    limits.leave(v4("2001:db8:0:1::1"));
    limits.prune(now + 61s, settings);
    BOOST_TEST(limits.tracked() == 0u);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(login_port)

// Beyond max_pending logins in progress, a connection waits queue_wait for a place: served if one frees, otherwise
// answered "busy" and closed.
BOOST_AUTO_TEST_CASE(logins_in_progress_are_capped_and_the_next_one_waits)
{
    Harness server{AdmissionSettings{.max_pending = 2, .queue_wait = 400ms}};
    auto first = std::make_unique<Wire>(server.port());
    Wire second{server.port()};
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.pending == 2; }));

    // No place within 400 ms: "busy".
    Wire third{server.port()};
    auto const start = Steady::now();
    BOOST_TEST(busy(third));
    auto const waited = Steady::now() - start;
    BOOST_TEST(waited >= 350ms);
    BOOST_TEST(waited < 3s);

    // A place frees while it waits: served.
    Wire fourth{server.port()};
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.waiting == 1; }));
    first.reset();
    BOOST_TEST(served(fourth));

    auto const counters = server.counters();
    BOOST_TEST(counters.served == 3u);
    BOOST_TEST(counters.waited == 1u);
    BOOST_TEST(counters.refused_busy == 1u);
    BOOST_TEST(counters.peak_pending == 2u);
    BOOST_TEST(counters.peak_waiting == 1u);
    BOOST_TEST(counters.refused_address + counters.refused_rate == 0u);
}

// At most waiting_per_pending x max_pending wait; the next one is refused at once.
BOOST_AUTO_TEST_CASE(a_full_queue_refuses_at_once)
{
    Harness server{AdmissionSettings{.max_pending = 1, .queue_wait = 10s}};
    Wire holder{server.port()};
    std::vector<Wire> waiting;
    for (std::size_t i = 0; i < waiting_per_pending; ++i)
        waiting.emplace_back(server.port());
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.pending == 1 && state.waiting == 8; }));
    Wire extra{server.port()};
    auto const start = Steady::now();
    BOOST_TEST(busy(extra));
    BOOST_TEST((Steady::now() - start < 2s)); // not after the 10 s of the queue
    BOOST_TEST(server.counters().refused_busy == 1u);
    BOOST_TEST(server.counters().peak_waiting == waiting_per_pending);
}

// One address cannot take every place: max_per_address at once, the others still served.
BOOST_AUTO_TEST_CASE(connections_at_once_from_one_address_are_capped)
{
    if (only_one_local_address())
        return;
    Harness server{AdmissionSettings{
        .max_pending = 100, .max_per_address = 2, .per_address_per_minute = 0, .exempt_loopback = false}};
    auto a1 = std::make_unique<Wire>(server.port(), local_address(2));
    Wire a2{server.port(), local_address(2)};
    BOOST_REQUIRE(a1->connected() && a2.connected());
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.pending == 2; }));

    Wire a3{server.port(), local_address(2)};
    BOOST_TEST(busy(a3));
    Wire b1{server.port(), local_address(3)};
    BOOST_TEST(served(b1));

    // One of them leaves: room again for its address.
    a1.reset();
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.pending == 2; })); // a2, b1
    Wire a4{server.port(), local_address(2)};
    BOOST_TEST(served(a4));

    auto const counters = server.counters();
    BOOST_TEST(counters.refused_address == 1u);
    BOOST_TEST(counters.refused_busy + counters.refused_rate == 0u);
}

// New connections per minute from one address: a burst of as many, then refused; the reconnect is
// closed without an answer.
BOOST_AUTO_TEST_CASE(new_connections_from_one_address_are_rate_limited)
{
    if (only_one_local_address())
        return;
    Harness server{AdmissionSettings{
        .max_pending = 100, .max_per_address = 0, .per_address_per_minute = 3, .exempt_loopback = false}};
    for (std::uint64_t i = 0; i < 3; ++i)
    {
        Wire wire{server.port(), local_address(4)};
        BOOST_TEST(served(wire, i + 1));
    }
    Wire refused{server.port(), local_address(4)};
    BOOST_TEST(busy(refused));

    Wire reconnect{server.port(), local_address(4)};
    TestClient const client{8606, "player", "player"};
    BOOST_REQUIRE(reconnect.send(client.reconnect_challenge()));
    std::vector<std::uint8_t> answer;
    BOOST_TEST(reconnect.wait_closed(3s, &answer));
    BOOST_TEST(answer.empty()); // no client reads a refusal there: it would wait for the rest of a challenge

    Wire other{server.port(), local_address(5)};
    BOOST_TEST(served(other));
    // The loopback's own address, exempt by default: not limited (here exempt_loopback = false, so it counts too).
    BOOST_TEST(server.counters().refused_rate == 2u);
}

// A client that does not move on is closed: silent or slow (a partial request) at its first request after
// challenge_timeout, and after step_timeout at the next steps; each one counted as slow.
BOOST_AUTO_TEST_CASE(slow_and_silent_clients_are_closed)
{
    Harness server{AdmissionSettings{}, 1s, 2s};
    auto const start = Steady::now();
    Wire silent{server.port()};
    Wire slow{server.port()};
    TestClient const client{8606, "player", "player"};
    auto const request = client.logon_challenge();
    BOOST_REQUIRE(slow.send(std::span{request}.first(5))); // a partial request: never completed
    Wire stalled{server.port()};
    BOOST_REQUIRE(served(stalled)); // its challenge answered, then no proof

    BOOST_TEST(silent.wait_closed(5s));
    BOOST_TEST(slow.wait_closed(5s));
    auto const first_two = Steady::now() - start;
    BOOST_TEST(first_two >= 900ms);
    BOOST_TEST(first_two < 2500ms);
    BOOST_TEST(stalled.wait_closed(5s));
    auto const third = Steady::now() - start;
    BOOST_TEST(third >= 1900ms); // 2 s after its challenge
    BOOST_TEST(third < 4500ms);

    BOOST_TEST(server.counters().closed_slow == 3u);
    BOOST_TEST(server.counters().closed_idle == 0u);
    BOOST_REQUIRE(server.wait_for([](auto const& state) { return state.pending == 0; }));
}

// A client that asks for the realms again and again and reads no answer is not read either: its answers would fill the memory of the
// server. One that only reads late gets them all.
BOOST_AUTO_TEST_CASE(who_reads_no_answer_is_not_read_either)
{
    Harness server{AdmissionSettings{}, 10s, 30s, 5s, 200};
    TestClient client{12340, "player", "player"};
    auto const request = TestClient::realm_list_request();
    std::size_t one_answer = 0;
    {
        Wire late{server.port()};
        BOOST_TEST_REQUIRE(tcp_login(late, client).in(client));
        BOOST_REQUIRE(late.send(request));
        one_answer = late.read_until([&](auto data) { return decode_realm_list(data, client.family()).has_value(); }).size();
        for (int i = 0; i < 5; ++i)
            BOOST_TEST(late.send(request));
        std::this_thread::sleep_for(100ms);
        BOOST_TEST(late.read_until([&](auto data) { return data.size() >= 5 * one_answer; }).size() == 5 * one_answer);
        BOOST_TEST(realm_list(late, client).has_value());
    }
    BOOST_TEST_REQUIRE(one_answer > 5'000U);

    Wire wire{server.port()};
    TestClient other{12340, "player", "player", 2};
    BOOST_TEST_REQUIRE(tcp_login(wire, other).in(other));
    wire.send_at_once();
    Bytes some; // little at once: more than a client ever sends in one go is refused
    for (int i = 0; i < 20; ++i)
        some.insert(some.end(), request.begin(), request.end());
    constexpr std::size_t times = 1'000;
    for (std::size_t i = 0; i < times && wire.send(some); ++i)
        std::this_thread::sleep_for(1ms);
    std::size_t came = 0; // what the system kept for the two ends, a few MB, and no more
    while (true)
    {
        auto const more = wire.read_until([](auto data) { return !data.empty(); }, 2s);
        if (more.empty())
            break;
        came += more.size();
    }
    BOOST_TEST_MESSAGE("answered to who read nothing: " << came << " bytes of " << times * 20 * one_answer);
    BOOST_TEST(came < times * 20 * one_answer / 4);
}

// A refused login keeps its connection for its client to read the answer (closed at once, the client may show
// "Disconnected" instead): the client closes it, or refused_timeout does; a second proof closes it without an answer.
// Its place is given back at once, and it is never counted as slow.
BOOST_AUTO_TEST_CASE(refused_logins_wait_for_their_client)
{
    Harness server{AdmissionSettings{.max_pending = 1}, 10s, 30s, 3s};

    Wire silent{server.port()};
    BOOST_REQUIRE(wrong_password(silent, 1));
    auto const refused_at = Steady::now();
    BOOST_TEST(server.state().pending == 0u); // its place already given back
    BOOST_TEST(!silent.wait_closed(300ms));   // still open after its answer

    // The client closes: so does the server, long before refused_timeout.
    auto leaving = std::make_unique<Wire>(server.port());
    BOOST_REQUIRE(wrong_password(*leaving, 2));
    BOOST_TEST(server.open_connections() == 2u);
    auto const left_at = Steady::now();
    leaving.reset();
    BOOST_TEST(server.wait_for([&](auto const&) { return server.open_connections() == 1; }));
    auto const closing = Steady::now() - left_at;
    BOOST_TEST(closing < 1500ms);

    // A second proof on the same connection: closed, nothing answered.
    Wire again{server.port()};
    std::vector<std::uint8_t> proof;
    BOOST_REQUIRE(wrong_password(again, 3, &proof));
    BOOST_REQUIRE(again.send(proof));
    std::vector<std::uint8_t> rest;
    auto const sent_at = Steady::now();
    BOOST_TEST(again.wait_closed(5s, &rest));
    BOOST_TEST(rest.empty());
    auto const closed_after = Steady::now() - sent_at;
    BOOST_TEST(closed_after < 1500ms);

    // The silent one: closed by refused_timeout.
    BOOST_TEST(silent.wait_closed(6s));
    auto const waited = Steady::now() - refused_at;
    BOOST_TEST(waited >= 2500ms);
    BOOST_TEST(waited < 6s);

    BOOST_TEST(server.counters().closed_slow == 0u);
    BOOST_TEST(server.counters().closed_idle == 0u);
    BOOST_TEST(server.wait_for([&](auto const&) { return server.open_connections() == 0; }));
}

BOOST_AUTO_TEST_SUITE_END()
