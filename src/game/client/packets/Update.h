// SPDX-License-Identifier: MIT
// SMSG_UPDATE_OBJECT: u32 block count, before 3.3.5a u8 has transport, then
// the blocks. Written here: the block that creates the active player (CREATE_OBJECT2, 3, packed GUID, type id 4 PLAYER,
// the update flags with SELF, its movement, its speeds, then its values), and before it, in the same update, the blocks
// that create its items (CREATE_OBJECT 2, packed GUID, type id 1 ITEM or 2 CONTAINER, the update flags, then the
// values): the equipment, then each bag and what is in it, then the backpack.
//
//   update flags   a player: LIVING 0x20 | HAS_POSITION 0x40, SELF 0x01 for the client's own;
//                  1.12.1  u8, HIGHGUID 0x10 too: u32 1, after the speeds; an item: HIGHGUID alone, u32 1
//                  2.4.3   u8, HIGHGUID 0x10 too: u32 0, after the speeds; an item: LOWGUID 0x08 | HIGHGUID, its GUID's
//                          low word, then its high word
//                  3.3.5a  u16, nothing more; an item: HIGHGUID alone, its GUID's low word
//   speeds         walk, run, run back, swim, swim back, [flight, flight back: since 2.4.3,] turn, [pitch: 3.3.5a]
//   (as the official servers wrote them)
//
// The values: u8 mask blocks, the mask (bit i = field i), one u32 per set bit in ascending order. They are set
// by name (tables/gen/Fields.h), at the numbers of the process's version: a name the version lacks is not set
// (Values::set says so), so that one call serves every version.
//
// Another player, as those who see it are told: CREATE_OBJECT 2, its packed GUID, type id 4, the same flags
// without SELF, its movement as it moves now (Movement.h: its flags, its jump...), its
// speeds, then only the values others see (Tables.h: shown()). Those it no longer sees: one block OUT_OF_RANGE_OBJECTS
// (4): u32 count, their packed GUIDs, first in its update. One that the server moves along a path (a taxi) has it after its speeds (Paths.h). The
// client's own never has: it is told of it by a move of its own, after.
//
// For who sends them:
//   - A block the client cannot take ends its reading of the packet; 2.4.3's and 3.3.5a's then show none of the objects of the
//     packet, 1.12.1's reads on out of step.
//   - A creation again of an object already known puts back to 0 every field it does not say: always all of them. A player's own
//     creation again does not move it in 1.12.1.
//   - What carries a player before the player: a transport first (3.3.5a has no byte to say it: the order of the blocks alone).
//   - Of another player, no field past what the client keeps of others (0x1E6 in 1.12.1, 0x28A in 2.4.3, 0x144 in 3.3.5a):
//     shown() gives none.
//   - The time of a creation is on the same clock as the movements told of that unit.
#pragma once

#include "game/client/packets/Movement.h"
#include "game/client/packets/Paths.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// The values of one object, up to the end field of its type (PLAYER_END for a player).
class Values
{
public:
    explicit Values(Field end);

    // `offset`: the 32-bit word within a field of several (a GUID's high word: 1). False when the version has no such
    // field, or the offset is past its size.
    bool set(Field field, std::uint32_t value, std::uint16_t offset = 0);
    bool set_float(Field field, float value, std::uint16_t offset = 0);
    bool set_guid(Field field, std::uint64_t guid);

    [[nodiscard]] std::size_t count() const noexcept { return m_values.size(); }
    [[nodiscard]] std::uint32_t get(std::size_t index) const noexcept { return m_values[index]; }
    [[nodiscard]] bool is_set(std::size_t index) const noexcept { return m_set[index]; }

    // The mask and the values, as the block carries them.
    void write(std::vector<std::uint8_t>& out) const;

private:
    std::vector<std::uint32_t> m_values;
    std::vector<bool> m_set;
};

// A living unit's movement: where it stands, its speeds (walk, run, run back, swim, swim back, flight, flight back,
// turn: the 2.4.3 order; 1.12.1 is not told of the flight's, 3.3.5a is told of a pitch's too, always π).
struct Movement
{
    std::uint32_t time_ms = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
    std::array<float, 8> speeds{2.5f, 7.0f, 4.5f, 4.7222223f, 2.5f, 7.0f, 4.5f, 3.1415927f}; // as official
    std::uint32_t flags = 0; // move_flag: how it stands (a ghost: water_walking)
    TransportPlace transport; // with a GUID: aboard, its place on it (on_transport comes with it)
};

// The high part of the GUID of an elevator (`ship` false) or a ship: how the clients know a transport.
[[nodiscard]] constexpr std::uint16_t transport_guid_high(link::Expansion expansion, bool ship) noexcept
{
    if (expansion < link::Expansion::tbc)
        return ship ? 0x8000 : 0x6000;
    return ship || expansion >= link::Expansion::wotlk ? 0x1FC0 : 0xF120;
}
// Of an elevator or a ship, for the client of a version: the bits it looks at. 1.12.1's ends on the creation of one in an update
// whose head does not say it.
[[nodiscard]] constexpr bool is_transport_guid(link::Expansion expansion, std::uint64_t guid) noexcept
{
    auto const high = static_cast<std::uint16_t>(guid >> 48);
    if (expansion < link::Expansion::tbc)
        return (high & 0xF000) == 0x6000 || (high & 0xF000) == 0x8000;
    return (high & 0xF0F0) == 0xF020 || (high & 0xFFF0) == 0x1FC0;
}

