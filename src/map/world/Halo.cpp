// SPDX-License-Identifier: MIT
// The light around who comes into the world, at its login and from another map; not when it is moved on its map. It is a spell of the client
// that does nothing: its own client and those who see it are told that it is cast. Those learn of the player at the end of the turn, so it is
// told after that.
#include "game/client/packets/Spells.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

namespace cm::map::world
{

using client::Opcode;

namespace
{

constexpr std::uint32_t light = 836;       // the client's own name for it: LOGINEFFECT
constexpr std::uint32_t on_a_unit = 0x02; // SpellTargets::mask; and it names none

struct Halo // until the end of the turn
{
};

void shine(MapCopy& m)
{
    for (auto const who : m.registry().view<Halo>())
    {
        auto const guid = m.ref(who).guid;
        client::SpellStart start;
        start.head = {.source = guid, .caster = guid, .spell = light, .count = 0, .flags = client::cast_flag::start};
        client::SpellGo go;
        go.head = {.source = guid, .caster = guid, .spell = light, .count = 0, .flags = client::cast_flag::go};
        go.server_ms = m.now_ms();
        go.hits.push_back(guid);
        go.targets.mask = on_a_unit;
        if (auto const body = client::write_spell_start(start))
            m.send(watchers(m, who, true), Opcode::SMSG_SPELL_START, *body);
        if (auto const body = client::write_spell_go(go))
            m.send(watchers(m, who, true), Opcode::SMSG_SPELL_GO, *body);
    }
    m.registry().clear<Halo>();
}

} // namespace

void halo(Subjects& to)
{
    to.arrived([](MapCopy& m, entt::entity who) { m.registry().emplace<Halo>(who); });
    to.step(Step::send, &shine);
}

} // namespace cm::map::world
