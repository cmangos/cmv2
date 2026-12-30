// SPDX-License-Identifier: MIT
// To die, to be a ghost, to come back to life.
//
//   SMSG_ENVIRONMENTALDAMAGELOG  u64 GUID, u8 what (2: a fall), u32 damage, u32 absorbed, u32 resisted
//   SMSG_STOP_MIRROR_TIMER       u32 which: 0 tiredness, 1 breath, 2 fire
//   SMSG_CORPSE_RECLAIM_DELAY    u32 ms before the corpse can be taken back
//   SMSG_DEATH_RELEASE_LOC       since 2.4.3: u32 map, f32 x, y, z of the graveyard; map -1: no more
//   CMSG_REPOP_REQUEST           since 2.4.3: u8 by itself. 1.12.1: empty
//   SMSG_PRE_RESURRECT           3.3.5a: packed GUID
//   MSG_CORPSE_QUERY             asked, empty. The answer: u8 0; or u8 1, i32 map of the arrow, f32 x, y, z, i32 map of the corpse, 3.3.5a: u32 0 (what
//                                carries it)
//   CMSG_RECLAIM_CORPSE          u64 GUID of the corpse, or 0 when its client does not see it
//   SMSG_RESURRECT_REQUEST       u64 who offers, u32 size, a text with its zero, u8 by a spirit healer, u8 after the delay of the corpse
//   CMSG_RESURRECT_RESPONSE      u64 who offered, u8 accepted
//   SMSG_MOVE_WATER_WALK, SMSG_MOVE_LAND_WALK    an order (MoveOrders.h)
//   CMSG_MOVE_WATER_WALK_ACK     its acknowledgement: as the others, then a word
//
// The corpse itself, for those who see it: one block of SMSG_UPDATE_OBJECT, CREATE_OBJECT (2), packed GUID, u8 7, the update flags, its place,
// then its values:
//   1.12.1   u8  0x50: f32 x, y, z, orientation; u32 1
//   2.4.3    u8  0x58: the same; u32 its GUID's low word, u32 its high word
//   3.3.5a   u16 0x140: u8 0 (nothing carries it), f32 x, y, z, x, y, z, orientation, orientation
//
// For who sends them:
//   - The clients count the six minutes by themselves when the health falls to 0, if PLAYER_FIELD_BYTES says so in that update or before.
//     None but 3.3.5a's comes back by itself at their end: the server does it.
//   - The place of the graveyard is for one that is dead and no ghost yet; the place of its corpse for a ghost: before, 1.12.1 and 2.4.3 clear it.
//   - A text longer than its packet ends a client. An empty one: it finds the name of a player by itself.
//   - Nobody dead without the flag root in its movement: the clients that come to see it would ask for their own release.
#pragma once

#include "game/client/packets/MoveOrders.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

// In the three versions.
inline constexpr std::uint64_t corpse_guid_high = 0xF100;
[[nodiscard]] constexpr std::uint64_t corpse_guid(std::uint32_t number) noexcept
{
    return corpse_guid_high << 48U | number;
}

namespace corpse_flag // CORPSE_FIELD_FLAGS
{
inline constexpr std::uint32_t bones = 0x01;
inline constexpr std::uint32_t pvp = 0x04;
inline constexpr std::uint32_t no_helm = 0x08;
inline constexpr std::uint32_t no_cloak = 0x10;
} // namespace corpse_flag

struct WorldPlace
{
    std::uint32_t map = 0;
    float x = 0;
    float y = 0;
    float z = 0;

    friend bool operator==(WorldPlace const&, WorldPlace const&) = default;
};

[[nodiscard]] std::vector<std::uint8_t> write_fall_damage(std::uint64_t guid, std::uint32_t damage);
[[nodiscard]] std::vector<std::uint8_t> write_stop_mirror_timer(std::uint32_t which);
[[nodiscard]] std::vector<std::uint8_t> write_reclaim_delay(std::uint32_t ms);
[[nodiscard]] std::vector<std::uint8_t> write_release_place(std::optional<WorldPlace> const& graveyard);
[[nodiscard]] std::vector<std::uint8_t> write_pre_resurrect(std::uint64_t guid);
[[nodiscard]] std::vector<std::uint8_t> write_corpse_place(std::optional<WorldPlace> const& corpse);
struct ResurrectOffer
{
    std::uint64_t from = 0;
    std::string_view name; // of a creature; a player's is left empty
    bool by_a_healer = false; // its sickness comes with it
    bool after_the_delay = true;
};
[[nodiscard]] std::vector<std::uint8_t> write_resurrect_request(ResurrectOffer const& offer);
struct ResurrectAnswer
{
    std::uint64_t from = 0;
    bool accepted = false;
};
[[nodiscard]] cm::expected<ResurrectAnswer, std::string> read_resurrect_response(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_reclaim_corpse(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<MoveOrderAck, std::string> read_water_walk_ack(std::span<const std::uint8_t> body);

// The block that creates a corpse, up to its values (write_values), appended to `out`.
template <link::Expansion E>
void write_create_corpse_block(std::vector<std::uint8_t>& out, std::uint64_t guid, float x, float y, float z, float orientation);

// --- The tests ---

[[nodiscard]] cm::expected<std::optional<WorldPlace>, std::string> read_corpse_place(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_resurrect_response(ResurrectAnswer const& answer);

} // namespace cm::client
