// SPDX-License-Identifier: MIT
// The character screens of the players, as the relay asks for them. It is answered about the accounts of the sessions the login
// service told of, on their own realm's base, and about no other. What their clients keep here goes by the same link (Kept.h), and
// what they write to the game masters (Tickets.h). On the
// control thread of the store service; the work is done by the threads of the base (Bases.h), and nothing is confirmed before it is on the disk.
//
// Which realm a session is on is known from what its relay asks first, its characters: what a client keeps does not name it.
#pragma once

#include "vault/db/Screen.h"
#include "vault/server/Bases.h"

#include <cm/link/Connection.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/link/msg/StoreScreen.h>
#include <cm/log/Log.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace cm::vault
{

class Screens
{
public:
    struct Handlers
    {
        std::function<CreationRules()> rules; // as they are set now
        std::function<std::int64_t()> now;
        // How many characters an account has on a realm after a change.
        std::function<void(std::int64_t realm, std::int64_t account, std::int64_t count)> on_count;
        std::function<void(News const&)> on_news; // before the answer of what made them
    };

    Screens(Bases& bases, cm::log::Log& log, Handlers handlers);
    Screens(Screens const&) = delete;
    Screens& operator=(Screens const&) = delete;
    ~Screens();

    // What the login service says of the sessions.
    [[nodiscard]] link::msg::SessionTableApplied apply(link::msg::SessionTable const& table);
    // Whether a session of this account is open.
    [[nodiscard]] bool plays(std::uint32_t account) const noexcept;
    // The relay is there. Only the last one that came is answered.
    void accept(std::shared_ptr<link::Connection> connection);
    void tell(News const& news); // what the relay must hear of it: the tickets
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] std::size_t sessions() const noexcept;
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::vault
