// SPDX-License-Identifier: MIT
// One client connection to the login server, as a state machine without input/output: bytes received go in, bytes
// to send, timer orders and events come out. The network layer only moves bytes and runs the timer.
//
//   challenge ──0x00──► logon_proof ──0x01──► authenticated ◄──0x10 (realm list, repeatedly)
//       └─────0x02──► reconnect_proof ──0x03──┘
//   any step ──refusal with an answer──► refused ──client closes, any byte, refused_timeout──► closed
//
// A reconnect is refused by closing: no client can show a message there; it then asks for the password again, and that
// login says why.
//
// A refusal the client can show (bad proof, ban, build not accepted...) is answered and the connection left open:
// the client shows the message only if it reads the answer before the connection ends, and closes
// it itself once it has. Nothing more is accepted meanwhile: any byte (a second proof) closes it at once, and
// refused_timeout closes it if the client does not. A failure without an answer (malformed or out-of-state command,
// timeout) closes at once. An idle timer runs in every state; it is re-armed after each complete command, never by
// partial data (the first request has a shorter one, challenge_timeout: a real client sends it as soon as it is
// connected).
//
// Unknown accounts get a fake challenge (salt derived from a server secret and the name, so it is the same at every
// try) and then the same answer as a wrong password: nobody can test which accounts exist.
#pragma once

#include "login/protocol/Protocol.h"
#include "login/protocol/Sources.h"

