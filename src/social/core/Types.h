// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <cstdint>

namespace cm::social
{

using Clock = std::chrono::steady_clock;
using Guid = std::uint32_t; // a character, in its realm
using AccountId = std::uint32_t;
using ProcessId = std::uint64_t; // a relay or a map
using RealmId = std::uint8_t;
using SessionId = std::uint64_t; // of a relay
using Epoch = std::uint64_t;     // each time a character is given to a map, one more

// Where what is for a character goes: to its relay, for it alone, whoever has that session by then.
struct Route
{
    ProcessId relay = 0;
    SessionId session = 0;
    Guid character = 0;
};

} // namespace cm::social
