// SPDX-License-Identifier: MIT
// A game client's connection, seen from a test: it waits, but never for ever. And a login through it.
#pragma once

#include "login/protocol/testing/TestClient.h"

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::login::test
{

using namespace std::chrono_literals;
using Bytes = std::vector<std::uint8_t>;

class Wire
{
public:
    // `from`: another address of this machine (127.0.0.2...), for the limits per address.
    explicit Wire(std::uint16_t port, std::string const& from = {}) : m_state(std::make_unique<State>())
    {
        namespace ip = boost::asio::ip;
        auto& socket = m_state->socket;
        boost::system::error_code error;
        socket.open(ip::tcp::v4(), error);
        if (!error && !from.empty())
            socket.bind({ip::make_address(from), 0}, error);
        if (!error)
            socket.connect({ip::address_v4::loopback(), port}, error);
        m_state->closed = m_state->failed = static_cast<bool>(error);
    }

    [[nodiscard]] bool connected() const { return !m_state->failed; }
    bool send(std::span<const std::uint8_t> bytes)
    {
        boost::system::error_code error;
        boost::asio::write(m_state->socket, boost::asio::buffer(bytes.data(), bytes.size()), error);
        return !error;
    }
    // Reads until `complete` accepts what came, the server closes, or the time is over. What came.
    Bytes read_until(std::function<bool(std::span<const std::uint8_t>)> const& complete, std::chrono::milliseconds timeout = 10s)
    {
        auto const until = std::chrono::steady_clock::now() + timeout;
        Bytes out;
        while (!complete(out) && !m_state->closed && std::chrono::steady_clock::now() < until)
        {
            m_state->read_some(until);
            out.insert(out.end(), m_state->received.begin(), m_state->received.end());
            m_state->received.clear();
        }
        return out;
    }
    // Whether the server closes within this time; what still came goes to `rest`.
    bool wait_closed(std::chrono::milliseconds timeout, Bytes* rest = nullptr)
    {
        auto const came = read_until([](auto) { return false; }, timeout);
        if (rest != nullptr)
            *rest = came;
        return m_state->closed;
    }
    // Each send leaves at once, not put together with the next one.
    void send_at_once()
    {
        boost::system::error_code error;
        m_state->socket.set_option(boost::asio::ip::tcp::no_delay{true}, error);
    }
    // Closed without the usual goodbye: thousands of them would hold every port of the machine for a minute.
    void reset_on_close()
    {
        boost::system::error_code error;
        m_state->socket.set_option(boost::asio::socket_base::linger{true, 0}, error);
    }

private:
    struct State
    {
        std::array<std::uint8_t, 4096> buffer{}; // before the socket: a read may still write in it as that one closes
        Bytes received;
        bool reading = false;
        bool closed = false;
        bool failed = false;
        boost::asio::io_context io;
        boost::asio::ip::tcp::socket socket{io};

        void read_some(std::chrono::steady_clock::time_point until)
        {
            if (!reading)
            {
                reading = true;
                socket.async_read_some(boost::asio::buffer(buffer), [this](boost::system::error_code const& error, std::size_t size) {
                    reading = false;
                    closed = static_cast<bool>(error);
                    received.insert(received.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size));
                });
            }
            io.restart();
            io.run_one_until(until);
        }
    };
    std::unique_ptr<State> m_state;
};

// How far a login went.
struct TcpLogin
{
    std::optional<ChallengeAnswer> challenge;
    std::optional<ProofAnswer> proof;

    [[nodiscard]] bool in(TestClient const& client) const
    {
        return proof && proof->result == AuthResult::success && proof->server_proof && client.check_server_proof(*proof->server_proof);
    }
    // The last thing the server said; nothing when it said nothing that can be read.
    [[nodiscard]] std::optional<AuthResult> answer() const
    {
        if (proof)
            return proof->result;
        return challenge ? std::optional{challenge->result} : std::nullopt;
    }
};

// Reads until `decode` understands it; nothing when it never does.
template <class Decode>
auto read_answer(Wire& wire, Decode decode) -> std::optional<typename decltype(decode(std::span<const std::uint8_t>{}))::value_type>
{
    auto const bytes = wire.read_until([&](std::span<const std::uint8_t> data) { return decode(data).has_value(); });
    auto answer = decode(bytes);
    if (!answer)
        return std::nullopt;
    return std::move(*answer);
}

inline TcpLogin tcp_login(Wire& wire, TestClient& client, ProofOptions const& options = {})
{
    TcpLogin out;
    if (!wire.connected() || !wire.send(client.logon_challenge()))
        return out;
    out.challenge = read_answer(wire, [](auto data) { return decode_challenge_answer(data); });
    if (!out.challenge || !out.challenge->challenge)
        return out;
    auto const proof = client.logon_proof(*out.challenge->challenge, options);
    if (proof && wire.send(*proof))
        out.proof = read_answer(wire, [&](auto data) { return decode_proof_answer(data, client.build()); });
    return out;
}

inline std::optional<ParsedRealmList> realm_list(Wire& wire, TestClient const& client)
{
    if (!wire.send(TestClient::realm_list_request()))
        return std::nullopt;
    return read_answer(wire, [&](auto data) { return decode_realm_list(data, client.family()); });
}

} // namespace cm::login::test
