// SPDX-License-Identifier: MIT
// The message of the day of a realm, as each version of the game is told it on its way into the world.
#pragma once

#include "game/client/packets/Chat.h"

#include <string_view>
#include <vector>

namespace cm::relay
{

// Of the version in scope. The packet it comes after, where the official servers have it: the ignored players in 1.12.1, what the server
// can do in the later versions. The map says both to who enters, and to nobody else.
[[nodiscard]] client::Opcode before_motd() noexcept;

// SMSG_MOTD; in 1.12.1, which has none, a line of the system for each line. Nothing to show: none.
[[nodiscard]] std::vector<client::ChatPacket> motd_packets(std::string_view text);

} // namespace cm::relay
