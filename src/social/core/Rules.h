// SPDX-License-Identifier: MIT
// What the two factions may do together, and what differs with the version of the game. This is the one place that says whether the
// Horde and the Alliance are apart: everything else asks here.
#pragma once

#include <cm/link/Expansion.h>
#include <cm/link/msg/SocialPeople.h>

#include <cstdint>

namespace cm::social
{

enum class Together : std::uint8_t
{
    whisper,
    channel,
    friends,
    who,
    group,
    guild,
};

struct RealmRules
{
    link::Expansion expansion = link::Expansion::classic;
    // What the two factions share: a bit for each Together. Nothing, as in the original game. The game masters are above it: who asks
    // sees to that.
    std::uint8_t shared = 0;

    [[nodiscard]] bool share(Together what) const noexcept { return (shared >> static_cast<unsigned>(what) & 1U) != 0; }
    void set_shared(Together what) noexcept { shared = static_cast<std::uint8_t>(shared | 1U << static_cast<unsigned>(what)); }
    // How many friends, how many ignored: what its client can hold.
    [[nodiscard]] link::msg::ContactCaps contacts() const noexcept { return link::msg::contact_caps_by_default(expansion); }
    // In a party that is no raid, anyone may send a raid warning.
    [[nodiscard]] bool party_raid_warnings() const noexcept { return expansion == link::Expansion::tbc; }
};

} // namespace cm::social
