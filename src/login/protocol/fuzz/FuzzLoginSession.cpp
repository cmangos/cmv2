// SPDX-License-Identifier: MIT
// The login state machine driven by the fuzzer, from any state: the first bytes choose a build, an account and how
// far a real client goes first (nothing, the challenge, a full login, a reconnect challenge); the rest is delivered
// in chunks of fuzzer-chosen sizes, with timeouts mixed in.
//
// Invariants: nothing crashes; once the session has said `close`, or has answered a refusal and waits for the client
// to close (`refused`), it never sends or reports anything again; a refused session always has its timer; the state
// is `closed` exactly when `close` was said; one failure reported at most; answers stay small.
#include "login/protocol/testing/TestWorld.h"

#include <cm/bytes/Reader.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>

using namespace cm::login;
using namespace cm::login::test;

namespace
{

TestWorld& world()
{
    static TestWorld instance = [] {
        TestWorld w;
        (void)w.accounts.create(4, "secure", "secure", w.random);
        w.account(4).totp_secret = totp_secret;
        return w;
    }();
    return instance;
}

class Checker
{
public:
    explicit Checker(LoginSession const& session) : m_session(session) {}

    void operator()(Output const& out)
    {
        if ((m_closed || m_refused) && (!out.send.empty() || !out.events.empty()))
            __builtin_trap();
        if (out.close)
            m_closed = true;
        if (m_closed != (m_session.state() == LoginState::closed))
            __builtin_trap();
        if (m_session.state() == LoginState::refused)
        {
            if (!out.timer)
                __builtin_trap();
            m_refused = true;
        }
        for (auto const& event : out.events)
        {
            if (std::holds_alternative<LoginFailed>(event) && ++m_failures > 1)
                __builtin_trap();
        }
        if (out.send.size() > 70'000)
            __builtin_trap();
    }

private:
    LoginSession const& m_session;
    bool m_closed = false;
    bool m_refused = false;
    int m_failures = 0;
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    auto& w = world();
    w.random = cm::crypto::SeededRandom{1};
    w.session_keys = MemorySessionKeys{};
    w.realms = MemoryRealms{};
    w.realms.add(RealmEntry{1, "Realm", "127.0.0.1:8085", 1, 0, 1, 0, 0.0f, {5875, 8606}, true});

    cm::bytes::Reader r{std::span<const std::uint8_t>{data, size}};
    auto const mode = r.u8() % 4;
    constexpr std::array<std::uint16_t, 7> builds{5875, 6005, 6141, 8606, 12340, 7000, 20000};
    constexpr std::array<char const*, 3> names{"player", "nobody", "secure"};
    auto const build = builds[r.u8() % builds.size()];
    std::string const name = names[r.u8() % names.size()];
    if (!r.ok())
        return 0;

    TestClient client{build, name, name, 7};
    ProofOptions options;
    options.second_factor = w.code();

    if (mode == 3)
    {
        // A first login gives the account a session key to reconnect with.
        LoginSession first{w.services(), test_ip};
        (void)run_login(first, client, options);
    }

    LoginSession session{w.services(), test_ip};
    Checker check{session};
    check(session.start());

    if (mode == 1 || mode == 2)
    {
        auto const challenge = session.receive(client.logon_challenge());
        check(challenge);
        auto const answer = decode_challenge_answer(challenge.send);
        auto const server_challenge = answer ? answer->challenge : std::nullopt;
        if (mode == 2 && server_challenge)
        {
            if (auto const proof = client.logon_proof(*server_challenge, options))
                check(session.receive(*proof));
        }
    }
    else if (mode == 3)
    {
        check(session.receive(client.reconnect_challenge()));
    }

    while (r.ok() && !r.at_end())
    {
        auto const chunk = r.u8();
        if (chunk == 0)
        {
            check(session.timeout());
            continue;
        }
        auto const bytes = r.bytes(std::min<std::size_t>(chunk, r.remaining()));
        check(session.receive(bytes));
    }
    return 0;
}
