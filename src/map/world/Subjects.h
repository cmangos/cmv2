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
// What it keeps of an entity: a component of its own (struct Duel), added in to.enters(), in to.lands() or when it is needed, gone with the
// entity.
//      m.registry().emplace<Duel>(who); m.registry().try_get<Duel>(who)
// What it keeps of a map: m.registry().ctx().emplace<Duels>(). What it keeps of the realm: a member of Shared (Shared.h).
//
// A player goes from map to map (Travel.h), and is another entity on each. What becomes of a component of it is said in one line:
//      to.carries<Auras>();     it goes with it, as it is: what it is, whatever the map. Made in to.enters(), once, from its rows
//      to.lands(&start_clock);  it is new on each map: what it does there. Made in to.lands(), after to.enters() at its login
//      to.departs(&stop_cast);  something is to end first, that is told or that shows in its fields: it is still on the map it leaves
//      and nothing at all       it stays behind: right for what lasts a moment only
// Its fields go with it, all of them; its deadlines do not, nor what names an entity of the map it leaves. So what ends in time keeps the hour
// when it does, is carried, and calls m.later() in to.lands():
//
//          void land(MapCopy& m, entt::entity who)
//          {
//              for (auto& aura : m.registry().get<Auras>(who).all)
//              {
//                  if (!is_on_the_road(m, who))
//                      aura.until += time_on_the_road(m, who); // no time went by for it; a cooldown is left as it is: it went on
//                  m.later(aura.until, who, &expire);
//              }
//          }
//
// The road between two maps is one of them, where no turn is run: to.lands() goes there too, to.saves() and the facts of a player as well. What
// is left of an aura there: until + time_on_the_road() - now().
//
// What happens to them (a blow, a death, an aura that goes) is heard of, once it is done: to.hears<Died>(&mourn), Happenings.h.
//
// The rules that hold for all:
//   - a value the clients see is changed by m.set(who, field, value, m.by(asker)) and in no other way; a place, by m.put()
//   - what happens later is m.later(time, who, &function): nothing is looked at every turn to see whether its time came
//   - an entity kept elsewhere than in a component is an EntityRef (m.ref(), m.find()), never an entt::entity; in a component too, unless
//     the subject takes it out when the entity goes
//   - to tell: m.send(who, ...) its own client; m.send(watchers(m, who, true), ...) all who see it (Sight.h); hearers() around it (Chat.h)
//   - no opcode of the client is taken twice, no command either: the world does not start
//   - an opcode or a field that a version lacks is left out by packet() and set(): no test of the version for that
//   - of its rows: what they gave at the entry is m.registry().get<Character>(who); to.saves() writes them as they are now. Those of its
//     spells, its skills, its bar, its home (Book.h, Actions.cpp), its items and its money (Items.h) are changed in there at once: there is
//     nothing to write
//   - a file above 600 lines is two subjects
#pragma once

#include "game/client/Handlers.h"
#include "map/world/Commands.h"
#include "map/world/Happenings.h"
#include "map/world/MapCopy.h"

#include <array>
#include <span>
#include <utility>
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

enum class On : std::uint8_t
{
    a_map,
    the_road_too, // between two maps, where its client knows nothing of the world: Travel.h
};

class Subjects
{
public:
    using OnPacket = void (*)(MapCopy&, entt::entity, Packet const&);
    using OnStep = void (*)(MapCopy&);
    using OnEntity = void (*)(MapCopy&, entt::entity);
    using OnSeen = void (*)(MapCopy const&, entt::entity viewer, entt::entity what);
    using OnSave = void (*)(MapCopy const&, entt::entity, Character&);
    using OnBlow = void (*)(MapCopy&, Blow const&);
    using Carry = void (*)(entt::registry& from, entt::entity, entt::registry& to, entt::entity);

    Subjects(); // all those of Subjects.inc, for the version of who asks

