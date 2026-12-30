// SPDX-License-Identifier: MIT
// An object of the world (a door, a chest, a vein, a mailbox, a chair, a sign...), as those who see it are told of it:
// its block in SMSG_UPDATE_OBJECT, and the question about its name with its answer, in the three versions. The layouts
// are the official servers'. Not written here: an object with a maker (OBJECT_FIELD_CREATED_BY: a player's campfire, a
// bobber), aboard a ship, or in the middle of its animation.
//
//   u8 2 (CREATE_OBJECT: it comes into view) or 3 (CREATE_OBJECT2: it has just appeared: the client plays its birth),
//   its packed GUID, u8 5 (GAMEOBJECT), the update flags, then what they announce:
//     1.12.1   u8  0x50: f32 x, y, z, orientation; u32 1
//     2.4.3    u8  0x58: the same position; u32 its GUID's low word, u32 its high word
//     3.3.5a   u16 0x340: u8 0 (it rides nothing), f32 x, y, z, x, y, z, orientation, f32 0 (the
//                  orientation of a corpse or of a dynamic object, which are not here); i64 its rotation, packed
//   A transport (types 11 and 15, and the trapdoors, 35, of 3.3.5a) has the flag 0x02 too: u32 the time of its path,
//   after those (in 3.3.5a before the rotation, and 0x242: only the four floats of the position). The client moves it
//   itself from there. The high part of its GUID is its own (transport_guid_high, Update.h); any other object's is 0xF110.
//   Nobody can board one without the flag object_flag::transport. Its time is that of the path when the packet arrives: half a
//   round trip more than when it leaves.
//   In 3.3.5a the official servers mostly add HIGHGUID (0x10) with a word of garbage: not written.
//
//   Its values, those of 0 not sent (Update.h). The rotation is a quaternion: a field in the first two versions, which
//   repeat the position too; packed in the block in 3.3.5a, x on 22 bits, y and z on 21, w found back (so positive),
//   each to the nearest. At rest an object's animation is over: always 100 per cent, 255 in 3.3.5a (where a
//   building, 33, tells its health there: to do with them). Less makes the client play the opening or the closing when the
//   object comes into view.
//
//   CMSG_GAMEOBJECT_QUERY            u32 entry, u64 GUID
//   SMSG_GAMEOBJECT_QUERY_RESPONSE   u32 entry, u32 type, u32 display, the name, 3 more names (empty), the cursor over
//                                    it; since 2.4.3: the text of the bar while it opens, while it closes; 24 x u32
//                                    its type's own fields; since 2.4.3 (not in 2.4.2): f32 its size; 3.3.5a: 6 x u32
//                                    the quest items it holds
//                                    unknown: u32 entry | 0x80000000, nothing more
//                                    Always answered: the client asks once
//
// Used, the same in the three versions:
//   CMSG_GAMEOBJ_USE               u64 GUID (3.3.5a sends CMSG_GAMEOBJ_REPORT_USE too, the same body, for the
//                                  achievements)
//   its change                     the block VALUES of SMSG_UPDATE_OBJECT, its flags and its state alone
//   SMSG_GAMEOBJECT_PAGETEXT       u64 GUID: its client opens the page of its fields; 1.12.1's closes
//                                  it when it is told again of the same object
//   CMSG_PAGE_TEXT_QUERY           u32 page, u64 what is read (an object, an item)
//   SMSG_PAGE_TEXT_QUERY_RESPONSE  u32 page, its text, u32 the next one (0: none)
//
// The ships and the zeppelins (type 15) are written as any transport, but nothing here makes them sail. They will ask
// for: their path (TaxiPathNode.dbc: legs over several maps, stops) and its period, the same clock for all (in 3.3.5a
// the period is their level's field, and `progress` = time % period / period); their GUID;
// telling them to a whole map, whatever the distance, and first in their update; the passengers' own movement (their
// place aboard, in the blocks of units and players); and the change of map aboard.
#pragma once

#include "game/client/packets/Update.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

struct Rotation // a quaternion of length 1; q and -q are the same
{
    float x = 0;
    float y = 0;
    float z = 0;
    float w = 1;

    friend bool operator==(Rotation const&, Rotation const&) = default;
};
[[nodiscard]] std::uint64_t pack_rotation(Rotation const& rotation) noexcept; // 3.3.5a
[[nodiscard]] Rotation unpack_rotation(std::uint64_t packed) noexcept;

namespace object_state // ObjectLook::state
{
inline constexpr std::uint8_t open = 0;   // or used
inline constexpr std::uint8_t closed = 1; // or ready
inline constexpr std::uint8_t broken = 2; // open the other way
} // namespace object_state

namespace object_flag // ObjectLook::flags
{
inline constexpr std::uint32_t in_use = 0x01; // it moves, or stays open for a while: its client cannot use it
inline constexpr std::uint32_t locked = 0x02;
inline constexpr std::uint32_t conditional = 0x04; // object_offer::usable is asked
inline constexpr std::uint32_t transport = 0x08; // an elevator, a ship: one can board it
inline constexpr std::uint32_t no_interact = 0x10;
} // namespace object_flag

// What the one who is told may do with it (each viewer has his own: his quests).
namespace object_offer // PlacedObject::offer
{
inline constexpr std::uint16_t usable = 0x01; // for one whose flags ask for a condition (0x04)
inline constexpr std::uint16_t lit = 0x02;    // a portal of a dungeon at the difficulty he chose: not half transparent
inline constexpr std::uint16_t refused = 0x04;
inline constexpr std::uint16_t sparkles = 0x08;
} // namespace object_offer

