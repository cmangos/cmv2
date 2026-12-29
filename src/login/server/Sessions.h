// SPDX-License-Identifier: MIT
// The game sessions: a client that logged in here, and now stands at the door of a realm. One per account in the whole server: a
// newer one has the older closed first.
//
//   open    what the client proves (SessionProof.h) with the key its login left in memory, then what is allowed: bans, the address
//           an account is locked to, its clients, the realm. A proof is good once: the relay's seed is not always a surprise
//           (one port may serve several versions of the game), and one that was overheard must open nothing
//   adopt   the sessions a relay had before the login service started again: nobody at the character screen is sent away
//   ended   what must go: an account that is banned, deleted...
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
    struct Held
    {
        Id id;
        std::uint32_t account = 0;
        std::string name; // of the account
        std::string family; // of its client
        std::uint8_t realm = 0;
        std::uint8_t security = 0;
        Proof proof{};
    };
    struct Opening
    {
        link::msg::SessionOpened answer;
        std::optional<Held> in_the_way; // the older session of this account: to be closed, then asked again
    };

    Sessions(AccountMemory& accounts, SessionKeyStore const& keys, RealmSource const& realms);

    [[nodiscard]] Opening open(std::uint64_t relay, link::msg::SessionOpen const& asked, std::int64_t now);
    // False: it was not held.
    bool close(Id id);
    // It could not be served after all: closed, and its proof may be given again.
    void forget(Id id);
    // All a relay has now: those it does not name are closed. Gives those that cannot go on.
    [[nodiscard]] std::vector<std::uint64_t> adopt(std::uint64_t relay, std::vector<link::msg::RelaySession> const& declared, std::int64_t now);
    // Those whose account may not play any more, and why.
    [[nodiscard]] std::vector<std::pair<Held, link::msg::KickReason>> ended(std::int64_t now) const;

    [[nodiscard]] std::vector<Held> all() const;
    [[nodiscard]] std::size_t size() const noexcept { return m_held.size(); }
    [[nodiscard]] Held const* find(Id id) const;
    [[nodiscard]] link::msg::AccountFact facts(std::uint32_t account, std::int64_t now) const;

private:
    // The proofs an account gave with the key it has now.
    struct Given
    {
        crypto::srp6::SessionKey key{};
        std::set<Proof> proofs;
    };

    [[nodiscard]] link::msg::SessionVerdict allowed(AccountRecord const& account, link::msg::SessionOpen const& asked, std::int64_t now) const;
    [[nodiscard]] std::optional<link::msg::KickReason> why_not(std::uint32_t account, std::int64_t now) const;

    AccountMemory& m_accounts;
    SessionKeyStore const& m_keys;
    RealmSource const& m_realms;
    std::map<Id, Held> m_held;
    std::map<std::uint32_t, Id> m_by_account;
    std::map<std::uint32_t, Given> m_given;
};

} // namespace cm::login
