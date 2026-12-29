// SPDX-License-Identifier: MIT
#include "login/protocol/LoginSession.h"
#include "login/protocol/Builds.h"
#include "login/protocol/ClientData.h"
#include "login/protocol/RealmList.h"

#include <cm/crypto/Error.h>
#include <cm/crypto/Hmac.h>
#include <cm/crypto/Totp.h>

#include <algorithm>
#include <utility>

namespace cm::login
{

namespace
{

// More than any valid packet: a client that sends this much without completing one is not a client.
constexpr std::size_t max_buffered = 1024;
constexpr std::uint32_t totp_step = 30;
constexpr unsigned totp_digits = 6;

// 32 bytes derived from the server secret, a tag and the account name: the salt and verifier of a fake challenge.
cm::expected<std::array<std::uint8_t, 32>, crypto::CryptoError> derive_from_secret(
    std::span<const std::uint8_t> secret, std::uint8_t tag, std::string_view name)
{
    std::array<std::uint8_t, 32> out{};
    std::size_t filled = 0;
    for (std::uint8_t block = 0; filled < out.size(); ++block)
    {
        std::array<std::uint8_t, 2> const prefix{tag, block};
        auto const mac = crypto::hmac_sha1(secret, {prefix, crypto::text_bytes(name)});
        if (!mac)
            return cm::unexpected(mac.error());
        auto const chunk = std::min(mac->size(), out.size() - filled);
        std::copy_n(mac->begin(), chunk, out.begin() + static_cast<std::ptrdiff_t>(filled));
        filled += chunk;
    }
    return out;
}

void append(Output& out, std::vector<std::uint8_t> const& bytes)
{
    out.send.insert(out.send.end(), bytes.begin(), bytes.end());
}

} // namespace

LoginSession::LoginSession(LoginServices services, std::string peer_ip)
    : m_services(services), m_peer_ip(std::move(peer_ip))
{
}

Output LoginSession::start()
{
    Output out;
    if (m_state == LoginState::closed)
        out.close = true;
    else
        arm_timer(out);
    return out;
}

Output LoginSession::receive(std::span<const std::uint8_t> data)
{
    Output out;
    if (m_state == LoginState::closed || m_state == LoginState::refused)
    {
        // Refused: the client had its answer; whatever it sends now (a second proof...) is not read.
        close(out);
        return out;
    }
    if (data.size() > max_buffered - m_buffer.size())
    {
        fail(out, FailReason::malformed);
        return out;
    }
    m_buffer.insert(m_buffer.end(), data.begin(), data.end());

    std::size_t used = 0;
    while (m_state != LoginState::closed && used < m_buffer.size())
    {
        auto const consumed = handle_next(std::span<const std::uint8_t>{m_buffer}.subspan(used), out);
        if (consumed == 0)
            break;
        used += consumed;
    }
    if (m_state == LoginState::closed)
        m_buffer.clear();
    else
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(used));
    return out;
}

Output LoginSession::timeout()
{
    Output out;
    if (m_state == LoginState::closed || m_state == LoginState::refused)
        close(out); // a refused client that did not close: its failure is already reported
    else
        fail(out, FailReason::timeout);
    return out;
}

std::size_t LoginSession::handle_next(std::span<const std::uint8_t> data, Output& out)
{
    auto const command = data.front();
    auto const fail_frame = [&](ParseError error) {
        fail(out, error == ParseError::unexpected_command ? FailReason::unexpected_command : FailReason::malformed);
        return std::size_t{0};
    };

    cm::expected<std::size_t, ParseError> size = 0;
    switch (m_state)
    {
    case LoginState::challenge:
        size = challenge_frame_size(data);
        break;
    case LoginState::logon_proof:
        size = logon_proof_frame_size(data, family_of(m_request.build));
        break;
    case LoginState::reconnect_proof:
        if (command != static_cast<std::uint8_t>(Command::reconnect_proof))
            return fail_frame(ParseError::unexpected_command);
        size = data.size() < reconnect_proof_size ? 0 : reconnect_proof_size;
        break;
    case LoginState::authenticated:
        if (command != static_cast<std::uint8_t>(Command::realm_list))
            return fail_frame(ParseError::unexpected_command);
        size = data.size() < realm_list_request_size ? 0 : realm_list_request_size;
        break;
    case LoginState::refused: // bytes after the refused command, in the same read
        close(out);
        return 0;
    case LoginState::closed:
        return 0;
    }
    if (!size)
        return fail_frame(size.error());
    if (*size == 0)
        return 0;
    if (*size > data.size())
    {
        fail(out, FailReason::internal_error); // a sizer bug must never become a read out of bounds
        return 0;
    }

    auto const frame = data.first(*size);
    switch (static_cast<Command>(command))
    {
    case Command::logon_challenge:
        on_logon_challenge(frame, out);
        break;
    case Command::logon_proof:
        on_logon_proof(frame, out);
        break;
    case Command::reconnect_challenge:
        on_reconnect_challenge(frame, out);
        break;
    case Command::reconnect_proof:
        on_reconnect_proof(frame, out);
        break;
    case Command::realm_list:
        on_realm_list(frame, out);
        break;
    }
    if (m_state != LoginState::closed)
        arm_timer(out);
    return *size;
}

