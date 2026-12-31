// SPDX-License-Identifier: MIT
// Two that fight a duel, 1 and 2, and a third one that looks on.
#pragma once

#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Duels.h"
#include "game/client/packets/Objects.h"
#include "map/world/Duels.h"

namespace cm::map::test
{

class Two : public Play
{
public:
    explicit Two(Expansion given, std::uint8_t first_level = 10) : Play(given)
    {
        enter(1, warrior, {id::duel}, first_level);
        enter(2, priest, {id::duel}, 60, home_x + 10);
        enter(3, priest, {id::duel}, 60, home_x + 20);
        turn();
        told.clear();
    }
    void ask(Guid who = 1, Guid whom = 2)
    {
        cast(who, id::duel, whom);
        turn();
    }
    [[nodiscard]] std::uint64_t flag(Guid of = 1) { return field(of, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(of, Field::PLAYER_DUEL_ARBITER, 1)} << 32U; }
    void answer(Guid who, Opcode opcode, std::uint64_t to) { say(who, opcode, client::write_object_guid(to)); }
    void fight()
    {
        ask();
        answer(2, Opcode::CMSG_DUEL_ACCEPTED, flag());
        wait(3100ms);
    }
    [[nodiscard]] bool fighting() { return world::are_fighting(map(1), entity(1), entity(2)) && world::are_fighting(map(2), entity(2), entity(1)); }
    [[nodiscard]] int complete(Guid who) const
    {
        auto const all = heard(who, Opcode::SMSG_DUEL_COMPLETE);
        return all.size() == 1 ? all[0].at(0) : -1;
    }
    [[nodiscard]] bool is_over() { return flag(1) == 0 && flag(2) == 0 && field(1, Field::PLAYER_DUEL_TEAM) == 0 && field(2, Field::PLAYER_DUEL_TEAM) == 0 && !fighting(); }
};

} // namespace cm::map::test
