// SPDX-License-Identifier: MIT
#include "map/world/MapCopy.h"

#include "map/world/Happenings.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace cm::map::world
{

bool insert(std::vector<Link>& list, Link const& one)
{
    auto const at = std::ranges::lower_bound(list, one.guid, {}, &Link::guid);
    if (at != list.end() && at->guid == one.guid)
        return false;
    list.insert(at, one);
    return true;
}

bool erase(std::vector<Link>& list, std::uint64_t guid)
{
    auto const at = std::ranges::lower_bound(list, guid, {}, &Link::guid);
    if (at == list.end() || at->guid != guid)
        return false;
    list.erase(at);
    return true;
}

bool contains(std::vector<Link> const& list, std::uint64_t guid)
{
    return std::ranges::binary_search(list, guid, {}, &Link::guid);
}

Clock::time_point MapCopy::now() const noexcept
{
    return m_shared.now;
}

std::uint32_t MapCopy::now_ms() const noexcept
{
    return ms_at(now());
}

std::uint32_t MapCopy::ms_at(Clock::time_point at) noexcept
{
    return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(at.time_since_epoch()).count());
}

// --- Its entities ---

entt::entity MapCopy::add(std::uint64_t guid, Place const& place, Fields fields)
{
    if (auto const before = find(guid); before != entt::null)
        remove(before);
    auto const entity = m_registry.create();
    m_index[guid] = entity;
    m_registry.emplace<EntityRef>(entity, EntityRef{.guid = guid, .generation = ++m_shared.generations});
    m_registry.emplace<Visible>(entity, std::move(fields));
    m_registry.emplace<Seen>(entity);
    auto& at = m_registry.emplace<Located>(entity, Located{.place = place, .cell = cell_of(cell_at(place.x), cell_at(place.y)), .looked_from = {}, .moved = false});
    insert(m_cells[at.cell], {guid, entity});
    note_moved(entity, at);
    return entity;
}

void MapCopy::remove(entt::entity entity)
{
    leave_sight(*this, entity);
    auto const guid = ref(entity).guid;
    auto const cell = m_cells.find(m_registry.get<Located>(entity).cell);
    erase(cell->second, guid);
    if (cell->second.empty())
        m_cells.erase(cell);
    m_index.erase(guid);
    m_registry.destroy(entity);
}

entt::entity MapCopy::find(EntityRef ref) const
{
    auto const entity = find(ref.guid);
    return entity != entt::null && this->ref(entity) == ref ? entity : entt::null;
}

entt::entity MapCopy::find(std::uint64_t guid) const
{
    auto const at = m_index.find(guid);
    return at == m_index.end() ? entt::null : at->second;
}

void MapCopy::put(entt::entity entity, Place const& place)
{
    auto& at = m_registry.get<Located>(entity);
    at.place = place;
    if (auto const cell = cell_of(cell_at(place.x), cell_at(place.y)); cell != at.cell)
    {
        auto const guid = ref(entity).guid;
        auto const before = m_cells.find(at.cell);
        erase(before->second, guid);
        if (before->second.empty())
            m_cells.erase(before);
        insert(m_cells[cell], {guid, entity});
        at.cell = cell;
    }
    note_moved(entity, at);
}

void MapCopy::look_again(entt::entity entity)
{
    auto& at = m_registry.get<Located>(entity);
    at.looked_from.reset();
    note_moved(entity, at);
}

bool MapCopy::to_look(Located const& at) const
{
    return !at.looked_from || !within(*at.looked_from, at.place, m_shared.rules.look_again);
}

void MapCopy::note_moved(entt::entity entity, Located& at)
{
    if (at.moved || !to_look(at))
        return;
    at.moved = true;
    m_movers.push_back(ref(entity));
}

std::vector<Link> MapCopy::take_movers()
{
    std::vector<Link> out;
    for (auto const& one : std::exchange(m_movers, {}))
        if (auto const entity = find(one); entity != entt::null)
        {
            auto& at = m_registry.get<Located>(entity);
            at.moved = false;
            if (to_look(at)) // it may have come back
                out.push_back({one.guid, entity});
        }
    std::ranges::sort(out, {}, &Link::guid);
    return out;
}

// --- Its fields ---

bool MapCopy::set(entt::entity entity, client::Field field, std::uint32_t value, Asker /*by*/, std::uint16_t offset)
{
    auto& visible = m_registry.get<Visible>(entity);
    bool const marked = visible.m_fields.changed() || visible.m_touched;
    if (!visible.m_fields.set(field, value, offset))
        return false;
    if (!marked)
        m_changed.push_back(ref(entity));
    return true;
}

bool MapCopy::set_float(entt::entity entity, client::Field field, float value, Asker by)
{
    return set(entity, field, std::bit_cast<std::uint32_t>(value), by);
}

bool MapCopy::set_guid(entt::entity entity, client::Field field, std::uint64_t guid, Asker by, std::uint16_t offset)
{
    bool const low = set(entity, field, static_cast<std::uint32_t>(guid), by, offset);
    bool const high = set(entity, field, static_cast<std::uint32_t>(guid >> 32U), by, static_cast<std::uint16_t>(offset + 1));
    return low || high;
}

void MapCopy::touch(entt::entity entity)
{
    auto& visible = m_registry.get<Visible>(entity);
    if (!visible.m_fields.changed() && !visible.m_touched)
        m_changed.push_back(ref(entity));
    visible.m_touched = true;
}

void MapCopy::told(entt::entity entity)
{
    auto& visible = m_registry.get<Visible>(entity);
    visible.m_fields.told();
    visible.m_touched = false;
}

std::vector<Link> MapCopy::take_changed()
{
    std::vector<Link> out;
    for (auto const& one : std::exchange(m_changed, {}))
        if (auto const entity = find(one); entity != entt::null && (fields(entity).changed() || m_registry.get<Visible>(entity).m_touched))
            out.push_back({one.guid, entity});
    std::ranges::sort(out, {}, &Link::guid);
    // Told in between, then changed again: there twice.
    auto const twice = std::ranges::unique(out, {}, &Link::guid);
    out.erase(twice.begin(), twice.end());
    return out;
}

// --- Later, and what is sent ---

void MapCopy::run_deadlines()
{
    m_due.clear();
    m_deadlines.take(now(), m_due);
    for (auto const& one : m_due) // one added meanwhile waits for the next turn
        if (auto const entity = find(one.of); entity != entt::null)
        {
            one.due(*this, entity, one);
            tell_happenings(m_shared);
        }
}

void MapCopy::send(std::vector<std::uint64_t> sessions, client::Opcode opcode, Bytes body) const
{
    m_shared.send(std::move(sessions), opcode, std::move(body));
}

void MapCopy::send(entt::entity to, client::Opcode opcode, Bytes body) const
{
    if (auto const* const client = m_registry.try_get<Client>(to))
        send(std::vector{client->session}, opcode, std::move(body));
}

} // namespace cm::map::world