// The parts of one SMSG_UPDATE_OBJECT of one block, for the version E (instantiated for the three: who sends to
// many chooses its version once), appended to `out`; the values follow, written by write_values.
// Always true: every block here is written in the three versions.
//   create_self   one block that creates the active player (CREATE_OBJECT2, flags SELF | HIGHGUID | LIVING |
//                 HAS_POSITION)
//   values        one block of values of an object its client knows (VALUES, packed GUID)
//   update_head   the update's own head: its number of blocks, the transport byte (gone in 3.3.5a): 1 when a block is
//                 of a transport (is_transport_guid). The clients do these in a pass of their own, before the others,
//                 and only when it is said: without it, the elevator is not made and what follows in the update is lost
//   create_self_block, create_item_block   one block without the update's head (create_self_head: the head of one
//                 block, then the player's). An item born while its owner is in the world: `born`, CREATE_OBJECT2
template <link::Expansion E>
bool write_create_self_head(std::vector<std::uint8_t>& out, std::uint64_t guid, Movement const& movement);
template <link::Expansion E>
void write_update_head(std::vector<std::uint8_t>& out, std::uint32_t blocks, bool transport = false);
template <link::Expansion E>
bool write_create_self_block(std::vector<std::uint8_t>& out, std::uint64_t guid, Movement const& movement);
template <link::Expansion E>
bool write_create_item_block(std::vector<std::uint8_t>& out, std::uint64_t guid, bool container, bool born = false);
// The head of a block of values among others: write_update_head counts it, its values follow.
void write_values_block(std::vector<std::uint8_t>& out, std::uint64_t guid);
template <link::Expansion E>
bool write_values_head(std::vector<std::uint8_t>& out, std::uint64_t guid);
// One block that creates another player than the client's own; its values follow (those others see). `path`: it is on one
// (under_way), and `movement` is where that has it now.
template <link::Expansion E>
bool write_create_player_block(std::vector<std::uint8_t>& out, std::uint64_t guid, MovementInfo const& movement,
                               std::array<float, 8> const& speeds, UnitPath const* path = nullptr);
// One block that creates what stands where it is and is neither a unit nor a game object: a corpse, an area on the ground (type 6); its values follow.
struct Still
{
    std::uint64_t guid = 0;
    std::uint8_t type_id = 0;
    bool appears = false; // before the client's eyes: CREATE_OBJECT2
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
};
template <link::Expansion E>
void write_create_still_block(std::vector<std::uint8_t>& out, Still const& what);
// One block OUT_OF_RANGE_OBJECTS: the objects the client forgets; the same in the three versions.
template <link::Expansion E>
bool write_out_of_range_block(std::vector<std::uint8_t>& out, std::span<const std::uint64_t> guids);

// The values of a block: u8 mask blocks, the mask, one u32 per set bit in ascending order. `words`: (index, value) in
// ascending index, at the numbers of the block's version.
struct IndexedValue
{
    std::uint16_t index = 0;
    std::uint32_t value = 0;
};
void write_values(std::vector<std::uint8_t>& out, std::span<const IndexedValue> words);

// What a test reads back of a block of values: its GUID and the values it carries.
struct UpdatedValues
{
    std::uint64_t guid = 0;
    std::vector<std::uint32_t> values; // every field up to the end of the mask, 0 when not set
    std::vector<bool> set;
};
[[nodiscard]] cm::expected<UpdatedValues, std::string> read_values_update(std::span<const std::uint8_t> body);

// One SMSG_UPDATE_OBJECT that creates the active player.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_create_active_player(
    std::uint64_t guid, Movement const& movement, Values const& values);

// What a test reads back of a block that creates an object: its GUID, type id, update flags, position and values
// (read_create_active_player: the active player's block of an update that creates it, among its items and those near it;
// read_create_objects: every block).
struct CreatedObject
{
    std::uint64_t guid = 0;
    std::uint8_t type_id = 0;
    std::uint16_t flags = 0;
    std::uint32_t path_ms = 0; // a transport's: the time of its path
    Movement movement;
    MovementInfo motion; // a living object's movement, as written (but for the flag of its path)
    bool moves = false;  // along a path
    UnitPath path;
    std::vector<std::uint32_t> values; // every field up to the end of the mask, 0 when not set
    std::vector<bool> set;
};
[[nodiscard]] cm::expected<CreatedObject, std::string> read_create_active_player(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::vector<CreatedObject>, std::string> read_create_objects(
    std::span<const std::uint8_t> body);
// An update of blocks that create objects, perhaps after one block of objects out of range. Before 3.3.5a its head must say whether one is a transport.
struct UpdateBlocks
{
    std::vector<std::uint64_t> out_of_range;
    std::vector<CreatedObject> created;
};
[[nodiscard]] cm::expected<UpdateBlocks, std::string> read_update_blocks(std::span<const std::uint8_t> body);

// A packed GUID: a mask byte, then the GUID's non-zero bytes (bit i: byte i).
void write_packed_guid(std::vector<std::uint8_t>& out, std::uint64_t guid);
// One at the reader's position (a short body: r.ok() is false after it).
[[nodiscard]] std::uint64_t read_packed_guid(bytes::Reader& r);

} // namespace cm::client
