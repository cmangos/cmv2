// SPDX-License-Identifier: MIT
// The realm list packet, in its two layouts.
//
//   classic (<= 6141)                              modern (>= 8606)
//   u32 0                                          u32 0
//   u8  count                                      u16 count
//   per realm:                                     per realm:
//     u32 type, u8 flags,                            u8 type, u8 locked, u8 flags,
//     name, address (C strings),                     name, address (C strings),
//     f32 population, u8 characters,                 f32 population, u8 characters,
//     u8 category, u8 0                              u8 category, u8 realm id,
//                                                    [u8 major, minor, bugfix, u16 build if specify_build]
//   u16 0x0002                                     u16 0x0010
//
// Rules: a realm whose allowed security is above 0 is hidden from players; above the viewer's GM level it is
// locked (the classic layout has no lock: such a realm shows offline). A realm that does not serve
// the viewer's build is left out: a realm of another version of the game is not for them. One that is not online shows
// offline, or is left out with RealmListOptions::hide_offline (a realm offline only because it is locked stays). The count is the number of realms actually sent.
//
// A client drops the whole list for one name above 255 bytes or one address above 31: such a realm is left out, and the
// others stay. realm_problem() tells why, for whoever sets the realm up and for the log.
#pragma once

#include "login/protocol/Sources.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cm::login
{

inline constexpr std::size_t max_realm_name = 255;
inline constexpr std::size_t max_realm_address = 31; // "host:port"

enum class RealmProblem : std::uint8_t
{
    name_too_long,
    address_too_long,
    nul_character, // in the name or the address
};

// Why no client can be shown this realm, or nothing.
[[nodiscard]] std::optional<RealmProblem> realm_problem(RealmEntry const& realm) noexcept;

// Sets what the clients show of the state and the load: the flags, and `population`. The clients say "low", "medium" or "high" by
// comparing the realms of the list with each other, by more than 0.6 of their standard deviation; one realm alone is compared with
// 1. So: 0 when empty, 1 half full, 2 full; without a limit, as if it were usual_players.
inline constexpr std::uint32_t usual_players = 1000;
void show_load(RealmEntry& realm) noexcept;

struct RealmListViewer
{
    std::uint32_t account_id = 0;
    std::uint8_t gm_level = 0;
    std::uint16_t build = 0;
};

struct RealmListOptions
{
    bool hide_offline = false; // leave out the realms that are not online
};

// The whole packet: command 0x10, u16 size, body. Realms with a problem and those that would not fit the packet (255 in the classic layout,
// 64 KiB in all) are left out.
[[nodiscard]] std::vector<std::uint8_t> encode_realm_list(
    RealmSource const& source, RealmListViewer const& viewer, RealmListOptions const& options = {});

} // namespace cm::login
