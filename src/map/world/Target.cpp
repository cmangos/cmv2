// SPDX-License-Identifier: MIT
#include "map/world/Target.h"

#include "game/client/packets/WorldInfo.h"
#include "map/world/Chat.h"
#include "map/world/Sight.h"
#include "map/world/Shared.h"

#include <cmath>
#include <format>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

void on_selection(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto guid = client::read_set_selection(packet.body);
    if (!guid)
        return;
    bool const is_there = m.find(*guid) != entt::null || (*guid <= link::limits::max_character && m.shared().players.contains(static_cast<Guid>(*guid)));
    m.set_guid(who, Field::UNIT_FIELD_TARGET, is_there ? *guid : 0, m.by(who));
}

// .distance [name]: to its target, or to that player.
void distance(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const& shared = m.shared();
    auto guid = target_of(m, who);
    if (auto const name = words.rest(); !name.empty())
    {
        auto const [map, one] = player_named(m, name);
        if (map == nullptr)
            return system_line(m, who, "Nobody of this name is in the world.");
        guid = map->ref(one).guid;
    }
    if (guid == 0)
        return system_line(m, who, "Take a target first, or say a name: .distance Bob");
    auto const player = guid <= link::limits::max_character ? shared.players.find(static_cast<Guid>(guid)) : shared.players.end();
    std::string const name = player != shared.players.end() ? player->second->registry().get<Character>(player->second->find(guid)).identity.name : "Your target";
    auto const other = m.find(guid);
    if (other == entt::null)
        return system_line(m, who, std::format("{} is not on this map.", name));
    auto const& here = m.place(who);
    auto const& there = m.place(other);
    auto const x = static_cast<double>(there.x) - static_cast<double>(here.x);
    auto const y = static_cast<double>(there.y) - static_cast<double>(here.y);
    auto const z = static_cast<double>(there.z) - static_cast<double>(here.z);
    bool const seen = other == who || contains(m.registry().get<Sight>(who).seen, guid);
    system_line(m, who, std::format("{}: {:.2f} yards; {:.2f} on the ground, {:.2f} {}.{}", name, std::sqrt(x * x + y * y + z * z), std::sqrt(x * x + y * y), std::abs(z),
        z < 0 ? "lower" : "higher", seen ? "" : " You do not see it."));
}

} // namespace

std::uint64_t target_of(MapCopy const& m, entt::entity who)
{
    return m.get(who, Field::UNIT_FIELD_TARGET) | std::uint64_t{m.get(who, Field::UNIT_FIELD_TARGET, 1)} << 32U;
}

void target(Subjects& to)
{
    to.packet(Opcode::CMSG_SET_SELECTION, &on_selection);
    to.command({"distance", &distance});
}

} // namespace cm::map::world
