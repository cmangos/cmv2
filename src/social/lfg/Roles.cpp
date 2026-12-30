// SPDX-License-Identifier: MIT
#include "social/lfg/Roles.h"

namespace cm::social
{

namespace
{

bool share(std::span<const std::uint8_t> would_play, std::span<std::uint8_t> role, RoleNeeds left) noexcept
{
    if (would_play.empty())
        return true;
    auto const give = [&](std::uint8_t bit, std::uint8_t RoleNeeds::*needed) {
        if ((would_play.front() & bit) == 0 || left.*needed == 0)
            return false;
        auto after = left;
        --(after.*needed);
        role.front() = bit;
        return share(would_play.subspan(1), role.subspan(1), after);
    };
    return give(dungeon_role::tank, &RoleNeeds::tanks) || give(dungeon_role::healer, &RoleNeeds::healers) || give(dungeon_role::damage, &RoleNeeds::damage);
}

} // namespace

std::uint8_t roles_of_class(std::uint8_t class_id) noexcept
{
    using namespace dungeon_role;
    switch (class_id)
    {
    case 1: return leader | tank | damage;           // warrior
    case 2: return leader | tank | healer | damage;  // paladin
    case 3: return leader | damage;                  // hunter
    case 4: return leader | damage;                  // rogue
    case 5: return leader | healer | damage;         // priest
    case 6: return leader | tank | damage;           // death knight
    case 7: return leader | healer | damage;         // shaman
    case 8: return leader | damage;                  // mage
    case 9: return leader | damage;                  // warlock
    case 11: return leader | tank | healer | damage; // druid
    default: return 0;
    }
}

bool share_out(std::span<const std::uint8_t> would_play, std::span<std::uint8_t> role) noexcept
{
    return would_play.size() <= dungeon_party && role.size() >= would_play.size() && share(would_play, role, {});
}

RoleNeeds needs_of(std::span<const std::uint8_t> role) noexcept
{
    RoleNeeds out;
    for (auto const one : role)
    {
        auto& needed = one == dungeon_role::tank ? out.tanks : one == dungeon_role::healer ? out.healers : out.damage;
        if (needed > 0)
            --needed;
    }
    return out;
}

} // namespace cm::social
