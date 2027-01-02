// SPDX-License-Identifier: MIT
// What the entities of a map are made of, that all the subjects share. A subject keeps what is its own in components of its own, in its
// header. An entity is what its components make it: no class of them, nothing virtual.
#pragma once

#include "map/Arrival.h"
#include "map/World.h"

#include <entt/entity/entity.hpp>

#include <compare>
#include <cstdint>
#include <optional>

namespace cm::map::world
{

// An entity, for whoever keeps its name from one turn to another, or out of its map: an entt::entity is given again to another once
// free, and so is a GUID, to a player that comes back. Never kept elsewhere than in the registry's components.
struct EntityRef
{
    std::uint64_t guid = 0;
    std::uint32_t generation = 0; // 0: none

    explicit operator bool() const noexcept { return generation != 0; }
    friend auto operator<=>(EntityRef const&, EntityRef const&) = default;
};

// One among others, in a component: in the order of the GUIDs.
struct Link
{
    std::uint64_t guid = 0;
    entt::entity entity = entt::null;
};

struct Place // in its map
{
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
};

[[nodiscard]] inline bool within(Place const& a, Place const& b, float range) noexcept
{
    auto const dx = a.x - b.x;
    auto const dy = a.y - b.y;
    auto const dz = a.z - b.z;
    return (dx * dx) + (dy * dy) + (dz * dz) <= range * range;
}

// Who asks for a change: an entity, or nobody (the server itself, a service). Given at the door of the fields, which makes nothing of it.
struct Asker
{
    EntityRef who;
};

// --- Components ---

inline constexpr std::uint64_t no_session = 0; // of a player without a client, led by an AI: what it is sent goes nowhere (Controllers.h)

struct Client // of who has one, or is led by an AI in place of one
{
    std::uint64_t session = no_session;
    link::msg::AccountFact account;
    Clock::time_point account_at; // its silence counts from there
};

struct Player // with it: Character, its rows as they were given
{
    link::Faction side = link::Faction::alliance;
    std::uint32_t languages = 0; // bits
    std::uint32_t zone = 0;
    Clock::time_point entered;
};

// The values the clients are told, read by all and written by the map's door alone: MapCopy::set().
class Visible
{
public:
    explicit Visible(Fields fields) : m_fields(std::move(fields)) {}
    [[nodiscard]] Fields const& fields() const noexcept { return m_fields; }

private:
    friend class MapCopy;
    Fields m_fields;
    bool m_touched = false;
};

} // namespace cm::map::world
