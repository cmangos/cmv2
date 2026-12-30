// SPDX-License-Identifier: MIT
// The calendar, between a client of 3.3.5a and the social service: what it asks as commands, what becomes of it as its packets.
//
// Its client asks for one change at a time, and for nothing more until it is answered: every demand has an answer, even one that makes no sense,
// and what the social service has not answered when it falls is answered here.
#pragma once

#include "relay/Chat.h"

#include <cm/link/msg/SocialCalendar.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

namespace cm::relay
{

class CalendarSession
{
public:
    using Clock = std::chrono::steady_clock;

    // How much it may ask in a second.
    [[nodiscard]] bool take(Clock::time_point now) noexcept;
    void asked() noexcept { ++m_waiting; }
    void answered() noexcept { m_waiting -= m_waiting > 0 ? 1 : 0; }
    [[nodiscard]] bool waits() const noexcept { return m_waiting > 0; }
    void forget() noexcept { m_waiting = 0; }

private:
    Clock::time_point m_second{};
    std::uint32_t m_asked = 0;
    std::size_t m_waiting = 0; // for the social service
};

// The client's requests that are read here, in its version: none before 3.3.5a.
[[nodiscard]] std::vector<client::Opcode> calendar_opcodes();
// For the social service (whose it is, is the caller's to say); or what is answered at once. `now`: the clock of its realm (client::packed_time).
[[nodiscard]] std::variant<link::msg::CalendarCommand, ChatPacket> calendar_request(client::Opcode opcode, std::span<const std::uint8_t> body, std::uint32_t now);
// The social service is away, or it asks too much.
[[nodiscard]] ChatPacket calendar_unavailable();
// What a player is told, `character` being his.
[[nodiscard]] std::vector<ChatPacket> render(link::msg::CalendarEvent const& event, std::uint32_t character, std::chrono::system_clock::time_point now);

} // namespace cm::relay
