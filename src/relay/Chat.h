// SPDX-License-Identifier: MIT
// What a player says, on its way to who takes it, and what comes back from the social service, as its client shows it.
//
//   where      whispers, groups, guilds and channels: the social service. Say, yell, emotes, away: the map. A game master's command (`.x`,
//              `!x`) of a type that reads them: the map too, and nobody hears it. A player's line that begins so is said
//   the text   made fit for the link: UTF-8, 255 characters. An add-on's goes as it is, 255 bytes
//   too much   the 11th message within a second is said, and its author is silent for 10 s, its text emotes too. Away, and what the
//              add-ons say, do not count; the game masters are free of it
#pragma once

#include "game/client/tables/gen/Tables.h"
#include "game/client/packets/Chat.h"
#include <cm/link/msg/Social.h>

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::relay
{

// Where a CMSG_MESSAGECHAT goes, by its type.
enum class ChatRoute : std::uint8_t
{
    social,  // ChatSend or AddonSend
    channel, // to the social service too, through the session's table of channels
    map,     // say, yell, emote, AFK, DND, the battlegrounds' chat: the map's
    none,    // a type no client sends
};

[[nodiscard]] ChatRoute chat_route(client::ChatType type) noexcept;
// The contract's type of a chat for the social service (chat_route `social`).
[[nodiscard]] std::optional<link::msg::ChatType> social_type(client::ChatType type) noexcept;
// The client's type of a contract's chat type (an add-on's message, rendered).
[[nodiscard]] std::optional<client::ChatType> client_type(link::msg::ChatType type) noexcept;
// The types an add-on's message may have: whisper, party, raid, guild.
[[nodiscard]] bool addon_type(client::ChatType type) noexcept;

struct FloodRules
{
    std::uint32_t count = 10;
    std::chrono::seconds window{1};
    std::chrono::seconds silence{10};
};

// A session's flood guard.
class FloodGuard
{
public:
    using Clock = std::chrono::steady_clock;

    // Silent at `now`: the time left (rounded up to the second), else nothing.
    [[nodiscard]] std::optional<std::chrono::seconds> silent(Clock::time_point now) const noexcept;
    // A message counted at `now`: true when it is the one past the rules' count within their window (it is delivered;
    // the session is silent from now on).
    bool count(Clock::time_point now, FloodRules const& rules);

private:
    std::deque<Clock::time_point> m_times; // the counted messages within the window (at most count + 1)
    Clock::time_point m_until{};
};


// A client's free text made fit for the link : UTF-8 without NUL (link::sanitize_text: a byte
// that does not start a character becomes '?'), then its first 255 characters. A whisper's target:
// within its bound (link::msg::max_chat_target).
[[nodiscard]] std::string chat_text(std::string_view text);
[[nodiscard]] std::string chat_target(std::string_view target);
// What an add-on sends, "prefix TAB message": no text to mend, but bytes that another add-on reads. Its first 255.
[[nodiscard]] std::vector<std::uint8_t> addon_text(std::string_view text);

using client::ChatPacket;

// What one that is silent for having said too much is told: its client's own words, in its language. 1.12.1's has none: ours.
[[nodiscard]] ChatPacket too_much(std::chrono::seconds left);

// the social service's events as the client shows them (the players' types; a channel's: nothing here, each session's name of
// the channel: Channels.h, render_channel_line). Fails where the version's layout is not written yet.
[[nodiscard]] cm::expected<std::optional<ChatPacket>, std::string> render(link::msg::ChatEvent const& event);
[[nodiscard]] cm::expected<std::optional<ChatPacket>, std::string> render(link::msg::AddonEvent const& event);
[[nodiscard]] std::optional<ChatPacket> render(link::msg::SystemEvent const& event);
// What the relay answers itself when the social service cannot take a message (no link): as its `chat_unavailable`.
[[nodiscard]] ChatPacket chat_unavailable();

} // namespace cm::relay