    void packet(client::Opcode opcode, OnPacket handler, On where = On::a_map); // throws std::logic_error when it is taken
    void step(Step step, OnStep system) { m_steps.at(static_cast<std::size_t>(step)).push_back(system); }
    void enters(OnEntity hook) { m_enters.push_back(hook); }    // a player is made from its rows, its client was told nothing yet
    void lands(OnEntity hook) { m_lands.push_back(hook); }      // it is on a map, the first or another, its client was told nothing of it yet
    void arrived(OnEntity hook) { m_arrived.push_back(hook); }  // its client has its player, on each map
    void seen(OnSeen hook) { m_seen.push_back(hook); }          // a client was just told that another is there: in Step::send
    void leaves(OnEntity hook) { m_leaves.push_back(hook); }    // it is about to go out of the world
    void departs(OnEntity hook) { m_departs.push_back(hook); }  // it is about to leave for another map
    template <class Component>
    void carries()
    {
        m_carried.push_back([](entt::registry& from, entt::entity before, entt::registry& to, entt::entity after) {
            if (auto* const its = from.try_get<Component>(before))
                to.emplace_or_replace<Component>(after, std::move(*its));
        });
    }
    void dresses(OnEntity hook) { m_dressing.push_back(hook); } // what it wears changed: worn() of Items.h
    void saves(OnSave hook) { m_saves.push_back(hook); }        // its rows, as they are now
    void strikes(OnBlow hook) { m_strikes.push_back(hook); }    // a blow is about to be told and to do what it does: Blows.h
    // Something happened, on any map: void mourn(MapCopy&, Died const&). See Happenings.h.
    template <class E>
    void hears(Hears<E> hook)
    {
        std::get<AllHear<E>>(m_hears).push_back(hook);
    }
    void command(Command command) { m_commands.add(command); }

    [[nodiscard]] OnPacket find(std::uint16_t number, On where = On::a_map) const noexcept;
    [[nodiscard]] std::vector<OnStep> const& steps(Step step) const { return m_steps.at(static_cast<std::size_t>(step)); }
    [[nodiscard]] std::vector<OnEntity> const& entering() const noexcept { return m_enters; }
    [[nodiscard]] std::vector<OnEntity> const& landing() const noexcept { return m_lands; }
    [[nodiscard]] std::vector<OnSeen> const& seeing() const noexcept { return m_seen; }
    [[nodiscard]] std::vector<OnEntity> const& departing() const noexcept { return m_departs; }
    [[nodiscard]] std::vector<OnEntity> const& leaving() const noexcept { return m_leaves; }
    [[nodiscard]] std::vector<Carry> const& carrying() const noexcept { return m_carried; }
    [[nodiscard]] std::vector<OnEntity> const& arriving() const noexcept { return m_arrived; }
    [[nodiscard]] std::vector<OnEntity> const& dressing() const noexcept { return m_dressing; }
    [[nodiscard]] std::vector<OnSave> const& saving() const noexcept { return m_saves; }
    [[nodiscard]] std::vector<OnBlow> const& striking() const noexcept { return m_strikes; }
    template <class E>
    [[nodiscard]] AllHear<E> const& hearing() const noexcept
    {
        return std::get<AllHear<E>>(m_hears);
    }
    [[nodiscard]] Commands const& commands() const noexcept { return m_commands; }

private:
    struct Handler
    {
        OnPacket run = nullptr;
        On where = On::a_map;
        explicit operator bool() const noexcept { return run != nullptr; }
    };
    client::HandlerTable<Handler> m_packets;
    std::array<std::vector<OnStep>, 3> m_steps;
    std::vector<OnEntity> m_enters;
    std::vector<OnEntity> m_lands;
    std::vector<OnSeen> m_seen;
    std::vector<OnEntity> m_departs;
    std::vector<OnEntity> m_leaves;
    std::vector<Carry> m_carried;
    std::vector<OnEntity> m_arrived;
    std::vector<OnSave> m_saves;
    std::vector<OnEntity> m_dressing;
    std::vector<OnBlow> m_strikes;
    ForEach<AllHear> m_hears;
    Commands m_commands;
};

} // namespace cm::map::world
