// SPDX-License-Identifier: MIT
// The subjects of the world: moving, talking, leaving... each in a file of its own.
//
// To add one, "duels":
//
//   1. Duels.cpp, and Duels.h if others need it. The build finds them. In namespace cm::map::world, a function with the subject's name
//      says what it takes part in:
//
//          void duels(Subjects& to)
//          {
//              to.packet(Opcode::CMSG_DUEL_ACCEPTED, &on_accepted);  // void on_accepted(MapCopy&, entt::entity who, Packet const&)
//              to.step(Step::act, &count_down);                      // void count_down(MapCopy&): every turn, on every map
//              to.command({"duel", &challenge});                     // void challenge(MapCopy&, entt::entity who, Arguments&)
//          }
//
//   2. One line in Subjects.inc: SUBJECT(duels). That is all.
//
// What it keeps of an entity: a component of its own (struct Duel), added in to.enters() or when it is needed, gone with the entity.
//      m.registry().emplace<Duel>(who); m.registry().try_get<Duel>(who)
// What it keeps of a map: m.registry().ctx().emplace<Duels>(). What it keeps of the realm: a member of Shared (Shared.h).
//
// The rules that hold for all:
//   - a value the clients see is changed by m.set(who, field, value, m.by(asker)) and in no other way; a place, by m.put()
//   - what happens later is m.later(time, who, &function): nothing is looked at every turn to see whether its time came
//   - an entity kept elsewhere than in a component is an EntityRef (m.ref(), m.find()), never an entt::entity; in a component too, unless
//     the subject takes it out when the entity goes
//   - to tell: m.send(who, ...) its own client; m.send(watchers(m, who, true), ...) all who see it (Sight.h); hearers() around it (Chat.h)
//   - no opcode of the client is taken twice, no command either: the world does not start
//   - an opcode or a field that a version lacks is left out by packet() and set(): no test of the version for that
//   - of its rows: what they gave at the entry is m.registry().get<Character>(who); to.saves() writes them as they are now
//   - a file above 600 lines is two subjects
#pragma once

#include "game/client/Handlers.h"
#include "map/world/Commands.h"
#include "map/world/MapCopy.h"

#include <array>
#include <span>
#include <vector>

namespace cm::map::world
{

struct Packet // of a client
{
    std::uint16_t number = 0;
    std::span<const std::uint8_t> body;
};

enum class Step : std::uint8_t // of a turn, in this order; in each, the subjects go in the order of Subjects.inc
{
    act,   // whatever changes; what was due is done
    sight, // who sees whom, from where they all are now
    send,  // what changed: nothing changes any more
};

class Subjects
{
public:
    using OnPacket = void (*)(MapCopy&, entt::entity, Packet const&);
    using OnStep = void (*)(MapCopy&);
    using OnEntity = void (*)(MapCopy&, entt::entity);
    using OnSave = void (*)(MapCopy const&, entt::entity, Character&);

    Subjects(); // all those of Subjects.inc, for the version of who asks

    void packet(client::Opcode opcode, OnPacket handler); // throws std::logic_error when it is taken
    void step(Step step, OnStep system) { m_steps.at(static_cast<std::size_t>(step)).push_back(system); }
    void enters(OnEntity hook) { m_enters.push_back(hook); }    // a player is made, its client was told nothing yet
    void arrived(OnEntity hook) { m_arrived.push_back(hook); }  // its client has its player
    void saves(OnSave hook) { m_saves.push_back(hook); }        // its rows, as they are now
    void command(Command command) { m_commands.add(command); }

    [[nodiscard]] OnPacket find(std::uint16_t number) const noexcept;
    [[nodiscard]] std::vector<OnStep> const& steps(Step step) const { return m_steps.at(static_cast<std::size_t>(step)); }
    [[nodiscard]] std::vector<OnEntity> const& entering() const noexcept { return m_enters; }
    [[nodiscard]] std::vector<OnEntity> const& arriving() const noexcept { return m_arrived; }
    [[nodiscard]] std::vector<OnSave> const& saving() const noexcept { return m_saves; }
    [[nodiscard]] Commands const& commands() const noexcept { return m_commands; }

private:
    client::HandlerTable<OnPacket> m_packets;
    std::array<std::vector<OnStep>, 3> m_steps;
    std::vector<OnEntity> m_enters;
    std::vector<OnEntity> m_arrived;
    std::vector<OnSave> m_saves;
    Commands m_commands;
};

} // namespace cm::map::world
