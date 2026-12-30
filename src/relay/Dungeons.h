// SPDX-License-Identifier: MIT
// The dungeon finder, between a client of 3.3.5a and the social service: what it asks as commands, what becomes of it as its packets.
//
// A client is told apart of what it waits for alone and of what its group does: which of the two it looks at is what its last list of a
// group said (Groups.h). When the social service falls it has forgotten who waited: its clients are told that they do no more.
//
// The raid browser is not there: its lists are empty.
#pragma once

#include "relay/Chat.h"

#include <cm/link/msg/SocialDungeon.h>

#include <chrono>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

namespace cm::relay
{

class DungeonSession
{
public:
    using Clock = std::chrono::steady_clock;

    // Its client believes that it waits, or that its roles are looked at.
    [[nodiscard]] bool waits() const noexcept { return m_waits; }
    void set_waits(bool waits) noexcept { m_waits = waits; }
    // How much it may ask in a second; what comes sooner gets no answer.
    [[nodiscard]] bool take(Clock::time_point now) noexcept;

private:
    bool m_waits = false;
    Clock::time_point m_second{};
    std::uint32_t m_asked = 0;
};

// The client's requests that are read here, in its version: none before 3.3.5a.
[[nodiscard]] std::vector<client::Opcode> dungeon_opcodes();
// For the social service (whose it is, is the caller's to say); or what is answered at once; nothing: not to be answered.
[[nodiscard]] std::variant<std::monostate, link::msg::DungeonCommand, ChatPacket> dungeon_request(client::Opcode opcode, std::span<const std::uint8_t> body);
// While the social service is away. `grouped`: its client has a group.
[[nodiscard]] std::vector<ChatPacket> unanswered(link::msg::DungeonCommand const& command, bool grouped);
// It has just gone.
[[nodiscard]] std::vector<ChatPacket> forgotten(DungeonSession& session, bool grouped);

[[nodiscard]] std::vector<ChatPacket> render(link::msg::DungeonEvent const& event, bool grouped, DungeonSession& session);

} // namespace cm::relay
