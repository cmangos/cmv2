// SPDX-License-Identifier: MIT
#include "game/client/packets/CharEnum.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

std::size_t char_enum_items_told() noexcept
{
    return since(Expansion::wotlk) ? 23 : 20;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_char_enum(std::span<CharEnumEntry const> characters)
{
    if (characters.size() > max_char_enum)
        return cm::unexpected("SMSG_CHAR_ENUM: " + std::to_string(characters.size()) + " characters, above " +
                              std::to_string(max_char_enum));
    bool const tbc = since(Expansion::tbc);
    bool const wotlk = since(Expansion::wotlk);
    bytes::Writer w{1 + characters.size() * 320};
    w.u8(static_cast<std::uint8_t>(characters.size()));
    for (auto const& c : characters)
    {
        if (c.name.size() > max_char_enum_name)
            return cm::unexpected("SMSG_CHAR_ENUM: the name \"" + c.name + "\" is too long");
        w.u64(c.guid);
        w.cstring(c.name);
        w.u8(c.race);
        w.u8(c.class_id);
        w.u8(c.gender);
        w.u8(c.skin);
        w.u8(c.face);
        w.u8(c.hair_style);
        w.u8(c.hair_colour);
        w.u8(c.facial_hair);
        w.u8(c.level);
        w.u32(c.zone);
        w.u32(c.map);
        w.f32(c.x);
        w.f32(c.y);
        w.f32(c.z);
        w.u32(c.guild);
        w.u32(c.flags);
        if (wotlk)
            w.u32(c.customise);
        w.u8(c.first_login ? 1 : 0);
        w.u32(c.pet_display);
        w.u32(c.pet_level);
        w.u32(c.pet_family);
        for (auto const& item : std::span{c.items}.first(char_enum_items_told()))
        {
            w.u32(item.display);
            w.u8(item.inventory_type);
            if (tbc)
                w.u32(item.enchant_visual);
        }
    }
    if (!w.ok())
        return cm::unexpected(std::string{"SMSG_CHAR_ENUM: a name that is no C string"});
    return std::move(w).take();
}

cm::expected<std::vector<CharEnumEntry>, std::string> read_char_enum(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const count = r.u8();
    if (count > max_char_enum)
        return cm::unexpected("SMSG_CHAR_ENUM: " + std::to_string(count) + " characters");
    std::vector<CharEnumEntry> out;
    for (std::size_t n = 0; n < count && r.ok(); ++n)
    {
        CharEnumEntry c;
        c.guid = r.u64();
        c.name = std::string{r.cstring(max_char_enum_name)};
        c.race = r.u8();
        c.class_id = r.u8();
        c.gender = r.u8();
        c.skin = r.u8();
        c.face = r.u8();
        c.hair_style = r.u8();
        c.hair_colour = r.u8();
        c.facial_hair = r.u8();
        c.level = r.u8();
        c.zone = r.u32();
        c.map = r.u32();
        c.x = r.f32();
        c.y = r.f32();
        c.z = r.f32();
        c.guild = r.u32();
        c.flags = r.u32();
        if (since(Expansion::wotlk))
            c.customise = r.u32();
        c.first_login = r.u8() != 0;
        c.pet_display = r.u32();
        c.pet_level = r.u32();
        c.pet_family = r.u32();
        for (auto& item : std::span{c.items}.first(char_enum_items_told()))
        {
            item.display = r.u32();
            item.inventory_type = r.u8();
            if (since(Expansion::tbc))
                item.enchant_visual = r.u32();
        }
        out.push_back(std::move(c));
    }
    if (!r.ok())
        return cm::unexpected(std::string{"SMSG_CHAR_ENUM: too short, or a name too long"});
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_CHAR_ENUM: bytes left"});
    return out;
}

} // namespace cm::client
