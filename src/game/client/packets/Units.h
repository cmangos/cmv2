// SPDX-License-Identifier: MIT
// A creature, as those who see it are told of it: its block in SMSG_UPDATE_OBJECT, in the three versions, as
// the official servers wrote it.
//
//   u8 2 (CREATE_OBJECT: it comes into view) or 3 (CREATE_OBJECT2: it has just appeared), its packed GUID, u8 3 (UNIT),
//   the update flags: LIVING 0x20 | HAS_POSITION 0x40, and
//                      1.12.1   u8,  0x10 (u32 1, after the movement)
//                      2.4.3    u8,  HIGHGUID 0x10 (u32: 11 here, which the client does not use)
//                      3.3.5a   u16, nothing more
//     HAS_ATTACKING_TARGET 0x04: the packed GUID of whom it attacks, after those
//     3.3.5a, VEHICLE 0x80: u32 its Vehicle, f32 its orientation, last
//   the movement: u32 flags, flags 2 (none in 1.12.1, u8 0, u16 0), u32 time, f32 x, y, z, orientation;
//     f32 pitch (swimming; since 2.4.3 flying too); u32 fall time (0);
//     f32 speeds: walk, run, run back, swim, swim back, [flight, flight back: since 2.4.3,] turn, [pitch: 3.3.5a]
//   the path it is following, when it is (its flag in the movement, with FORWARD): u32 path flags, what it will face
//     (an angle f32, a GUID u64, a point 3 × f32, or nothing), u32 ms passed, u32 ms in all, u32 its number;
//     3.3.5a: f32 1, f32 1, f32 0, u32 0 (no jump); u32 count, the points; 3.3.5a: u8 1 when flown; its end
//   then its values (Update.h).
//
// Not here yet: a creature aboard a transport (its GUID and its place on it): the crews of the boats and zeppelins.
//
// The client moves it along its path only when its movement says forward. The curve is told with one point more at each end.
//
// Its values are those the official servers send: a value of 0 is not sent.
#pragma once

#include "game/client/packets/Update.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// How a unit is moving, by bits of our own (each version numbers its flags otherwise).
namespace unit_motion
{
inline constexpr std::uint8_t walking = 0x01; // not in 3.3.5a, which only says it of a path (UnitPath::running)
inline constexpr std::uint8_t rooted = 0x02;
inline constexpr std::uint8_t levitating = 0x04;
inline constexpr std::uint8_t swimming = 0x08;
inline constexpr std::uint8_t can_fly = 0x10;
inline constexpr std::uint8_t flying = 0x20; // since 2.4.3
inline constexpr std::uint8_t water_walking = 0x40;
inline constexpr std::uint8_t hovering = 0x80;
} // namespace unit_motion

struct PathPoint
{
    float x = 0;
    float y = 0;
    float z = 0;

    friend bool operator==(PathPoint const&, PathPoint const&) = default;
};

enum class PathFacing : std::uint8_t
{
    none, // where the path leads
    angle,
    target,
    point
};

struct UnitPath
{
    std::uint32_t id = 0;
    std::uint32_t passed_ms = 0; // how long ago it left
    std::uint32_t duration_ms = 0;
    bool running = false;
    bool flying = false; // a smooth curve
    bool cyclic = false; // and starts again: it has no end
    PathFacing facing = PathFacing::none;
    float angle = 0;
    std::uint64_t target = 0;
    PathPoint point;
    // Every point the client's curve needs: one before the first and one after the last too.
    std::vector<PathPoint> points;
    PathPoint end;

    friend bool operator==(UnitPath const&, UnitPath const&) = default;
};

// The most points a path is read with (the tests).
inline constexpr std::uint32_t max_path_points = 1000;

struct CreatedUnit
{
    std::uint64_t guid = 0;
    bool appears = false;     // before the client's eyes
    std::uint64_t target = 0; // whom it attacks
    std::uint32_t vehicle = 0;
    std::uint8_t motion = 0; // unit_motion
    std::uint32_t time_ms = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
    float pitch = 0; // swimming or flying
    // walk, run, run back, swim, swim back, flight, flight back, turn, pitch: a creature runs at 8.
    std::array<float, 9> speeds{
        2.5F, 8.0F, 4.5F, 4.7222223F, 2.5F, 7.0F, 4.5F, std::numbers::pi_v<float>, std::numbers::pi_v<float>};
};

// The block without its values, for the version E, appended to `out`; `path`: none when it stands.
template <link::Expansion E>
void write_create_unit_block(std::vector<std::uint8_t>& out, CreatedUnit const& unit, UnitPath const* path);

// What a creature holds in a hand: 3.3.5a tells the item, the others what it looks like.
struct ShownWeapon
{
    std::uint32_t item = 0;
    std::uint32_t display = 0;
    std::uint8_t item_class = 0;
    std::uint8_t item_subclass = 0;
    std::uint8_t sound_subclass = 0;
    std::uint8_t material = 0;
    std::uint8_t inventory_type = 0;
    std::uint8_t sheath = 0;
};

// What is seen of a creature; the same for every one alike, so that they share its values.
struct CreatureLook
{
    std::uint32_t entry = 0;
    float scale = 1;
    // As it is told: to 2.4.3 the official servers tell it in per cent (of 100), in 3.3.5a as it is.
    std::uint32_t health = 100;
    std::uint32_t max_health = 100;
    std::uint32_t mana = 0;
    std::uint32_t max_mana = 0;
    std::uint8_t level = 1;
    std::uint8_t unit_class = 1; // 1 warrior, 2 paladin, 4 rogue, 8 mage: its power too
    std::uint8_t gender = 0;
    std::uint32_t faction = 0;
    std::array<ShownWeapon, 3> weapons{};
    std::uint32_t unit_flags = 0;
    std::uint32_t unit_flags_2 = 0; // 3.3.5a
    std::uint32_t dynamic_flags = 0;
    std::uint32_t npc_flags = 0;
    std::uint32_t attack_ms = 2000;
    float bounding_radius = 0;
    float combat_reach = 0;
    std::uint32_t display = 0;
    std::uint32_t native_display = 0;
    std::uint32_t mount_display = 0;
    std::uint32_t emote_state = 0;
    std::uint8_t stand_state = 0;
    std::uint8_t sheath_state = 0;
    std::uint8_t pvp_flags = 0; // 3.3.5a
    float hover_height = 1;     // 3.3.5a
};

// Its values at the numbers of the process's version, in ascending order, its GUID's two first and left at 0.
[[nodiscard]] std::vector<IndexedValue> creature_values(CreatureLook const& look);
// Those values as a block carries them, for the creature `guid`.
void write_creature_values(std::vector<std::uint8_t>& out, std::uint64_t guid, std::span<const IndexedValue> values);

// A creature's block read back, as the process's version has it (the tests); what is not written here is refused.
struct ReadUnit
{
    CreatedUnit unit;
    bool moves = false;
    UnitPath path;
    std::vector<IndexedValue> values;
    std::size_t size = 0; // the bytes of the block
};
[[nodiscard]] cm::expected<ReadUnit, std::string> read_create_unit_block(std::span<const std::uint8_t> body);

} // namespace cm::client
