// SPDX-License-Identifier: MIT
#include "game/client/packets/Vitals.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <bit>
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

std::vector<std::uint8_t> head(Gain const& gain)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, gain.target);
    write_packed_guid(out, gain.caster);
    append_u32(out, gain.spell);
    return out;
}

void append_heal(std::vector<std::uint8_t>& out, Gain const& heal)
{
    append_u32(out, heal.amount);
    if (since(Expansion::wotlk))
    {
        append_u32(out, heal.too_much);
        append_u32(out, 0);
    }
}

} // namespace

std::vector<std::uint8_t> write_experience_gain(ExperienceGain const& gain)
{
    std::vector<std::uint8_t> out;
    append_u32(out, static_cast<std::uint32_t>(gain.victim));
    append_u32(out, static_cast<std::uint32_t>(gain.victim >> 32U));
    append_u32(out, gain.total);
    out.push_back(gain.by_a_kill ? 0 : 1);
    if (gain.by_a_kill)
    {
        append_u32(out, gain.without_rest);
        append_u32(out, std::bit_cast<std::uint32_t>(gain.group));
    }
    if (since(Expansion::tbc))
        out.push_back(0);
    return out;
}

std::vector<std::uint8_t> write_discovery(Discovery const& found)
{
    std::vector<std::uint8_t> out;
    append_u32(out, found.area);
    append_u32(out, found.experience);
    return out;
}

std::vector<std::uint8_t> write_heal_log(Gain const& heal, bool critical)
{
    auto out = head(heal);
    append_heal(out, heal);
    out.push_back(critical ? 1 : 0);
    if (since(Expansion::tbc))
        out.push_back(0);
    return out;
}

std::vector<std::uint8_t> write_energize_log(Gain const& gain, std::uint8_t power)
{
    auto out = head(gain);
    append_u32(out, power);
    append_u32(out, gain.amount);
    return out;
}

std::vector<std::uint8_t> write_periodic_heal_log(Gain const& heal, std::uint32_t aura, bool critical)
{
    auto out = head(heal);
    append_u32(out, 1);
    append_u32(out, aura);
    append_heal(out, heal);
    if (since(Expansion::wotlk))
        out.push_back(critical ? 1 : 0);
    return out;
}

std::vector<std::uint8_t> write_periodic_energize_log(Gain const& gain, std::uint32_t aura, std::uint8_t power)
{
    auto out = head(gain);
    append_u32(out, 1);
    append_u32(out, aura);
    append_u32(out, power);
    append_u32(out, gain.amount);
    return out;
}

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
