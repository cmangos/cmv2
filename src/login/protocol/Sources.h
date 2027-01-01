// SPDX-License-Identifier: MIT
// What the login state machine reads from the rest of the login service: accounts, realms, session keys, time.
//
// The machine never writes accounts itself: what a login changes (journal, failed-password counter, automatic
// ban) comes out as events (LoginSession.h), applied by the server off the login path. The session key is the
// exception: it is kept in memory only (SessionKeyStore), never on disk.
#pragma once

#include "login/protocol/Clients.h"

#include <cm/bytes/Expected.h>
#include <cm/crypto/Srp6.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cm::login
{

enum class StoreError : std::uint8_t
{
    unavailable, // the database cannot answer now
};

// One ban of an account. Permanent when it has no end.
struct AccountBan
{
    std::optional<std::int64_t> expires_at; // Unix time
};

struct AccountRecord
{
    std::uint32_t id = 0;
    std::string name; // upper case
    crypto::srp6::Salt salt{};
    crypto::srp6::Verifier verifier{};
    bool credentials_valid = true; // false when the stored salt or verifier cannot be used
    std::uint8_t gm_level = 0;
    bool ip_locked = false;
    std::string locked_ip; // the only address allowed when ip_locked
    std::vector<AccountBan> bans; // bans in force; expired ones may be left out (they are ignored anyway)
    std::string totp_secret;      // base32; empty when the account has no second factor
    AllowedClients clients;       // checked at each login and reconnect
    // The account's facts for the game side (AccountFacts): its mute, its flags.
    std::optional<std::int64_t> muted_until; // Unix time; nothing: not muted
    std::uint32_t flags = 0;
    bool bot = false; // played by the server, not by a client
    bool deleted = false; // in the trash, or being erased: for its player, there is none
};

class AccountSource
{
public:
    virtual ~AccountSource() = default;

    // The account of this name (upper case), or nothing if there is none.
    [[nodiscard]] virtual cm::expected<std::optional<AccountRecord>, StoreError> find_account(
        std::string_view name, std::int64_t now) = 0;

    [[nodiscard]] virtual cm::expected<bool, StoreError> is_ip_banned(std::string_view ip, std::int64_t now) = 0;

    // A right code of the account's authenticator, that of the period `step` (Unix time / 30 s): false when it, or a later one, was
    // used already. A code works once: whoever saw it typed cannot use it too. In memory only: a restart forgets it, the code
    // itself is over in a minute.
    [[nodiscard]] virtual bool use_code(std::uint32_t account_id, std::int64_t step) = 0;
};

// The last code each account used.
class UsedCodes
{
public:
    [[nodiscard]] bool use(std::uint32_t account_id, std::int64_t step)
    {
        auto const [last, is_first] = m_last.try_emplace(account_id, step);
        if (!is_first && step <= last->second)
            return false;
        last->second = step;
        return true;
    }
    void forget(std::uint32_t account_id) { m_last.erase(account_id); }
    void clear() { m_last.clear(); }

private:
    std::unordered_map<std::uint32_t, std::int64_t> m_last;
};

namespace realm_flag
{
inline constexpr std::uint8_t invalid = 0x01;
inline constexpr std::uint8_t offline = 0x02;
inline constexpr std::uint8_t specify_build = 0x04; // the client shows the realm's version after its name
// As the clients show them, whatever their usual names: 0x20 is "Recommended" in 1.12.1 and 2.4.3, "New Players" in 3.3.5a;
// 0x40 is "New" in all three.
inline constexpr std::uint8_t recommended = 0x20;
inline constexpr std::uint8_t new_realm = 0x40;
inline constexpr std::uint8_t full = 0x80;
} // namespace realm_flag

// What the owner of a server says of a realm.
enum class RealmState : std::uint8_t
{
    normal,      // its load is shown as it is, and "full" when it is
    recommended, // first of the list; 3.3.5a says "New Players"
    new_realm,
    full,        // said to be, whatever its load
    locked,      // everyone sees it, nobody gets in but the game masters (1.12 has no lock: shown offline)
};
inline constexpr std::array<std::string_view, 5> realm_state_names{"normal", "recommended", "new", "full", "locked"};

// A realm as the realm list shows it. Online only when its map server is ready.
struct RealmEntry
{
    std::uint32_t id = 0;
    std::string name;
    std::string address; // "host:port" of the realm's door
    std::uint8_t icon = 0; // realm type (0 normal, 1 PvP, 6 RP, 8 RP PvP), column 2 of the client's Cfg_Configs.dbc
    std::uint8_t flags = 0; // realm_flag; `offline` is added when the realm is not online
    std::uint8_t timezone = 0;
    std::uint8_t allowed_security = 0; // hidden from players and locked below this GM level
    float population = 0.0f; // the load, set by show_load; the clients read exactly 200, 400 and 600 as new, full and recommended
    std::vector<std::uint16_t> builds; // client builds the realm serves
    bool online = false;
    RealmState state = RealmState::normal;
    std::uint32_t max_players = 0; // 0: no limit
    std::uint32_t players = 0;     // in the game now
    std::uint8_t expansion = 2;    // the game it is: 0 (1.12.1), 1 (2.4.3), 2 (3.3.5a)
    bool is_open = false;          // what its owner wants; `online` once it is ready too
    std::string motd{};            // said to who enters the world; empty: nothing
};

class RealmSource
{
public:
    virtual ~RealmSource() = default;
    [[nodiscard]] virtual std::vector<RealmEntry> realms() const = 0;
    [[nodiscard]] virtual std::uint8_t character_count(std::uint32_t account_id, std::uint32_t realm_id) const = 0;
};

// The session key K of a login, kept in memory only, for reconnects and for the game sessions.
struct SessionKeyEntry
{
    std::uint32_t account_id = 0;
    std::string account; // upper case
    crypto::srp6::SessionKey key{};
    std::string ip;
    std::uint16_t build = 0;
    std::int64_t expires_at = 0; // Unix time
};

class SessionKeyStore
{
public:
    virtual ~SessionKeyStore() = default;
    // Stores the key of a successful login, replacing the account's previous one.
    virtual void put(SessionKeyEntry entry) = 0;
    // The account's key, if it has one that has not expired.
    [[nodiscard]] virtual std::optional<SessionKeyEntry> find(std::string_view account, std::int64_t now) const = 0;
};

class Clock
{
public:
    virtual ~Clock() = default;
    [[nodiscard]] virtual std::int64_t unix_now() const noexcept = 0;
};

class SystemClock final : public Clock
{
public:
    [[nodiscard]] std::int64_t unix_now() const noexcept override
    {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
};

// Automatic ban after too many wrong passwords or codes.
//   ip       those that came from one address (an IPv6 /64), whatever the accounts, also those that do not exist: who tries two
//            passwords on each account is stopped too. A login forgets those of its own account only: who has one account cannot
//            wipe out what they tried on the others. Each is forgotten after a while.
//   account  those of one account, from anywhere, until a login succeeds: anyone can then close the account of another player.
struct WrongPassPolicy
{
    enum class Target : std::uint8_t
    {
        ip,
        account,
    };

    std::uint32_t max_count = 0; // 0: never ban
    std::chrono::seconds ban_time{600};
    Target target = Target::ip;
    bool exempt_loopback = false; // never ban this machine: a proxy on it would close the door to everyone
};

} // namespace cm::login
