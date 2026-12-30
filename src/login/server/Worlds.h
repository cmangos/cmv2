// SPDX-License-Identifier: MIT
// The worlds, as the login service sees them: one for each realm, in the map (msg/World.h). It tells the store and the relay of them,
// and gives the characters to them. On the control thread.
//
//   a player enters   its character is reserved at the store (another world that has it gives it back first: ask again), given to
//                     the world of its realm, and only then the relay is told to go there. Asked twice, it is given once
//   the map falls     nobody enters until it is back. It comes with new keys: whatever is left of the old one is cut off at the
//                     store, which takes back the characters it held
//   the store falls   the map is told by the store itself; it hears of the worlds again when it is back
#pragma once

#include "login/server/RulesTold.h"
#include "login/server/Sessions.h"

#include <cm/link/Connection.h>
#include <cm/link/msg/Placement.h>
#include <cm/link/msg/Session.h>
#include <cm/link/msg/World.h>
#include <cm/log/Log.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace cm::login
{

class Worlds
{
public:
    struct Handlers
    {
        std::function<link::msg::WorldRealms()> realms; // as they are now
        std::function<RealmRules()> rules;
        std::function<std::shared_ptr<link::Connection>()> store; // nothing while it is not there
        std::function<void(link::msg::ProcessDirectory const&)> tell_relay;
    };

    // `host`: where the relay reaches the map.
    Worlds(cm::log::Log& log, std::string host, Handlers handlers);
    Worlds(Worlds const&) = delete;
    Worlds& operator=(Worlds const&) = delete;
    ~Worlds();

    void accept(std::shared_ptr<link::Connection> connection); // the map's
    void look(); // now and then: the realms, if they changed
    void tell_store();
    void tell_relay();
    void enter(Sessions::Held const& session, std::uint32_t character, std::function<void(link::msg::WorldEntry const&)> done);

    [[nodiscard]] bool connected() const noexcept;
    // Those in the world of a realm; nothing when it cannot be entered.
    [[nodiscard]] std::optional<std::uint32_t> players(std::uint8_t realm) const;
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::login