bool LoginSession::begin_challenge(std::span<const std::uint8_t> frame, Command command, Output& out)
{
    auto const failure = [command](AuthResult result) {
        return command == Command::logon_challenge ? encode_challenge_failure(result) : std::vector<std::uint8_t>{};
    };

    auto request = parse_challenge(frame);
    if (!request || request->command != command)
    {
        fail(out, FailReason::malformed);
        return false;
    }
    m_request = std::move(*request);
    m_account_name = crypto::srp6::upper_latin(m_request.identity);

    auto const ip_banned = m_services.accounts.is_ip_banned(m_peer_ip, now());
    if (!ip_banned)
    {
        fail(out, FailReason::store_failure, failure(AuthResult::db_busy));
        return false;
    }
    if (*ip_banned)
    {
        fail(out, FailReason::ip_banned, failure(AuthResult::no_access));
        return false;
    }

    auto found = m_services.accounts.find_account(m_account_name, now());
    if (!found)
    {
        fail(out, FailReason::store_failure, failure(AuthResult::db_busy));
        return false;
    }
    m_account = std::move(*found);
    if (m_account && m_account->deleted)
        m_account.reset(); // said to be unknown, as one that never was
    return true;
}

std::optional<LoginSession::Refusal> LoginSession::check_account(
    AccountRecord const& account, bool check_credentials) const
{
    if (account.ip_locked && account.locked_ip != m_peer_ip)
        return Refusal{FailReason::ip_locked, AuthResult::suspended};
    if (check_credentials && !account.credentials_valid)
        return Refusal{FailReason::broken_credentials, AuthResult::no_access};

    auto const time = now();
    bool suspended = false;
    for (auto const& ban : account.bans)
    {
        if (!ban.expires_at)
            return Refusal{FailReason::banned, AuthResult::banned};
        if (*ban.expires_at > time)
            suspended = true;
    }
    if (suspended)
        return Refusal{FailReason::suspended, AuthResult::suspended};
    return std::nullopt;
}

void LoginSession::on_logon_challenge(std::span<const std::uint8_t> frame, Output& out)
{
    if (!begin_challenge(frame, Command::logon_challenge, out))
        return;

    m_security_flags = 0;
    if (!m_account)
    {
        // Unknown account: a challenge like any other, the same at every try, that no password can pass.
        auto const salt = derive_from_secret(m_services.settings.server_secret, 'S', m_account_name);
        auto const verifier = derive_from_secret(m_services.settings.server_secret, 'V', m_account_name);
        if (!salt || !verifier)
            return fail(out, FailReason::internal_error, encode_challenge_failure(AuthResult::db_busy));
        return send_challenge(*salt, *verifier, out);
    }

    if (auto const refusal = check_account(*m_account, true))
        return fail(out, refusal->reason, encode_challenge_failure(refusal->result));

    if (!m_account->totp_secret.empty())
    {
        auto key = crypto::base32_decode(m_account->totp_secret);
        if (!key)
            return fail(out, FailReason::broken_credentials, encode_challenge_failure(AuthResult::no_access));
        m_totp_key = std::move(*key);
        // A build that is not accepted gets no prompt: its proof is rejected before the second factor.
        if (find_accepted_build(m_request.build))
        {
            if (family_of(m_request.build) == ClientFamily::classic)
                m_security_flags = security_flag::pin;
            else if (m_request.build >= first_authenticator_build)
                m_security_flags = security_flag::authenticator;
        }
    }
    send_challenge(m_account->salt, m_account->verifier, out);
}

