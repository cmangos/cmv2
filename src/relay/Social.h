// SPDX-License-Identifier: MIT
// The relay's link with the social service: what the players in the world say from afar and ask of each other goes there, what comes back
// is shown to them, each in its version of the game (Calendar.h, Chat.h, Channels.h, Dungeons.h, Groups.h, Guilds.h, People.h).
//
//   it falls     the players play on. Who speaks is told "please wait", at once
//   it is back   it is told who plays, and takes up every channel and every group. What is asked again for them goes a little at a time
//
// On the relay's thread; it waits for nothing.
#pragma once

#include "game/client/tables/gen/Tables.h"
#include "gamedata/GameChannels.h"
#include "relay/ZoneNames.h"
#include "rules/Rules.h"

#include <cm/link/Reconnector.h>
#include <cm/link/msg/Session.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/json/object.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>

namespace cm::relay
{

// What each version's client calls the channels of the game; nothing: its data are not there.
using ChannelNames = std::array<std::optional<gamedata::GameChannels>, link::expansion_count>;

// An account as it was told, some time ago: a silence counts down meanwhile, and nobody says when it is over.
struct KnownAccount
{
    using Clock = std::chrono::steady_clock;

    link::msg::AccountFact fact;
    Clock::time_point at = Clock::now();

    [[nodiscard]] link::msg::AccountFact now(Clock::time_point when = Clock::now()) const
    {
        auto out = fact;
        auto const gone = std::chrono::duration_cast<std::chrono::seconds>(when - at).count();
        out.mute_remaining_s = gone >= out.mute_remaining_s ? 0 : out.mute_remaining_s - static_cast<std::uint32_t>(gone);
        return out;
    }
};

class Social
{
public:
    // To a client in the world, in its version.
    using Send = std::function<void(std::uint64_t session, client::Opcode opcode, std::span<const std::uint8_t> body)>;

    Social(boost::asio::io_context& io, cm::log::Log& log, link::TlsContext const& tls, link::Reconnector::Options options, Send send);
    Social(Social const&) = delete;
    Social& operator=(Social const&) = delete;
    ~Social();

    void set_channels(std::shared_ptr<ChannelNames const> names);
    void set_zones(std::shared_ptr<AllZoneNames const> zones);
    void set_rules(std::uint8_t realm, rules::Rules const& now); // of this realm; none: those of the original game

    // On its way into the world: said before its map hears of it.
    void comes(std::uint64_t session, link::Expansion version, std::uint8_t realm, std::uint32_t character, link::msg::AccountFact const& account);
    void is_in(std::uint64_t session);
    // Its client was given its own character: what came for it before that is shown now. A list of its group, or the message of the day of its
    // guild, may be here before the map has said that it is in, and its client would forget them; its friends, before the empty lists of its map.
    void is_shown(std::uint64_t session);
    // Out of it, or never in. `epoch`: that of its character, 0 when it was given to no map; `quit`: its map says that its player left.
    void goes(std::uint64_t session, std::uint64_t epoch, bool quit = false);
    void account(std::uint64_t session, link::msg::AccountFact const& account);

    // A packet of a client in the world. False: it is for the map.
    [[nodiscard]] bool take(std::uint64_t session, std::uint16_t number, std::span<const std::uint8_t> body);

    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] boost::json::object status() const;
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::relay
