// SPDX-License-Identifier: MIT
// Who decides what a player's character does. Every one of them has a controller, and nothing else tells a human's from a bot's:
//
//   PlayerController   a human: what its client says is done. Each player begins with it
//   AIController       an AI: derive from it, and possess(). It is told of what happens to its character, and has a tick() each turn of its map
//
//     possess(m, who, std::make_shared<MyBot>());     // from now on. The one before is told that it is over
//     unpossess(m, who);                              // back to a PlayerController
//
//   with a client       its player stays connected and watches: its client loses the control of its character, and of what it still says only what
//                       AIController::accepts_client_packet() lets through is heard: the chat, the logout, what it only asks, its answers to the server
//   without a client    its session is `no_session` (Entities.h): what it is sent goes nowhere
//   to act              Actor::act(): a packet, as its client would send it, with the same checks. Nothing a player may not do
//   from map to map     the controller goes along; its character is another entity there. So it keeps no entity and no Actor: it is given one each time
//   at any time         a controller may be replaced from within its own calls: it lasts until they return
#pragma once

#include "game/client/tables/gen/Tables.h"
#include "map/world/Entities.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <memory>
#include <span>

namespace cm::map::world
{

// A character, for the time of a call.
class Actor
{
public:
    Actor(MapCopy& map, entt::entity entity) : m_map(map), m_entity(entity) {}

    [[nodiscard]] MapCopy& map() const noexcept { return m_map; }
    [[nodiscard]] entt::entity entity() const noexcept { return m_entity; }
    [[nodiscard]] EntityRef ref() const { return m_map.ref(m_entity); }
    [[nodiscard]] Place const& place() const { return m_map.place(m_entity); }
    [[nodiscard]] bool is_alive() const;
    [[nodiscard]] bool is_in_combat() const;
    [[nodiscard]] bool has_client() const; // somebody watches
    // As if its client had said it. False: nobody takes this packet, in this version or where it is.
    bool act(client::Opcode opcode, std::span<const std::uint8_t> body = {}) const;

private:
    MapCopy& m_map;
    entt::entity m_entity;
};

class Controller
{
public:
    Controller() = default;
    Controller(Controller const&) = delete;
    Controller& operator=(Controller const&) = delete;
    virtual ~Controller() = default;

    [[nodiscard]] virtual bool is_player_controller() const noexcept = 0;
    [[nodiscard]] virtual bool accepts_client_packet(client::Opcode opcode) const = 0;

    // It has the character. What happened before is not told: look how it is now (Actor::is_alive()...).
    virtual void on_possess(Actor const& /*actor*/) {}
    // No more: another takes it, or it leaves the world.
    virtual void on_unpossess(Actor const& /*actor*/) {}
    virtual void tick(Actor const& /*actor*/) {}

    // Once they are done: Happenings.h.
    virtual void on_combat_start(Actor const& /*actor*/, EntityRef /*with*/) {}
    virtual void on_combat_end(Actor const& /*actor*/) {}
    virtual void on_death(Actor const& /*actor*/) {}
    virtual void on_alive(Actor const& /*actor*/) {}
};

class PlayerController final : public Controller
{
public:
    [[nodiscard]] bool is_player_controller() const noexcept override { return true; }
    [[nodiscard]] bool accepts_client_packet(client::Opcode /*opcode*/) const override { return true; }
};

class AIController : public Controller
{
public:
    [[nodiscard]] bool is_player_controller() const noexcept final { return false; }
    [[nodiscard]] bool accepts_client_packet(client::Opcode opcode) const override;
};

void possess(MapCopy& m, entt::entity who, std::shared_ptr<Controller> controller);
void unpossess(MapCopy& m, entt::entity who);
// nullptr: it is no player's character.
[[nodiscard]] Controller* controller_of(MapCopy const& m, entt::entity who);

// Whether what its client says is heard now: for World.cpp.
[[nodiscard]] bool hears_its_client(MapCopy const& m, entt::entity who, std::uint16_t packet);
// What leads it from now on (a fear, a taxi) takes the control from its client.
void reclaim_control_from_client(MapCopy& m, entt::entity who);
// Who led it (a fear, a taxi) passes the control back to its client, if there is one: it has it, unless an AI does.
void pass_control_to_client(MapCopy& m, entt::entity who);

} // namespace cm::map::world
