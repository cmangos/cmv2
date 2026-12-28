// SPDX-License-Identifier: MIT
// SMSG_CHAR_ENUM: the character list, as the client shows it (CMSG_CHAR_ENUM has no body):
//
//   u8 count, then each: u64 guid, cstring name, u8 race, class, gender, skin, face, hair style, hair colour, facial
//   hair, level, u32 zone, u32 map, f32 x, y, z, u32 guild, u32 flags, 3.3.5a: u32 what may be customised, u8 first
//   login, u32 pet display, u32 pet level, u32 pet family, then the items: u32 display, u8 inventory type, since 2.4.3
//   u32 enchantment's visual; 20 of them (the 19 equipment slots, the first bag), 23 in 3.3.5a (the four bags)
//
// The map and the place must be true ones: the clients load that world behind the list, before anyone enters.
#pragma once

#include "game/client/packets/Texts.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t char_enum_items = 23; // the 19 equipment slots, then the bags
[[nodiscard]] std::size_t char_enum_items_told() noexcept; // those the process's version is told of
inline constexpr std::size_t max_char_enum = 10; // the clients refuse a longer list (and show none)
inline constexpr std::size_t max_char_enum_name = max_character_name;

// The character flags the clients read in their list.
namespace char_flags
{
inline constexpr std::uint32_t hide_helm = 0x400;
inline constexpr std::uint32_t hide_cloak = 0x800;
inline constexpr std::uint32_t ghost = 0x2000;
inline constexpr std::uint32_t rename = 0x4000;
inline constexpr std::uint32_t declined = 0x2000000; // no declined names to ask for (since 2.4.3)
} // namespace char_flags

struct CharEnumItem
{
    std::uint32_t display = 0;
    std::uint8_t inventory_type = 0;
    std::uint32_t enchant_visual = 0;

    bool operator==(CharEnumItem const&) const = default;
};

struct CharEnumEntry
{
    std::uint64_t guid = 0;
    std::string name;
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    std::uint8_t skin = 0;
    std::uint8_t face = 0;
    std::uint8_t hair_style = 0;
    std::uint8_t hair_colour = 0;
    std::uint8_t facial_hair = 0;
    std::uint8_t level = 0; // 0: shown as 1
    std::uint32_t zone = 0;
    std::uint32_t map = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    std::uint32_t guild = 0;
    std::uint32_t flags = 0; // char_flags
    std::uint32_t customise = 0; // 3.3.5a: 1: its look, its race, its faction may be chosen again
    bool first_login = false;
    std::uint32_t pet_display = 0;
    std::uint32_t pet_level = 0;
    std::uint32_t pet_family = 0;
    std::array<CharEnumItem, char_enum_items> items{}; // past char_enum_items_told(): not told

    bool operator==(CharEnumEntry const&) const = default;
};

// Fails with more than max_char_enum characters, or a name too long.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_char_enum(
    std::span<CharEnumEntry const> characters);
[[nodiscard]] cm::expected<std::vector<CharEnumEntry>, std::string> read_char_enum(std::span<const std::uint8_t> body);

} // namespace cm::client
