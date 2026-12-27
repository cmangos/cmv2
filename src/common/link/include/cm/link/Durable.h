// SPDX-License-Identifier: MIT
// What numbered durable writes are made of, on both sides: an entity (a character),
// the epoch of its lease, and a seq that starts at 1 at each lease grant. The sender's side is DurableOutbox.h, the
// receiver's side DurableInbox.h.
#pragma once

#include <cstdint>

namespace cm::link
{

using Entity = std::uint32_t; // a character's GUID: limits::min_character .. limits::max_character
using Epoch = std::uint64_t;  // the epoch of the writer's lease on the entity
using Seq = std::uint32_t;    // 1, 2, 3... within one epoch; 0 = none

// One numbered write about one entity.
struct Numbered
{
    Entity entity = 0;
    Epoch epoch = 0;
    Seq seq = 0;

    bool operator==(const Numbered&) const = default;
};

// An entity under the epoch of the lease its writer holds.
struct Held
{
    Entity entity = 0;
    Epoch epoch = 0;

    bool operator==(const Held&) const = default;
};

} // namespace cm::link
