// SPDX-License-Identifier: MIT
// A login server in memory for the tests: accounts, realms, session keys, a manual clock, reproducible randomness.
#pragma once

#include "login/protocol/testing/TestClient.h"

#include "login/protocol/LoginSession.h"
#include "login/protocol/MemorySources.h"

#include <cm/crypto/Random.h>

#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace cm::login
{
// Lets Boost.Test print these in failed checks.
inline std::ostream& operator<<(std::ostream& out, AuthResult value)
{
    return out << "AuthResult(" << static_cast<int>(value) << ")";
}
inline std::ostream& operator<<(std::ostream& out, LoginState value)
{
    return out << "LoginState(" << static_cast<int>(value) << ")";
}
inline std::ostream& operator<<(std::ostream& out, FailReason value)
{
    return out << "FailReason(" << static_cast<int>(value) << ")";
}
inline std::ostream& operator<<(std::ostream& out, ParseError value)
{
    return out << "ParseError(" << static_cast<int>(value) << ")";
}
inline std::ostream& operator<<(std::ostream& out, std::optional<FailReason> const& value)
{
    if (!value)
        return out << "no failure";
    return out << *value;
}
} // namespace cm::login

namespace cm::login::test
{

inline constexpr std::int64_t test_epoch = 1'800'000'000;
inline constexpr char const* test_ip = "203.0.113.7";
inline constexpr char const* totp_secret = "JBSWY3DPEHPK3PXP";

struct TestWorld
{
    MemoryAccounts accounts;
    MemoryRealms realms;
    MemorySessionKeys session_keys;
    ManualClock clock{test_epoch};
    crypto::SeededRandom random{1};
    LoginSettings settings;

    TestWorld()
    {
        for (std::size_t i = 0; i < settings.server_secret.size(); ++i)
            settings.server_secret[i] = static_cast<std::uint8_t>(0xA0 + i);
        (void)accounts.create(1, "player", "player", random);
        (void)accounts.create(2, "gm", "gm", random, 2);
        (void)accounts.create(3, "admin", "admin", random, 3);
    }

    [[nodiscard]] LoginServices services() { return {accounts, realms, session_keys, clock, random, settings}; }

    [[nodiscard]] AccountRecord& account(std::uint32_t id) { return *accounts.find_by_id(id); }

    // The current TOTP code of `totp_secret`, `steps` periods away.
    [[nodiscard]] std::string code(std::int64_t steps = 0) const;
};

// The first LoginFailed event of an output, if any.
[[nodiscard]] std::optional<FailReason> failure_of(Output const& out);
[[nodiscard]] bool has_success(Output const& out);
[[nodiscard]] bool has_wrong_password(Output const& out);

// Runs a login with the client up to the proof answer. Returns the server's outputs.
struct LoginTrace
{
    Output challenge;
    Output proof;
    std::optional<ServerChallenge> server_challenge;
};
LoginTrace run_login(LoginSession& session, TestClient& client, ProofOptions const& options = {});

std::vector<std::uint8_t> bytes_of(std::initializer_list<int> values);
[[nodiscard]] std::string hex(std::span<const std::uint8_t> bytes);

} // namespace cm::login::test