// What is seen of an object, the same for all those alike.
struct ObjectLook
{
    std::uint32_t entry = 0;
    std::uint32_t display = 0;
    float scale = 1;
    std::uint32_t flags = 0;
    std::uint32_t faction = 0;
    std::uint32_t level = 0;
    std::uint8_t type = 0;
    std::uint8_t state = object_state::closed;
    std::uint8_t artkit = 0; // GameObjectArtKit: other textures

    friend bool operator==(ObjectLook const&, ObjectLook const&) = default;
};
// Its block tells the time of its path (an elevator, a ship, a trapdoor).
[[nodiscard]] constexpr bool is_transport(std::uint8_t type) noexcept
{
    return type == 11 || type == 15 || type == 35;
}

struct PlacedObject
{
    std::uint64_t guid = 0;
    bool appears = false; // before the client's eyes
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0; // in [-π, π], as the official servers tell it
    Rotation rotation;
    Rotation path_rotation;   // 3.3.5a (GAMEOBJECT_PARENTROTATION)
    std::uint16_t offer = 0;  // object_offer
    std::uint32_t time_ms = 0;  // a transport's
    std::uint16_t progress = 0; // an elevator's or a ship's in 3.3.5a: how much of its path it has done, of 65535

    friend bool operator==(PlacedObject const&, PlacedObject const&) = default;
};

// Its values at the numbers of the process's version, in ascending order. A change of an object seen is the block
// VALUES (write_values_head) of those that differ from before.
class ObjectValues
{
public:
    [[nodiscard]] std::span<const IndexedValue> all() const noexcept { return std::span{m_values}.first(m_count); }
    void add(std::size_t index, std::uint32_t value) noexcept // a value of 0 is not told; past the most, neither
    {
        if (value != 0 && m_count < m_values.size())
            m_values[m_count++] = {static_cast<std::uint16_t>(index), value};
    }

private:
    std::array<IndexedValue, 26> m_values{}; // GAMEOBJECT_END, the most of the three versions
    std::size_t m_count = 0;
};
[[nodiscard]] ObjectValues object_values(PlacedObject const& object, ObjectLook const& look);

// The block for the version E up to its values, for whoever keeps them itself (write_values), appended to `out`.
template <link::Expansion E>
void write_create_object_head(std::vector<std::uint8_t>& out, PlacedObject const& object, std::uint8_t type);
// The whole block, its values with it.
template <link::Expansion E>
void write_create_object_block(std::vector<std::uint8_t>& out, PlacedObject const& object, ObjectLook const& look);

// SMSG_UPDATE_OBJECT for one who knows it: what differs between two looks of `object`, its body appended to `out`.
template <link::Expansion E>
void write_object_change(std::vector<std::uint8_t>& out, PlacedObject const& object, ObjectLook const& before,
                         ObjectLook const& now);

// A block read back, as the process's version has it (the tests); what is not written here is refused.
struct ReadObject
{
    PlacedObject object;
    ObjectLook look;
    std::size_t size = 0; // the bytes of the block
};
[[nodiscard]] cm::expected<ReadObject, std::string> read_create_object_block(std::span<const std::uint8_t> body);

struct ObjectQuery
{
    std::uint32_t entry = 0;
    std::uint64_t guid = 0;
};
[[nodiscard]] cm::expected<ObjectQuery, std::string> read_object_query(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_object_query(ObjectQuery const& query); // a test's client

// What the version's answer has no place for is not told.
struct ObjectAnswer
{
    std::uint32_t entry = 0;
    bool known = true; // false: nothing else is told
    std::uint32_t type = 0;
    std::uint32_t display = 0;
    std::string name;
    std::string icon;
    std::string opening;
    std::string closing;
    std::array<std::uint32_t, 24> fields{};
    float size = 1;
    std::array<std::uint32_t, 6> quest_items{};

    friend bool operator==(ObjectAnswer const&, ObjectAnswer const&) = default;
};
// Fails for a text with a zero in it, or an entry past 31 bits (the unknown's mark). Its texts are cut to what the client
// holds (Texts.h).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_object_query_response(
    ObjectAnswer const& answer);
[[nodiscard]] cm::expected<ObjectAnswer, std::string> read_object_query_response(
    std::span<const std::uint8_t> body); // the tests

[[nodiscard]] cm::expected<std::uint64_t, std::string> read_object_use(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_object_guid(std::uint64_t guid); // PAGETEXT's; a test's use

struct PageQuery
{
    std::uint32_t page = 0;
    std::uint64_t read = 0;
};
[[nodiscard]] cm::expected<PageQuery, std::string> read_page_query(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_page_query(PageQuery const& query); // a test's client

struct PageAnswer
{
    std::uint32_t page = 0;
    std::string text;
    std::uint32_t next = 0;

    friend bool operator==(PageAnswer const&, PageAnswer const&) = default;
};
// Its text cut to what the client holds (max_page_text, Texts.h).
[[nodiscard]] std::vector<std::uint8_t> write_page(std::uint32_t page, std::string_view text, std::uint32_t next);
[[nodiscard]] cm::expected<PageAnswer, std::string> read_page(std::span<const std::uint8_t> body); // the tests

} // namespace cm::client
