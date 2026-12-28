// SPDX-License-Identifier: MIT
#include "login/protocol/testing/TestWorld.h"

#include <cm/crypto/Totp.h>

#include <variant>

namespace cm::login::test
{

std::string TestWorld::code(std::int64_t steps) const
{
    auto const key = crypto::base32_decode(totp_secret);
    auto const value = crypto::totp(*key, clock.unix_now() + steps * 30);
    return crypto::format_code(*value);
}

std::optional<FailReason> failure_of(Output const& out)
{
    for (auto const& event : out.events)
    {
        if (auto const* failed = std::get_if<LoginFailed>(&event))
            return failed->reason;
    }
    return std::nullopt;
}

bool has_success(Output const& out)
{
    for (auto const& event : out.events)
    {
        if (std::holds_alternative<LoginSucceeded>(event))
            return true;
    }
    return false;
}

bool has_wrong_password(Output const& out)
{
    for (auto const& event : out.events)
    {
        if (std::holds_alternative<WrongPassword>(event))
            return true;
    }
    return false;
}

LoginTrace run_login(LoginSession& session, TestClient& client, ProofOptions const& options)
{
    LoginTrace trace;
    trace.challenge = session.receive(client.logon_challenge());
    auto const answer = decode_challenge_answer(trace.challenge.send);
    if (!answer || trace.challenge.close)
        return trace;
    trace.server_challenge = answer->challenge;
    if (!trace.server_challenge)
        return trace;
    auto const proof = client.logon_proof(*trace.server_challenge, options);
    if (!proof)
        return trace;
    trace.proof = session.receive(*proof);
    return trace;
}

std::vector<std::uint8_t> bytes_of(std::initializer_list<int> values)
{
    std::vector<std::uint8_t> out;
    for (int const v : values)
        out.push_back(static_cast<std::uint8_t>(v));
    return out;
}

std::string hex(std::span<const std::uint8_t> bytes)
{
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out;
    for (auto const b : bytes)
    {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 0x0F]);
    }
    return out;
}

} // namespace cm::login::test
