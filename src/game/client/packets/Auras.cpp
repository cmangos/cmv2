// SPDX-License-Identifier: MIT
#include "game/client/packets/Auras.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

namespace cm::client
{

namespace
{

// The flags' bits. 1.12.1's: cancelable, then its effects from the high bit down (0x08, 0x04, 0x02). 2.4.3's and
// 3.3.5a's: its effects from the low bit up (0x01, 0x02, 0x04), then these.
constexpr std::uint8_t classic_cancelable = 0x01;
constexpr std::uint8_t flag_own = 0x08;
constexpr std::uint8_t flag_cancelable = 0x10; // 2.4.3
constexpr std::uint8_t flag_helpful = 0x10;    // 3.3.5a
constexpr std::uint8_t flag_duration = 0x20;   // 3.3.5a
constexpr std::uint8_t flag_harmful = 0x80;    // 3.3.5a

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void append_extra(std::vector<std::uint8_t>& out, ShownAura const& aura)
{
    out.push_back(aura.slot);
    append_u32(out, aura.spell);
    append_u32(out, static_cast<std::uint32_t>(aura.max_ms));
    append_u32(out, aura.max_ms < 0 ? 0 : static_cast<std::uint32_t>(aura.left_ms));
}

} // namespace

std::uint8_t buff_slots() noexcept
{
    if (since(Expansion::wotlk))
        return 255;
    return since(Expansion::tbc) ? 40 : 32;
}

std::uint8_t aura_slots() noexcept
{
    if (since(Expansion::wotlk))
        return 255;
    return since(Expansion::tbc) ? 56 : 48;
}

std::uint8_t aura_flags(ShownAura const& aura, bool own) noexcept
{
    if (before(Expansion::tbc))
        return static_cast<std::uint8_t>((aura.cancelable ? classic_cancelable : 0) |
                                         ((aura.effects & 0x01) != 0 ? 0x08 : 0) |
                                         ((aura.effects & 0x02) != 0 ? 0x04 : 0) |
                                         ((aura.effects & 0x04) != 0 ? 0x02 : 0));
    auto const common = (aura.effects & 0x07) | (own ? flag_own : 0);
    if (before(Expansion::wotlk))
        return static_cast<std::uint8_t>(common | (aura.cancelable ? flag_cancelable : 0));
    return static_cast<std::uint8_t>(common | (aura.harmful ? flag_harmful : flag_helpful) | (aura.max_ms > 0 ? flag_duration : 0));
}

std::vector<std::uint8_t> write_set_proficiency(std::uint8_t item_class, std::uint32_t subclasses)
{
    std::vector<std::uint8_t> out{item_class};
    append_u32(out, subclasses);
    return out;
}

std::vector<std::uint8_t> write_update_aura_duration(ShownAura const& aura)
{
    std::vector<std::uint8_t> out{aura.slot};
    append_u32(out, aura.max_ms < 0 ? 0 : static_cast<std::uint32_t>(aura.left_ms));
    return out;
}

std::vector<std::uint8_t> write_set_extra_aura_info(std::uint64_t unit, ShownAura const& aura)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, unit);
    append_extra(out, aura);
    return out;
}

std::vector<std::uint8_t> write_init_extra_aura_info(std::uint64_t unit, std::span<const ShownAura> auras)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, unit);
    for (auto const& aura : auras)
        append_extra(out, aura);
    return out;
}

std::vector<std::uint8_t> write_clear_extra_aura_info(std::uint64_t unit, std::uint32_t spell)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, unit);
    append_u32(out, spell);
    return out;
}

std::vector<std::uint8_t> write_aura_update(std::uint64_t unit, std::span<const ShownAura> changes)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, unit);
    for (auto const& aura : changes)
    {
        out.push_back(aura.slot);
        append_u32(out, aura.spell);
        if (aura.spell == 0) // gone: nothing more of it
            continue;
        bool const own = aura.caster == unit;
        out.push_back(aura_flags(aura, own));
        out.push_back(aura.level);
        out.push_back(aura.stacks);
        if (!own)
            write_packed_guid(out, aura.caster);
        if (aura.max_ms > 0)
        {
            append_u32(out, static_cast<std::uint32_t>(aura.max_ms));
            append_u32(out, static_cast<std::uint32_t>(aura.left_ms));
        }
    }
    return out;
}

std::vector<std::uint8_t> write_aura_update_all(std::uint64_t unit, std::span<const ShownAura> auras)
{
    return write_aura_update(unit, auras); // the opcode alone says that there is no other
}

} // namespace cm::client
