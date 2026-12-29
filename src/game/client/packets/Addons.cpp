// SPDX-License-Identifier: MIT
#include "game/client/packets/Addons.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <zlib.h>

namespace cm::client
{

cm::expected<std::vector<AddonEntry>, std::string> read_addon_block(std::span<const std::uint8_t> block)
{
    bytes::Reader r{block};
    auto const size = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"the AddOn block: too short"});
    if (size == 0 || size > max_addons_inflated)
        return cm::unexpected("the AddOn block: an inflated size of " + std::to_string(size) + " bytes");
    auto const packed = r.bytes(r.remaining());
    std::vector<std::uint8_t> inflated(size);
    uLongf length = size;
    if (::uncompress(inflated.data(), &length, packed.data(), static_cast<uLong>(packed.size())) != Z_OK ||
        length != size)
        return cm::unexpected(std::string{"the AddOn block: not zlib, or not of its size"});

    std::vector<AddonEntry> addons;
    bytes::Reader in{inflated};
    bool const counted = since(Expansion::wotlk);
    std::uint32_t const count = counted ? in.u32() : 0;
    while (counted ? in.ok() && addons.size() < count : in.remaining() > 0)
    {
        AddonEntry addon;
        addon.name = std::string{in.cstring(max_addon_name)};
        addon.has_key = in.u8();
        addon.key_crc = in.u32();
        addon.url_crc = in.u32();
        if (!in.ok())
            return cm::unexpected(std::string{"the AddOn block: an AddOn cut short"});
        addons.push_back(std::move(addon));
    }
    if (counted)
        in.u32(); // the last ban it knows
    if (!in.ok() || !in.at_end())
        return cm::unexpected(std::string{"the AddOn block: cut short, or bytes left"});
    return addons;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_addon_block(std::span<AddonEntry const> addons)
{
    if (addons.empty())
        return std::vector<std::uint8_t>{};
    bytes::Writer plain{8 + addons.size() * 32};
    if (since(Expansion::wotlk))
        plain.u32(static_cast<std::uint32_t>(addons.size()));
    for (auto const& addon : addons)
    {
        plain.cstring(addon.name);
        plain.u8(addon.has_key);
        plain.u32(addon.key_crc);
        plain.u32(addon.url_crc);
    }
    if (since(Expansion::wotlk))
        plain.u32(0);
    auto const view = plain.view();
    std::vector<std::uint8_t> packed(::compressBound(static_cast<uLong>(view.size())));
    auto length = static_cast<uLongf>(packed.size());
    if (::compress(packed.data(), &length, view.data(), static_cast<uLong>(view.size())) != Z_OK)
        return cm::unexpected(std::string{"zlib: compress failed"});
    packed.resize(length);
    bytes::Writer w{4 + packed.size()};
    w.u32(static_cast<std::uint32_t>(view.size()));
    w.bytes(packed);
    return std::move(w).take();
}

std::vector<AddonInfo> answer_addons(std::span<AddonEntry const> addons)
{
    std::vector<AddonInfo> out(addons.size());
    for (std::size_t i = 0; i < addons.size(); ++i)
        out[i].has_key_info = addons[i].has_key != 0 && addons[i].key_crc != 0;
    return out;
}

std::vector<std::uint8_t> write(std::span<AddonInfo const> infos)
{
    bytes::Writer w{4 + infos.size() * 8};
    for (auto const& info : infos)
    {
        w.u8(info.state);
        w.u8(info.has_key_info ? 1 : 0);
        if (info.has_key_info)
        {
            w.u8(0); // no key: this server never gives one (AddonInfo::key_present)
            w.u32(info.revision);
        }
        w.u8(info.url.empty() ? 0 : 1);
        if (!info.url.empty())
            w.cstring(info.url);
    }
    if (since(Expansion::wotlk))
        w.u32(0); // none banned
    return std::move(w).take();
}

cm::expected<std::vector<AddonInfo>, std::string> read_addon_info(std::span<const std::uint8_t> body)
{
    std::vector<AddonInfo> infos;
    bytes::Reader r{body};
    // 3.3.5a: what ends it (a count of banned AddOns, none read here) is as long as no entry's rest.
    std::size_t const end = since(Expansion::wotlk) ? 4 : 0;
    while (r.remaining() > end)
    {
        AddonInfo info;
        info.state = r.u8();
        info.has_key_info = r.u8() != 0;
        if (info.has_key_info)
        {
            info.key_present = r.u8() != 0;
            if (info.key_present)
                r.skip(addon_key_size);
            info.revision = r.u32();
        }
        if (r.u8() != 0)
            info.url = std::string{r.cstring(max_addon_name)};
        if (!r.ok())
            return cm::unexpected(std::string{"SMSG_ADDON_INFO: an entry cut short"});
        infos.push_back(std::move(info));
    }
    if (end != 0 && (r.u32() != 0 || !r.ok()))
        return cm::unexpected(std::string{"SMSG_ADDON_INFO: banned AddOns, or cut short"});
    return infos;
}

} // namespace cm::client
