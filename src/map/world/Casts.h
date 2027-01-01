// SPDX-License-Identifier: MIT
// A cast as it goes, for the files that make one. The others ask Spells.h.
//
//   Spells.cpp         asked for, begun, stopped; its end when its time has gone by
//   CastRefusals.cpp   what stands in its way
//   CastEnds.cpp       paid, done, told; or failed
//   CastsByOthers.cpp  one that its player did not ask for: an aura, another spell, the world
//   Channels.cpp       one that lasts
#pragma once

#include "map/world/Aboard.h"
#include "map/world/Spells.h"

#include <vector>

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
    Place from; // its footing() then: Aboard.h
    bool channels = false;
    bool triggered = false; // by the world, not by its player: neither cost nor recovery, and not told as the others
    std::uint8_t pushed = 0; // times
    bool by_a_proc = false;  // an aura set it off: triggered
    bool without_a_start = false; // likewise: its end alone is told
    std::optional<std::int32_t> amount{}; // likewise: of its first effect
    bool repeats = false; // by itself, its player asked for the first one: Shots.h
};

// All that the formulas ask of one who casts this spell.
[[nodiscard]] spells::Caster caster_of(MapCopy const& m, entt::entity who, gamedata::Spell const& spell);
void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, spells::Refusal const& why);

// ItemEffects.cpp. By an item: it is gone, or is a consumable that would only fill what is full already.
[[nodiscard]] spells::CastResult why_not_used(MapCopy const& m, entt::entity who, entt::entity on, gamedata::Spell const& spell, ByItem const& item);
// Recoveries.cpp. It was just told: a recovery that waits for the end of the fight begins now if there is none.
void recovers_after_combat(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell);

// CastRefusals.cpp. What the checks ask, then what they leave to who has the world.
class Situation;
[[nodiscard]] spells::Refusal refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, Situation& now, entt::entity on, std::optional<ByItem> const& item);
// CastEnds.cpp.
void tell_start(MapCopy const& m, std::vector<std::uint64_t> to, entt::entity who, Cast const& cast, gamedata::Spell const& spell, std::uint32_t ms);
// Everything went well: it is paid, done, told. `at_once`: nobody heard of it yet. False: what it uses up could not be taken, and that was said.
bool finish(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell, bool at_once);
// To its player; to all, itself too. As the official servers: what fails when it ends is not said as what is stopped before. Only the latter has
// SMSG_SPELL_FAILURE, first, and that one never gives the reason of a check.
enum class Failed : std::uint8_t
{
    at_its_end,
    stopped,
};
void tell_failed(MapCopy const& m, entt::entity who, Cast const& cast, spells::Refusal const& why, Failed how);
void fail_at_its_end(MapCopy& m, entt::entity who, Cast const& cast, spells::Refusal const& why);
// What did not happen gives the global cooldown back: so does its client, whatever it is told of its failure.
void give_back_global(MapCopy& m, entt::entity who, std::uint32_t spell);
// A blow makes it last longer, and that is told: by how much; 0: not any more (Channels.cpp). Its deadline is for who has it.
Clock::duration put_back(MapCopy& m, entt::entity who, Cast& cast);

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