#include <cm/crypto/Random.h>
#include <cm/crypto/Srp6.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace cm::login
{

struct LoginSettings
{
    // Derives the fake challenges of unknown accounts. Random and secret, one per installation, stable across
    // restarts (otherwise an unknown name would get a new salt after a restart).
    std::array<std::uint8_t, 32> server_secret{};
    // Rejects a client whose files do not match their fingerprint (ClientData.h). Builds without one pass.
    bool strict_version_check = false;
    // Idle timeout before authentication, re-armed at each step.
    std::chrono::seconds step_timeout{30};
    // The first step's (a real client sends its challenge at once): the shorter of this and step_timeout.
    std::chrono::seconds challenge_timeout{10};
    // Idle timeout once authenticated, re-armed at each realm list request.
    std::chrono::seconds authenticated_timeout{120};
    // How long a refused connection stays open for its client to read the answer (a real client closes it itself
    // once it has shown the message).
    std::chrono::seconds refused_timeout{5};
    // How long a session key allows a reconnect.
    std::chrono::seconds session_key_lifetime{std::chrono::hours{24}};
    // TOTP codes accepted before and after the current one (clock drift, typing time).
    std::uint32_t totp_window = 1;
    // Leaves offline realms out of the realm list instead of showing them offline.
    bool hide_offline_realms = false;
};

struct LoginServices
{
    AccountSource& accounts;
    RealmSource const& realms;
    SessionKeyStore& session_keys;
    Clock const& clock;
    crypto::RandomSource& random;
    LoginSettings const& settings;
};

enum class LoginState : std::uint8_t
{
    challenge,
    logon_proof,
    reconnect_proof,
    authenticated,
    refused, // the refusal answered, waiting for the client to close (LoginFailed already reported)
    closed,
};

enum class FailReason : std::uint8_t
{
    malformed,
    unexpected_command,
    timeout,
    ip_banned,
    unknown_account,
    ip_locked,
    broken_credentials,
    banned,
    suspended,
    unsupported_build,
    client_not_allowed, // the account is limited to other clients
    wrong_password,
    missing_second_factor,
    wrong_second_factor,
    used_second_factor, // the right code, a second time
    version_mismatch,
    no_session,          // reconnect without a valid session key
    wrong_session_proof, // reconnect with a wrong proof
    store_failure,
    internal_error,
};

// A full login or a reconnect succeeded: journal it (full logins), reset the failed-password counter.
struct LoginSucceeded
{
    std::uint32_t account_id = 0;
    std::string account;
    std::string ip;
    std::uint16_t build = 0;
    std::string os;
    std::string platform;
    std::string locale;
    bool reconnect = false;
};

// A wrong password for an existing account: count it, and ban per WrongPassPolicy.
struct WrongPassword
{
    std::uint32_t account_id = 0;
    std::string account;
    std::string ip;
};

// The login is refused for this reason (logs, supervision): one per connection at most. The connection is closed
// at once, or after its answer was read (LoginState::refused).
struct LoginFailed
{
    FailReason reason = FailReason::malformed;
    std::string account; // empty if not known yet
    std::string ip;
};

using LoginEvent = std::variant<LoginSucceeded, WrongPassword, LoginFailed>;

struct Output
{
    std::vector<std::uint8_t> send; // bytes to write, in order
    bool close = false;             // close the connection once `send` is written (never said for a refusal's answer)
    // (Re)arm the idle timer with this duration; when it fires, call LoginSession::timeout().
    std::optional<std::chrono::milliseconds> timer;
    std::vector<LoginEvent> events;
};

class LoginSession
{
public:
    // The services must outlive the session.
    LoginSession(LoginServices services, std::string peer_ip);

    // On accept: arms the first timer.
    [[nodiscard]] Output start();
    // Bytes received, in any chunks.
    [[nodiscard]] Output receive(std::span<const std::uint8_t> data);
    // The idle timer fired.
    [[nodiscard]] Output timeout();

    [[nodiscard]] LoginState state() const noexcept { return m_state; }

private:
    struct Refusal
    {
        FailReason reason;
        AuthResult result;
    };

    // Handles the packet at the start of `data`; returns the bytes it used, 0 when more are needed or on close.
    std::size_t handle_next(std::span<const std::uint8_t> data, Output& out);

    void on_logon_challenge(std::span<const std::uint8_t> frame, Output& out);
    void on_logon_proof(std::span<const std::uint8_t> frame, Output& out);
    void on_reconnect_challenge(std::span<const std::uint8_t> frame, Output& out);
    void on_reconnect_proof(std::span<const std::uint8_t> frame, Output& out);
    void on_realm_list(std::span<const std::uint8_t> frame, Output& out);

    // Reads the challenge, checks the IP and finds the account. False if it has failed (and closed).
    bool begin_challenge(std::span<const std::uint8_t> frame, Command command, Output& out);
    // Lock, credentials, bans: the checks of a full login, shared by the reconnect.
    [[nodiscard]] std::optional<Refusal> check_account(AccountRecord const& account, bool check_credentials) const;
    void send_challenge(crypto::srp6::Salt const& salt, crypto::srp6::Verifier const& verifier, Output& out);
    // The period of the code it holds (Unix time / 30 s); nothing when it is a wrong one.
    [[nodiscard]] std::optional<std::int64_t> check_second_factor(LogonProof const& proof) const;

    // Refuses the login: with an answer, sends it and waits in `refused`; without one, closes at once.
    void fail(Output& out, FailReason reason, std::vector<std::uint8_t> const& answer = {});
    void close(Output& out);
    void arm_timer(Output& out) const;
    [[nodiscard]] std::int64_t now() const noexcept { return m_services.clock.unix_now(); }

    LoginServices m_services;
    std::string m_peer_ip;
    LoginState m_state = LoginState::challenge;
    std::vector<std::uint8_t> m_buffer;

    ChallengeRequest m_request;
    std::string m_account_name;           // upper case, for the stores
    std::optional<AccountRecord> m_account; // empty for an unknown account (fake challenge)
    std::optional<crypto::srp6::Server> m_srp;
    std::uint8_t m_security_flags = 0;
    std::vector<std::uint8_t> m_totp_key;
    RandomBlock m_pin_salt{};
    RandomBlock m_reconnect_random{};
    std::optional<SessionKeyEntry> m_session; // reconnect: the key being proven
};

} // namespace cm::login
