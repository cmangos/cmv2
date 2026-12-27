// SPDX-License-Identifier: MIT
// A command waiting in a service's database for its receiver's acknowledgement (PendingCommands.h).
#pragma once

#include <cstdint>
#include <vector>

namespace cm::store
{

struct StoredCommand
{
    std::uint64_t id = 0;     // the command id
    std::uint64_t target = 0; // the receiver: a process id, a node id, a service id
    std::uint16_t opcode = 0;
    std::vector<std::uint8_t> payload;
    std::int64_t created_at = 0; // Unix seconds

    bool operator==(StoredCommand const&) const = default;
};

} // namespace cm::store
