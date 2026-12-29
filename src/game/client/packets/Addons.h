// SPDX-License-Identifier: MIT
// The client's AddOns: the block at the end of CMSG_AUTH_SESSION (its AddOns, zlib-compressed) and the server's answer
// SMSG_ADDON_INFO (one entry per AddOn, in the same order).
//
//   block              u32 size once inflated, then zlib: for each AddOn, cstr name, u8 has_key, u32 crc of its key,
//                      u32 crc of its URL; absent when the client lists no AddOn. 3.3.5a: their count first (u32), and
//                      last a u32 (the time of the last ban it knows)
//   SMSG_ADDON_INFO    for each AddOn: u8 state, u8 has_key_info [u8 key_present [key, 256 bytes], u32 revision],
//                      u8 has_url [cstr url]; 3.3.5a: last, u32 count of the AddOns banned since (none here).
//                      One entry for each AddOn of the block, no more, no less: the client gives those it lacks what it read
//                      last
#pragma once

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t max_addon_name = 255;
inline constexpr std::size_t max_addons_inflated = std::size_t{256} * 1024; // the block once inflated (a client lists ~100 AddOns)
inline constexpr std::size_t addon_key_size = 256;

struct AddonEntry
{
    std::string name;
    std::uint8_t has_key = 0;
    std::uint32_t key_crc = 0;
    std::uint32_t url_crc = 0;

    bool operator==(AddonEntry const&) const = default;
};

// The block as the client sends it (bounded: its size, once inflated, at most max_addons_inflated).
[[nodiscard]] cm::expected<std::vector<AddonEntry>, std::string> read_addon_block(std::span<const std::uint8_t> block);
// The block as a client writes it (a test's client). Empty for no AddOn.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_addon_block(
    std::span<AddonEntry const> addons);

namespace addon_state
{
inline constexpr std::uint8_t banned = 0;
inline constexpr std::uint8_t normal = 1;
inline constexpr std::uint8_t secure = 2;
} // namespace addon_state

struct AddonInfo
{
    std::uint8_t state = addon_state::secure;
    bool has_key_info = true;
    bool key_present = false; // the key itself is never sent by this server: the client keeps its own
    std::uint32_t revision = 0;
    std::string url; // empty: none

    bool operator==(AddonInfo const&) const = default;
};

// SMSG_ADDON_INFO. What the server answers for each AddOn of the block: every one is let through
// (`secure`), revision 0, no URL. One whose key the client lacks (its file is not there) is told to have none: the client
// ends if it is told that there is one.
[[nodiscard]] std::vector<AddonInfo> answer_addons(std::span<AddonEntry const> addons);
[[nodiscard]] std::vector<std::uint8_t> write(std::span<AddonInfo const> infos);
// The client's side (a test's client): the entries, a key skipped.
[[nodiscard]] cm::expected<std::vector<AddonInfo>, std::string> read_addon_info(std::span<const std::uint8_t> body);

} // namespace cm::client
