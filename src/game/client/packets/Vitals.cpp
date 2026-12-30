// SPDX-License-Identifier: MIT
#include "game/client/packets/Vitals.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <span>

namespace cm::client
{

namespace
{

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

} // namespace

std::vector<std::uint8_t> write_level_up(LevelUp const& won)
{
    std::vector<std::uint8_t> out;
    append_u32(out, won.level);
    append_u32(out, won.health);
    for (auto const power : std::span{won.powers}.first(since(Expansion::wotlk) ? 7 : 5))
        append_u32(out, power);
    for (auto const attribute : won.attributes)
        append_u32(out, attribute);
    return out;
}

std::vector<std::uint8_t> write_power_update(std::uint64_t unit, std::uint8_t power, std::uint32_t value)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, unit);
    out.push_back(power);
    append_u32(out, value);
    return out;
}

} // namespace cm::client