void LoginSession::send_challenge(crypto::srp6::Salt const& salt, crypto::srp6::Verifier const& verifier, Output& out)
{
    auto const private_key = crypto::random_array<crypto::srp6::private_key_size>(m_services.random);
    if (!private_key)
        return fail(out, FailReason::internal_error, encode_challenge_failure(AuthResult::db_busy));
    auto server = crypto::srp6::Server::start(salt, verifier, *private_key);
    if (!server)
        return fail(out, FailReason::internal_error, encode_challenge_failure(AuthResult::db_busy));

    ChallengeReply reply;
    reply.server_public_key = server->public_key();
    reply.salt = salt;
    reply.security_flags = m_security_flags;
    if ((m_security_flags & security_flag::pin) != 0)
    {
        auto const pin_salt = crypto::random_array<random_block_size>(m_services.random);
        if (!pin_salt)
            return fail(out, FailReason::internal_error, encode_challenge_failure(AuthResult::db_busy));
        m_pin_salt = *pin_salt;
        reply.pin_salt = m_pin_salt;
        reply.pin_grid_seed = 0; // digits in order: the PIN typed is the TOTP code itself
    }
    m_srp = std::move(*server);
    append(out, encode_challenge_reply(reply));
    m_state = LoginState::logon_proof;
}

void LoginSession::on_logon_proof(std::span<const std::uint8_t> frame, Output& out)
{
    auto const build = m_request.build;
    auto const family = family_of(build);
    auto const proof = parse_logon_proof(frame, family);
    if (!proof)
        return fail(out, FailReason::malformed);
    if (!find_accepted_build(build))
        return fail(out, FailReason::unsupported_build, encode_build_rejected());
    if (!m_srp)
        return fail(out, FailReason::internal_error);

    auto const wrong = encode_proof_failure(build, AuthResult::unknown_account);
    auto const session_key = m_srp->verify(m_request.identity, proof->client_public_key, proof->client_proof);
    if (!session_key)
    {
        if (session_key.error() == crypto::CryptoError::invalid_key)
            return fail(out, FailReason::malformed);
        if (session_key.error() != crypto::CryptoError::proof_mismatch)
            return fail(out, FailReason::internal_error, encode_proof_failure(build, AuthResult::db_busy));
        if (!m_account)
            return fail(out, FailReason::unknown_account, wrong);
        out.events.emplace_back(WrongPassword{m_account->id, m_account_name, m_peer_ip});
        return fail(out, FailReason::wrong_password, wrong);
    }
    if (!m_account)
        return fail(out, FailReason::unknown_account, wrong); // no password can pass a fake challenge; never trust one

    if (!m_totp_key.empty())
    {
        bool const given = ((m_security_flags & security_flag::pin) != 0 && proof->pin) ||
            ((m_security_flags & security_flag::authenticator) != 0 && proof->authenticator_code);
        if (!given)
            return fail(out, FailReason::missing_second_factor, wrong);
        auto const step = check_second_factor(*proof);
        if (!step)
        {
            // Counted as a wrong password is: six digits are soon found by who may try for ever.
            out.events.emplace_back(WrongPassword{m_account->id, m_account_name, m_peer_ip});
            return fail(out, FailReason::wrong_second_factor, wrong);
        }
        // Not counted: it is no guess, most often a player who comes back at once. The next code is there in 30 s.
        if (!m_services.accounts.use_code(m_account->id, *step))
            return fail(out, FailReason::used_second_factor, wrong);
    }
    // Only now: before, anyone could learn which accounts exist and what they are limited to.
    if (!m_account->clients.allows_build(build))
        return fail(out, FailReason::client_not_allowed, encode_proof_version_invalid());

    if (m_services.settings.strict_version_check)
    {
        if (auto const fingerprint = find_fingerprint(build, m_request.os))
        {
            auto const expected = version_proof_hash(proof->client_public_key, *fingerprint);
            if (!expected || !crypto::equal_constant_time(*expected, proof->version_proof))
                return fail(out, FailReason::version_mismatch, encode_proof_version_invalid());
        }
    }

    auto const server_proof = crypto::srp6::server_proof(proof->client_public_key, proof->client_proof, *session_key);
    if (!server_proof)
        return fail(out, FailReason::internal_error, encode_proof_failure(build, AuthResult::db_busy));

    m_services.session_keys.put(SessionKeyEntry{m_account->id, m_account_name, *session_key, m_peer_ip, build,
        now() + m_services.settings.session_key_lifetime.count()});
    append(out, encode_proof_success(family, *server_proof));
    out.events.emplace_back(LoginSucceeded{m_account->id, m_account_name, m_peer_ip, build, m_request.os,
        m_request.platform, m_request.locale, false});
    m_srp.reset();
    m_state = LoginState::authenticated;
}

