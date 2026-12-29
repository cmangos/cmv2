// SPDX-License-Identifier: MIT
// The game sessions: a client that logged in here, and now stands at the door of a realm. One per account in the whole server: a
// newer one has the older closed first.
//
//   open    what the client proves (SessionProof.h) with the key its login left in memory, then what is allowed: bans, the address
//           an account is locked to, its clients, the realm. A proof is good once: the relay's seed is not always a surprise
//           (one port may serve several versions of the game), and one that was overheard must open nothing
//   adopt   the sessions a relay had before the login service started again: nobody at the character screen is sent away
//   ended   what must go: an account that is banned, deleted...
//   changed what the relay must hear of an account that plays: silenced, no longer silenced...
//   full    a realm with a limit takes no more players than that. Game masters come in all the same, and so does whoever was there
//           a few minutes ago: a player whose connection fell finds his place again
//
// Memory only, no network: the control thread asks (RelayDoor.h).
#pragma once

#include "login/protocol/SessionProof.h"
#include "login/protocol/Sources.h"

#include <cm/link/msg/Session.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace cm::login
{

class AccountMemory;

class Sessions
{
public:
    using Proof = std::array<std::uint8_t, session_proof_size>;
    struct Id
    {
        std::uint64_t relay = 0;
        std::uint64_t session = 0;
        [[nodiscard]] auto operator<=>(Id const&) const = default;
    };
    // The facts of an account, as they are kept: how long is left to a silence changes all the time, when it ends does not.
    struct Stated
    {
        std::uint8_t security = 0;
        std::optional<std::int64_t> muted_until; // in force
        std::uint32_t flags = 0;
        [[nodiscard]] bool operator==(Stated const&) const = default;
    };
    struct Held
    {
        Id id;
        std::uint32_t account = 0;
        std::string name; // of the account
        std::string family; // of its client
        std::uint8_t realm = 0;
        std::uint8_t security = 0;
        Proof proof{};
        std::optional<Stated> told{}; // to its relay; nothing: its first answer is not gone yet
        std::int64_t deaf_until = 0;  // the relay holds that answer a moment, and hears of no change meanwhile
    };
    struct Opening
    {
        link::msg::SessionOpened answer;
        std::optional<Held> in_the_way; // the older session of this account: to be closed, then asked again
        bool full = false; // refused for this
    };

    Sessions(AccountMemory& accounts, SessionKeyStore const& keys, RealmSource const& realms);

    [[nodiscard]] Opening open(std::uint64_t relay, link::msg::SessionOpen const& asked, std::int64_t now);
    // False: it was not held.
    bool close(Id id, std::int64_t now);
    // It could not be served after all: closed, and its proof may be given again.
    void forget(Id id);
    // All a relay has now: those it does not name are closed. Gives those that cannot go on.
    [[nodiscard]] std::vector<std::uint64_t> adopt(std::uint64_t relay, std::vector<link::msg::RelaySession> const& declared, std::int64_t now);
    // Those whose account may not play any more, and why.
    [[nodiscard]] std::vector<std::pair<Held, link::msg::KickReason>> ended(std::int64_t now) const;
    // The facts of the account of a session, to be told to its relay now: in the answer that opens it, or later.
    enum class Tells : std::uint8_t
    {
        opening,
        later,
    };
    [[nodiscard]] link::msg::AccountFact tell(Id id, Tells when, std::int64_t now);
    // Those that are not what their relay was told: to be told now.
    [[nodiscard]] std::vector<link::msg::AccountFact> changed(std::int64_t now);
    // Forgets the places that were kept long enough.
    void purge(std::int64_t now);

    [[nodiscard]] std::vector<Held> all() const;
    [[nodiscard]] std::size_t size() const noexcept { return m_held.size(); }
    [[nodiscard]] Held const* find(Id id) const;
    [[nodiscard]] bool plays(std::uint32_t account) const { return m_by_account.contains(account); }
    // At their characters or in the world.
    [[nodiscard]] std::uint32_t players(std::uint8_t realm) const;

private:
    // The proofs an account gave with the key it has now.
    struct Given
    {
        crypto::srp6::SessionKey key{};
        std::set<Proof> proofs;
    };
    // A place on a realm, kept for who just left it.
    struct Kept
    {
        std::uint8_t realm = 0;
        std::int64_t until = 0;
    };

    [[nodiscard]] link::msg::SessionVerdict allowed(AccountRecord const& account, link::msg::SessionOpen const& asked, std::int64_t now) const;
    [[nodiscard]] std::optional<link::msg::KickReason> why_not(std::uint32_t account, std::int64_t now) const;
    [[nodiscard]] bool has_room(AccountRecord const& account, std::uint8_t realm, std::int64_t now) const;
    void hold(Held held);
    std::optional<Held> let_go(Id id);

    AccountMemory& m_accounts;
    SessionKeyStore const& m_keys;
    RealmSource const& m_realms;
    std::map<Id, Held> m_held;
    std::map<std::uint32_t, Id> m_by_account;
    std::map<std::uint32_t, Given> m_given;
    std::map<std::uint32_t, Kept> m_kept;           // by account
    std::map<std::uint8_t, std::uint32_t> m_players; // by realm
};

} // namespace cm::login
