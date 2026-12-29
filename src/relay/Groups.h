// SPDX-License-Identifier: MIT
// Groups, between a client and the social service: what it asks as commands, what happens to its group as its packets.
//
// A client's group is what its last list said. The session keeps the names and the numbers of that list: the clients of 1.12.1 and 2.4.3
// name who they mean, and one that had a group is given its list again when the social service comes back.
#pragma once

#include "relay/Chat.h"

#include <cm/link/msg/SocialGroup.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::relay
{

class GroupSession
{
public:
    using Clock = std::chrono::steady_clock;

    [[nodiscard]] bool grouped() const noexcept { return !m_members.empty(); }
    void set(link::msg::GroupView const& view);
    void clear() noexcept { m_members.clear(); }
    // Of its group, whatever the case. 0: none.
    [[nodiscard]] std::uint32_t find(std::string_view name) const;

    // How much it may ask in a second; what comes sooner gets no answer. A raid's client asks how all of its members are, at once.
    [[nodiscard]] bool take(client::Opcode opcode, Clock::time_point now) noexcept;

private:
    struct Member
    {
        std::uint32_t character = 0;
        std::string name;
    };
    std::vector<Member> m_members;
    Clock::time_point m_second{};
    std::uint32_t m_asked = 0;
    std::uint32_t m_stats_asked = 0;
};

// The client's requests that are read here, in its version.
[[nodiscard]] std::vector<client::Opcode> group_opcodes();
// For the social service (whose it is, is the caller's to say); nothing: not to be answered.
[[nodiscard]] std::optional<link::msg::GroupCommand> group_request(
    client::Opcode opcode, std::span<const std::uint8_t> body, GroupSession const& session);
// While the social service is away. Nothing: its client waits for no answer.
[[nodiscard]] std::optional<ChatPacket> unanswered(link::msg::GroupCommand const& command);

// For the client of `self`, whose session it is.
[[nodiscard]] std::vector<ChatPacket> render(link::msg::GroupEvent const& event, std::uint32_t self, GroupSession& session);

} // namespace cm::relay
