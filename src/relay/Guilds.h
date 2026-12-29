// SPDX-License-Identifier: MIT
// Guilds, between a client and the social service: what it asks as commands, what happens to its guild as its packets.
//
// A client asks once what a guild is, and waits for the answer as long as it plays: it is asked again until there is one.
#pragma once

#include "relay/Chat.h"

#include <cm/link/msg/SocialGuild.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <variant>
#include <vector>

namespace cm::relay
{

inline constexpr std::chrono::seconds ask_guilds_again{3};

class GuildSession
{
public:
    using Clock = std::chrono::steady_clock;

    // How much it may ask in a second; what comes sooner gets no answer.
    [[nodiscard]] bool take(Clock::time_point now) noexcept;

    // The guilds it waits to know, so many at most.
    void asked(std::uint32_t guild, Clock::time_point now);
    void answered(std::uint32_t guild) { m_waited.erase(guild); }
    // Those to ask again now.
    [[nodiscard]] std::vector<std::uint32_t> take_waited(Clock::time_point now);

private:
    Clock::time_point m_second{};
    std::uint32_t m_count = 0;
    std::set<std::uint32_t> m_waited;
    Clock::time_point m_asked{};
};

// The client's requests that are read here, in its version.
[[nodiscard]] std::vector<client::Opcode> guild_opcodes();
// For the social service (whose it is, is the caller's to say), or answered at once; nothing: not to be answered.
using GuildRequest = std::variant<std::monostate, link::msg::GuildCommand, ChatPacket>;
[[nodiscard]] GuildRequest guild_request(client::Opcode opcode, std::span<const std::uint8_t> body);
// While the social service is away. Nothing: its client waits for no answer, or will have it.
[[nodiscard]] std::optional<ChatPacket> unanswered(link::msg::GuildCommand const& command);

// For the client of `self`, whose session it is. `now`: of the log and of the roster.
[[nodiscard]] std::vector<ChatPacket> render(link::msg::GuildEvent const& event, std::uint32_t self, GuildSession& session,
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now());

// What a rank may do, as the clients have it, and back.
[[nodiscard]] std::uint32_t client_rights(std::uint32_t rights) noexcept;
[[nodiscard]] std::uint32_t link_rights(std::uint32_t rights) noexcept;

} // namespace cm::relay