std::optional<std::int64_t> LoginSession::check_second_factor(LogonProof const& proof) const
{
    auto const time = now();
    auto const window = static_cast<std::int64_t>(m_services.settings.totp_window);
    for (std::int64_t step = -window; step <= window; ++step)
    {
        auto const code = crypto::totp(m_totp_key, time + step * totp_step, totp_step, totp_digits);
        if (!code)
            continue;
        auto const text = crypto::format_code(*code, totp_digits);
        if ((m_security_flags & security_flag::pin) != 0 && proof.pin)
        {
            auto const expected = pin_proof_hash(m_pin_salt, proof.pin->client_salt, text);
            if (expected && crypto::equal_constant_time(*expected, proof.pin->hash))
                return time / totp_step + step;
        }
        if ((m_security_flags & security_flag::authenticator) != 0 && proof.authenticator_code)
        {
            if (crypto::equal_constant_time(crypto::text_bytes(text), crypto::text_bytes(*proof.authenticator_code)))
                return time / totp_step + step;
        }
    }
    return std::nullopt;
}

void LoginSession::on_reconnect_challenge(std::span<const std::uint8_t> frame, Output& out)
{
    if (!begin_challenge(frame, Command::reconnect_challenge, out))
        return;

    if (m_account)
    {
        if (auto const refusal = check_account(*m_account, false))
            return fail(out, refusal->reason);
        auto session = m_services.session_keys.find(m_account_name, now());
        if (session && session->account_id == m_account->id)
            m_session = std::move(session);
    }

    // With or without an account or a session, the challenge looks the same: the proof decides.
    auto const server_random = crypto::random_array<random_block_size>(m_services.random);
    if (!server_random)
        return fail(out, FailReason::internal_error);
    m_reconnect_random = *server_random;
    append(out, encode_reconnect_challenge(m_reconnect_random));
    m_state = LoginState::reconnect_proof;
}

void LoginSession::on_reconnect_proof(std::span<const std::uint8_t> frame, Output& out)
{
    auto const proof = parse_reconnect_proof(frame);
    if (!proof)
        return fail(out, FailReason::malformed);
    if (!find_accepted_build(m_request.build))
        return fail(out, FailReason::unsupported_build, encode_reconnect_version_invalid());
    if (!m_account)
        return fail(out, FailReason::unknown_account);
    if (!m_session)
        return fail(out, FailReason::no_session);

    auto const expected = reconnect_proof_hash(m_request.account, proof->client_random, m_reconnect_random, m_session->key);
    if (!expected)
        return fail(out, FailReason::internal_error);
    if (!crypto::equal_constant_time(*expected, proof->proof))
        return fail(out, FailReason::wrong_session_proof);
    if (!m_account->clients.allows_build(m_request.build)) // limited since its login
        return fail(out, FailReason::client_not_allowed, encode_reconnect_version_invalid());

    if (m_services.settings.strict_version_check)
    {
        // A reconnecting client proves its version against a fingerprint of zeros.
        auto const version = version_proof_hash(proof->client_random, crypto::Sha1Digest{});
        if (!version || !crypto::equal_constant_time(*version, proof->version_proof))
            return fail(out, FailReason::version_mismatch, encode_reconnect_version_invalid());
    }

    append(out, encode_reconnect_success(family_of(m_request.build)));
    out.events.emplace_back(LoginSucceeded{m_account->id, m_account_name, m_peer_ip, m_request.build, m_request.os,
        m_request.platform, m_request.locale, true});
    m_state = LoginState::authenticated;
}

void LoginSession::on_realm_list(std::span<const std::uint8_t> frame, Output& out)
{
    if (!parse_realm_list_request(frame))
        return fail(out, FailReason::malformed);
    if (!m_account)
        return fail(out, FailReason::internal_error);
    RealmListViewer const viewer{m_account->id, m_account->gm_level, m_request.build};
    append(out, encode_realm_list(m_services.realms, viewer, RealmListOptions{m_services.settings.hide_offline_realms}));
}

void LoginSession::fail(Output& out, FailReason reason, std::vector<std::uint8_t> const& answer)
{
    out.events.emplace_back(LoginFailed{reason, m_account_name, m_peer_ip});
    m_srp.reset();
    m_session.reset();
    crypto::wipe(m_totp_key);
    m_totp_key.clear();
    if (answer.empty())
        return close(out);
    // Closing now would hide the message: the client may see the end of the connection before the answer, and only
    // show "Disconnected". It closes the connection itself once it has read it.
    append(out, answer);
    m_state = LoginState::refused;
    arm_timer(out);
}

void LoginSession::close(Output& out)
{
    out.close = true;
    out.timer.reset();
    m_state = LoginState::closed;
}

void LoginSession::arm_timer(Output& out) const
{
    auto const& settings = m_services.settings;
    auto const duration = m_state == LoginState::authenticated ? settings.authenticated_timeout
                          : m_state == LoginState::refused     ? settings.refused_timeout
                          : m_state == LoginState::challenge   ? std::min(settings.challenge_timeout, settings.step_timeout)
                                                               : settings.step_timeout;
    out.timer = std::chrono::duration_cast<std::chrono::milliseconds>(duration);
}

} // namespace cm::login
