// SPDX-License-Identifier: MIT
#include "game/client/packets/Inspect.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <functional>
#include <utility>

namespace cm::client
{

namespace
{

constexpr std::uint8_t worn_slots = 19; // 3.3.5a's client writes past its memory for others

using Bytes = std::vector<std::uint8_t>;

void append(Bytes& to, std::span<const std::uint8_t> what)
{
    to.insert(to.end(), what.begin(), what.end());
}

bool in_order(std::span<const InspectedItem> worn)
{
    return std::ranges::adjacent_find(worn, std::ranges::greater_equal{}, &InspectedItem::slot) == worn.end() && (worn.empty() || worn.back().slot < worn_slots);
}

void write_worn(Bytes& out, std::span<const InspectedItem> worn)
{
    bytes::Writer head{4};
    std::uint32_t slots = 0;
    for (auto const& item : worn)
        slots |= 1U << item.slot;
    head.u32(slots);
    append(out, std::move(head).take());
    for (auto const& item : worn)
    {
        bytes::Writer w{32};
        w.u32(item.entry);
        std::uint16_t which = 0;
        for (std::size_t i = 0; i < item.enchantments.size(); ++i)
            if (item.enchantments.at(i) != 0)
                which = static_cast<std::uint16_t>(which | 1U << i);
        w.u16(which);
        for (auto const one : item.enchantments)
            if (one != 0)
                w.u16(one);
        w.u16(item.random_property);
        append(out, std::move(w).take());
        write_packed_guid(out, item.creator);
        bytes::Writer suffix{4};
        suffix.u32(item.suffix_factor);
        append(out, std::move(suffix).take());
    }
}

cm::expected<void, std::string> read_worn(bytes::Reader& r, std::vector<InspectedItem>& worn)
{
    auto const slots = r.u32();
    for (std::uint8_t slot = 0; slot < 32; ++slot)
    {
        if ((slots >> slot & 1U) == 0)
            continue;
        InspectedItem item;
        item.slot = slot;
        item.entry = r.u32();
        auto const which = r.u16();
        if (slot >= worn_slots || which >= 1U << item.enchantments.size())
            return cm::unexpected(std::string{"an item seen by inspection: no such slot, or no such enchantment"});
        for (std::size_t i = 0; i < item.enchantments.size(); ++i)
            if ((which >> i & 1U) != 0)
                item.enchantments.at(i) = r.u16();
        item.random_property = r.u16();
        item.creator = read_packed_guid(r);
        item.suffix_factor = r.u32();
        worn.push_back(item);
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"what is worn, by inspection: not its size"});
    return {};
}

} // namespace

cm::expected<std::uint64_t, std::string> read_inspect(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"an inspection: not one GUID"});
    return guid;
}

Bytes write_inspect(std::uint64_t guid)
{
    bytes::Writer w{8};
    w.u64(guid);
    return std::move(w).take();
}

Bytes write_inspect_talents(std::uint64_t guid, std::span<const std::uint8_t> bits)
{
    Bytes out;
    write_packed_guid(out, guid);
    bytes::Writer w{4};
    w.u32(static_cast<std::uint32_t>(bits.size()));
    append(out, std::move(w).take());
    append(out, bits);
    return out;
}

cm::expected<Bytes, std::string> write_inspect_results(
    std::uint64_t guid, std::uint32_t points, std::uint8_t active, std::span<const TalentSpec> specs, std::span<const InspectedItem> worn)
{
    auto const talents = write_talents(points, active, specs);
    if (!talents)
        return cm::unexpected(talents.error());
    if (!in_order(worn))
        return cm::unexpected(std::string{"SMSG_INSPECT_RESULTS: the items are not one a slot, in order"});
    Bytes out;
    write_packed_guid(out, guid);
    append(out, std::span{*talents}.subspan(1)); // whether they are a pet's
    write_worn(out, worn);
    return out;
}

cm::expected<Bytes, std::string> write_inspect_worn(std::uint64_t guid, std::span<const InspectedItem> worn)
{
    if (before(Expansion::wotlk) || !in_order(worn))
        return cm::unexpected(std::string{"SMSG_INSPECT_RESULTS_UPDATE: not in this version, or the items are not one a slot, in order"});
    Bytes out;
    write_packed_guid(out, guid);
    write_worn(out, worn);
    return out;
}

Bytes write_inspect_no_honour(std::uint64_t guid)
{
    auto out = write_inspect(guid);
    out.resize(since(Expansion::tbc) ? 25 : 50);
    return out;
}

cm::expected<std::uint64_t, std::string> read_inspect_achievements(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = read_packed_guid(r);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_QUERY_INSPECT_ACHIEVEMENTS: not one packed GUID"});
    return guid;
}

Bytes write_inspect_no_achievements(std::uint64_t guid)
{
    Bytes out;
    write_packed_guid(out, guid);
    out.resize(out.size() + 8, 0xFF); // the end of each list
    return out;
}

// --- The tests' client ---

cm::expected<Inspected, std::string> read_inspect_results(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Inspected out;
    out.guid = read_packed_guid(r);
    out.points = r.u32();
    auto const specs = r.u8();
    out.active = r.u8();
    for (unsigned i = 0; i < specs && r.ok(); ++i)
    {
        auto& spec = out.specs.emplace_back();
        for (auto n = r.u8(); n > 0 && r.ok(); --n)
        {
            auto const talent = r.u32();
            spec.talents.push_back({talent, r.u8()});
        }
        auto const glyphs = r.u8();
        for (std::size_t n = 0; n < glyphs && r.ok(); ++n)
            if (auto const glyph = r.u16(); n < spec.glyphs.size())
                spec.glyphs.at(n) = glyph;
    }
    if (auto const done = read_worn(r, out.worn); !done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<Inspected, std::string> read_inspect_worn(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Inspected out;
    out.guid = read_packed_guid(r);
    if (auto const done = read_worn(r, out.worn); !done)
        return cm::unexpected(done.error());
    return out;
}

} // namespace cm::client
