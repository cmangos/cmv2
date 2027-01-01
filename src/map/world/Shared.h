// SPDX-License-Identifier: MIT
// What the maps of a realm share.
#pragma once

#include "map/world/Bodies.h"
#include "map/world/Items.h"
#include "map/world/Mail.h"
#include "map/world/MapCopy.h"
#include "map/world/Names.h"
#include "map/world/Retention.h"
#include "map/world/Subjects.h"
#include "map/world/Transports.h"
#include "map/world/Weather.h"

#include <chrono>
#include <cmath>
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
    std::shared_ptr<rules::Game const> own{}; // the tables of the rules of its realm; nothing: those of `tables`
    std::optional<spells::Companions> companions{}; // what comes with its spells, by these; nothing: as the original game has it
    rules::Rules game{}; // those a server may have otherwise (rules/Rules.h): asked when they are needed, never kept

    Clock::time_point now{};
    std::uint32_t generations = 0; // given to the entities, never twice
    std::map<Guid, MapCopy*> players{}; // where each is
    Names names{};
    Bodies bodies{};
    Goods goods{};
    std::map<Guid, PostOffice> posts{}; // of those who asked something of it
    Weathers weathers{};
    Fleet fleet{};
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
    bool something_happened = false; // on one of the maps: Happenings.h
    bool holds = false; // the first time of a turn: what is sent waits
    std::vector<Packet> held{};

    [[nodiscard]] gamedata::BaseStats const* base_stats() const
    {
        auto const* const growth = tables->growth(version);
        return own && own->base ? &*own->base : growth != nullptr ? &growth->base : nullptr;
    }
    [[nodiscard]] gamedata::StartPlaces const& start_places() const { return own ? own->places : tables->start_places(); }
    [[nodiscard]] gamedata::StartBars const& start_bars() const { return own ? own->bars : tables->start_bars(); }
    [[nodiscard]] gamedata::StartStats const& start_stats() const { return own ? own->stats : tables->stats(); }

    [[nodiscard]] gamedata::Forms const& forms() const { return tables_of_rules().forms; }

    [[nodiscard]] rules::Game const& tables_of_rules() const { return own ? *own : rules::original_game(version); }

    void send(std::vector<std::uint64_t> sessions, client::Opcode opcode, Bytes body);
    void release();
    [[nodiscard]] std::optional<std::uint64_t> session_of(Guid guid) const;
};

template <class E>
std::vector<Hears<E>> const& subjects_that_hear(MapCopy const& m)
{
    return m.shared().subjects.hearing<E>();
}

// What a server may have otherwise, as it is now.
[[nodiscard]] inline float yards_of(MapCopy const& m, rules::Rule rule)
{
    return static_cast<float>(m.shared().game.of(rule));
}
[[nodiscard]] inline std::chrono::milliseconds time_of(MapCopy const& m, rules::Rule rule)
{
    return std::chrono::milliseconds{std::llround(m.shared().game.of(rule) * 1000)};
}

} // namespace cm::map::world
