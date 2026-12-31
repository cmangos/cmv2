// SPDX-License-Identifier: MIT
// One copy of one map of a realm: the registry of its entities, where they are, what is due. Written by one thread. It lasts as long as
// somebody is in it.
//
// Its turn has two times. First what changes: what is due, then the steps of the subjects, then who sees whom; what is sent meanwhile
// waits. Then what is sent, and nothing changes any more. The packets of the clients come between two turns, and may change everything.
//
// Entities may be added and removed at will, several in a turn, by what is due, by a packet, by Step::act: those who see them are told once,
// at its end. Not while a registry is walked through (gather them first), nor in Step::send.
#pragma once

#include "map/world/Deadlines.h"
#include "map/world/Entities.h"

#include <entt/entity/registry.hpp>

#include <cmath>
#include <compare>
#include <cstddef>
#include <span>
#include <unordered_map>
#include <vector>

namespace cm::map::world
{

struct Shared;

struct MapKey // in its realm
{
    std::uint32_t map = 0;
    std::uint32_t copy = 0; // 0 but for instances
    friend auto operator<=>(MapKey const&, MapKey const&) = default;
};

class MapCopy
{
public:
    MapCopy(Shared& shared, MapKey key) : m_shared(shared), m_key(key) {}
    MapCopy(MapCopy const&) = delete;
    MapCopy& operator=(MapCopy const&) = delete;

    [[nodiscard]] MapKey key() const noexcept { return m_key; }
    [[nodiscard]] Shared& shared() noexcept { return m_shared; }
    [[nodiscard]] Shared const& shared() const noexcept { return m_shared; }
    [[nodiscard]] entt::registry& registry() noexcept { return m_registry; }
    [[nodiscard]] entt::registry const& registry() const noexcept { return m_registry; }
    [[nodiscard]] Clock::time_point now() const noexcept;
    // Any time of it, likewise.
    [[nodiscard]] static std::uint32_t ms_at(Clock::time_point at) noexcept;
    // Our clock as the clients read it. Turns over every 49 days: compared by the difference.
    [[nodiscard]] std::uint32_t now_ms() const noexcept;

    // --- Its entities ---

    // Seen from the end of the turn on. Its fields as they are given have been told to nobody.
    entt::entity add(std::uint64_t guid, Place const& place, Fields fields);
    void remove(entt::entity entity);
    [[nodiscard]] std::size_t size() const noexcept { return m_index.size(); }
    // Nobody plays there: it ends, with whatever is left on it.
    [[nodiscard]] bool is_deserted() const { return m_registry.view<Client const>().empty(); }
    [[nodiscard]] EntityRef ref(entt::entity entity) const { return m_registry.get<EntityRef>(entity); }
    // entt::null: not here, or no more.
    [[nodiscard]] entt::entity find(EntityRef ref) const;
    [[nodiscard]] entt::entity find(std::uint64_t guid) const;

    [[nodiscard]] Place const& place(entt::entity entity) const { return m_registry.get<Located>(entity).place; }
    void put(entt::entity entity, Place const& place);
    // It looks around at the end of this turn, though it did not move: whom it may see changed, or who may see it.
    void look_again(entt::entity entity);

    // --- The one door to its fields ---

    // Compares, writes, marks: whoever sees it is told at the end of the turn. False: it was so already.
    bool set(entt::entity entity, client::Field field, std::uint32_t value, Asker by, std::uint16_t offset = 0);
    bool set_float(entt::entity entity, client::Field field, float value, Asker by);
    [[nodiscard]] Asker by(entt::entity entity) const { return {ref(entity)}; }
    [[nodiscard]] Fields const& fields(entt::entity entity) const { return m_registry.get<Visible>(entity).fields(); }
    [[nodiscard]] std::uint32_t get(entt::entity entity, client::Field field, std::uint16_t offset = 0) const { return fields(entity).get(field, offset); }
    bool set_guid(entt::entity entity, client::Field field, std::uint64_t guid, Asker by, std::uint16_t offset = 0);
    // Something of its own changed that is no field of its (Inventory.h): its client is told at the end of the turn too.
    void touch(entt::entity entity);

    // --- Who is around ---

    // f(Link) for whatever is within `range`, itself too; by cell, then by GUID.
    template <class F>
    void around(Place const& at, float range, F const& f) const
    {
        auto const reach = static_cast<std::int32_t>(std::ceil(range / cell_size));
        auto const x = cell_at(at.x);
        auto const y = cell_at(at.y);
        for (auto i = x - reach; i <= x + reach; ++i)
            for (auto j = y - reach; j <= y + reach; ++j)
                if (auto const cell = m_cells.find(cell_of(i, j)); cell != m_cells.end())
                    for (auto const& one : cell->second)
                        if (within(place(one.entity), at, range))
                            f(one);
    }

    // --- Later ---

    // Due at the first turn from then on. Its number, for who may give it up: Deadlines.h.
    std::uint64_t later(Clock::time_point at, entt::entity entity, Due due) { return m_deadlines.add(at, ref(entity), due); }

    // --- What is sent ---

    void send(std::vector<std::uint64_t> sessions, client::Opcode opcode, Bytes body) const;
    void send(entt::entity to, client::Opcode opcode, Bytes body) const; // nothing without a client

    // --- The turn, and what goes with it: World.cpp, Sight.cpp ---

    void run_deadlines();
    // Those who went far enough since they looked, or never did, by GUID; to be marked by looked().
    [[nodiscard]] std::vector<Link> take_movers();
    void looked(entt::entity entity) { m_registry.get<Located>(entity).looked_from = place(entity); }
    // Those whose fields changed, by GUID; to be marked by told() once they are.
    [[nodiscard]] std::vector<Link> take_changed();
    void told(entt::entity entity);

private:
    struct Located
    {
        Place place;
        std::uint32_t cell = 0;
        std::optional<Place> looked_from; // nothing: it has not looked yet
        bool moved = false;               // among m_movers
    };
    static constexpr float cell_size = 64;
    static std::int32_t cell_at(float x) noexcept { return static_cast<std::int32_t>(std::floor(x / cell_size)); }
    static std::uint32_t cell_of(std::int32_t x, std::int32_t y) noexcept
    {
        return std::uint32_t{static_cast<std::uint16_t>(x)} << 16U | static_cast<std::uint16_t>(y);
    }
    [[nodiscard]] bool to_look(Located const& at) const;
    void note_moved(entt::entity entity, Located& at);

    Shared& m_shared;
    MapKey m_key;
    entt::registry m_registry;
    std::unordered_map<std::uint64_t, entt::entity> m_index;
    std::unordered_map<std::uint32_t, std::vector<Link>> m_cells; // each by GUID
    std::vector<EntityRef> m_movers;
    std::vector<EntityRef> m_changed;
    Deadlines m_deadlines;
    std::vector<Deadline> m_due; // its buffer is kept
};

// In a list by GUID. False: it was there already, or was not.
bool insert(std::vector<Link>& list, Link const& one);
bool erase(std::vector<Link>& list, std::uint64_t guid);
[[nodiscard]] bool contains(std::vector<Link> const& list, std::uint64_t guid);

} // namespace cm::map::world
