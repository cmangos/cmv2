// SPDX-License-Identifier: MIT
// A cast as it goes, for the files that make one: Spells.cpp, Channels.cpp. The others ask Spells.h.
#pragma once

#include "map/world/Spells.h"

namespace cm::map::world
{

struct Cast // the one it casts, or channels
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0;
    client::SpellTargets targets;
    EntityRef on; // nothing: no unit
    std::optional<ByItem> item;
    Clock::time_point since;
    Clock::time_point until;
    std::uint64_t deadline = 0;
    Place from;
    bool channels = false;
    bool triggered = false; // by the world, not by its player: neither cost nor recovery, and not told as the others
    std::uint8_t pushed = 0; // times
    bool by_a_proc = false;  // an aura set it off: triggered
    bool without_a_start = false; // likewise: its end alone is told
    std::optional<std::int32_t> amount{}; // likewise: of its first effect
};

// All that the formulas ask of one who casts this spell.
[[nodiscard]] spells::Caster caster_of(MapCopy const& m, entt::entity who, gamedata::Spell const& spell);
void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, spells::Refusal const& why);

// AuraBreaks.cpp. What it has that ends when it does one of these (Spell::aura_interrupt_flags): stealth, a feigned death... Not what the very spell it casts
// gave it.
void end_by_an_action(MapCopy& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t what);

// Channels.cpp. Its time begins: shown, told.
void begin_channel(MapCopy& m, entt::entity who, Cast cast, std::uint32_t ms);
void end_channel(MapCopy& m, entt::entity who);
void push_channel_back(MapCopy& m, entt::entity who);
// How much less a blow leaves of a cast that was hit so many times: before 3.3.5a, a second, then a fifth of one less each time.
[[nodiscard]] constexpr int blow_before_wotlk(std::uint8_t times) noexcept
{
    return times >= 4 ? 200 : 1000 - (200 * times);
}

} // namespace cm::map::world
