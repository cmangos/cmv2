// SPDX-License-Identifier: MIT
// What the relays said of the accounts that play: their rights, and until when they are muted. One nobody spoke of is a player's.
#pragma once

#include "social/core/Types.h"

#include <cm/link/msg/Session.h>

#include <chrono>
#include <cstdint>
#include <unordered_map>

namespace cm::social
{

struct Account
{
    std::uint8_t security = 0;     // 0 player, 1 moderator, 2 game master, 3 administrator
    Clock::time_point muted_until; // muted while now < muted_until
};

class Accounts
{
public:
    void set(link::msg::AccountFact const& fact, Clock::time_point now)
    {
        m_accounts[fact.account] = {fact.security, fact.mute_remaining_s > 0 ? now + std::chrono::seconds{fact.mute_remaining_s} : Clock::time_point{}};
    }
    [[nodiscard]] Account get(AccountId account) const
    {
        auto const it = m_accounts.find(account);
        return it == m_accounts.end() ? Account{} : it->second;
    }

private:
    std::unordered_map<AccountId, Account> m_accounts; // a few bytes each: none is forgotten
};

} // namespace cm::social
