// SPDX-License-Identifier: MIT
// What the two factions may do together, and what differs with the version of the game. This is the one place that says whether the
// Horde and the Alliance are apart: everything else asks here.
#pragma once

#include <cm/link/Expansion.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialPeople.h>

#include <chrono>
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

    // A friend that goes to another zone, or is away, is told of at once. The clients before 3.3.5a learn it with their list.
    [[nodiscard]] bool tells_where_friends_are() const noexcept { return expansion == link::Expansion::wotlk; }

    // --- Groups ---

    // Who leaves the game is out of its party until 2.4.3; in 3.3.5a it stays in it, offline. It is the store that does it.
    [[nodiscard]] bool who_quits_leaves_its_party() const noexcept { return link::msg::who_quits_leaves_its_party(expansion); }
    // A leader is gone, and others play: how long it keeps the lead. In a party it lost it at once until 2.4.3: a second here, for when a
    // map falls all of them go, one after the other, and none is to take the lead from another meanwhile.
    [[nodiscard]] std::chrono::milliseconds leader_wait(bool raid) const noexcept
    {
        return raid || expansion == link::Expansion::wotlk ? std::chrono::minutes{2} : std::chrono::milliseconds{1'000};
    }
    // One who has a group already hears that somebody tried to invite it. Only 3.3.5a's client has the words.
    [[nodiscard]] bool tells_who_has_a_group() const noexcept { return expansion == link::Expansion::wotlk; }
    // Who speaks to a group it is not in is told so, an add-on too. Only 3.3.5a's client has the words.
    [[nodiscard]] bool tells_who_has_no_group() const noexcept { return expansion == link::Expansion::wotlk; }
    // Below this level, nobody is invited to a raid who does not let himself be. 0: whatever its level.
    [[nodiscard]] std::uint8_t raid_level() const noexcept { return expansion == link::Expansion::wotlk ? 10 : 0; }
};

} // namespace cm::social
