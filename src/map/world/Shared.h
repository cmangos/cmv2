// SPDX-License-Identifier: MIT
// What the maps of a realm share.
#pragma once

#include "map/world/Bodies.h"
#include "map/world/Items.h"
#include "map/world/MapCopy.h"
#include "map/world/Names.h"
#include "map/world/Retention.h"
#include "map/world/Subjects.h"

#include <map>
#include <memory>
#include <vector>

namespace cm::map::world
{

struct Shared
{
    link::Expansion version;
    std::shared_ptr<Tables const> tables;
    cm::log::Log& log;
    World::Handlers handlers;
    WorldRules rules;
    Subjects subjects{};
    rules::Rules game{}; // those a server may have otherwise (rules/Rules.h): asked when they are needed, never kept

    Clock::time_point now{};
    std::uint32_t generations = 0; // given to the entities, never twice
    std::map<Guid, MapCopy*> players{}; // where each is
    Names names{};
    Bodies bodies{};
    Goods goods{};
    std::uint32_t last_trade = 0; // its number, for the clients
    std::map<MapKey, std::unique_ptr<MapCopy>> maps{}; // those where somebody is
    std::map<Guid, std::unique_ptr<MapCopy>> road{};   // those who go from one to another, each alone on where it goes: Travel.h
    std::vector<Guid> going{};   // those who are to leave for another map, at the end of the turn
    Departures departures{};     // the movements that are held: Retention.h
    std::vector<Guid> leaving{}; // their time is over: told at the end of the turn

    struct Packet
    {
        std::vector<std::uint64_t> sessions;
        client::Opcode opcode{};
        Bytes body;
    };
    bool holds = false; // the first time of a turn: what is sent waits
    std::vector<Packet> held{};

    void send(std::vector<std::uint64_t> sessions, client::Opcode opcode, Bytes body);
    void release();
    [[nodiscard]] std::optional<std::uint64_t> session_of(Guid guid) const;
};

} // namespace cm::map::world
