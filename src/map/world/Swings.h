// SPDX-License-Identifier: MIT
// A player that strikes by itself, swing after swing, whom it attacks: what its client asks, when each hand strikes. What a strike does: WeaponBlows.h.
//
//   asked      CMSG_ATTACKSWING always has an answer, in this order: the end of the attack on another one (SMSG_ATTACKSTOP); what is in the way, too far or
//              turned away; SMSG_ATTACKSTART, in range or not. One it may not strike, or a dead one: the refusal, then SMSG_ATTACKSTOP
//   stopped    CMSG_ATTACKSTOP is answered by SMSG_ATTACKSTOP, even when it was not attacking. So does a target that died or may not be struck any more, the
//              end of a duel (cancel_attack()), its own death, its leaving
//   in range   the reach of the two and a yard and a third, five yards at least; some more while both run. It looks at whom it strikes, within 60 degrees.
//              Else it strikes as soon as it can; it is told so once, and again only after a strike or a new CMSG_ATTACKSWING
//   the hands  each at the speed of its weapon. The main one strikes at once if it has had the time since its last strike, attacking or not; the other one after
//              half of its own. Never the two within a fifth of a second
//   faster     what is left to wait changes by as much as the whole swing does (swing_times_changed()). Another weapon in the hand begins a whole swing
//   who parries strikes sooner (combat::after_a_parry)
//   casting    it does not strike; the swings that came due wait for the end. A spell that breaks the rhythm (its interrupt flag 0x8) makes both begin again,
//              when it goes: swings_after_cast()
//
// Nothing is looked at for who does not attack; who does has one deadline, ten a second while something is in its way.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

[[nodiscard]] bool is_attacking(MapCopy const& m, entt::entity who);
[[nodiscard]] entt::entity attacked_by(MapCopy const& m, entt::entity who); // whom it attacks; entt::null: nobody
// As if its client had asked: for a spell that begins the attack too. False: it was refused.
bool begin_attack(MapCopy& m, entt::entity who, entt::entity on);
// Told to all who see it. False: it was attacking nobody, and nothing is told.
bool stop_attacking(MapCopy& m, entt::entity who);
// Its client is ordered to stop. Both packets go, whatever it was doing.
void cancel_attack(MapCopy& m, entt::entity who);

// --- When its hands strike ---

// Its characteristics were made again.
void swing_times_changed(MapCopy& m, entt::entity who);
// It cast this spell, asked by its player; at once or not. To be called when it goes (SMSG_SPELL_GO).
void swings_after_cast(MapCopy& m, entt::entity who, gamedata::Spell const& spell, bool at_once);
// It parried.
void strike_sooner(MapCopy& m, entt::entity who);

// --- A spell that waits for the next swing of the main hand (its attributes 0x4 and 0x400) ---

struct NextSwing
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0; // of the request
    // The main hand is to strike `on`, in range and in front. True: this did it in its place, checked again, paid and told; false: it could not be, and the hand
    // strikes as usual. It may do anything: end the attack, wait for the next swing again.
    bool (*strike)(MapCopy& m, entt::entity who, entt::entity on, NextSwing const& its) = nullptr;
    // It will not be: another took its place, or the attack stopped. Its client is to be told.
    void (*lost)(MapCopy& m, entt::entity who, NextSwing const& its) = nullptr;
};
// One at a time. It stays through who does not attack yet: its client begins the attack by itself.
void wait_for_the_swing(MapCopy& m, entt::entity who, NextSwing const& what);
[[nodiscard]] NextSwing const* waiting_for_the_swing(MapCopy const& m, entt::entity who); // null: none
// Its player gave it up. False: there was none, or another; `lost` is called.
bool give_up_the_swing(MapCopy& m, entt::entity who, std::uint32_t spell);

} // namespace cm::map::world
