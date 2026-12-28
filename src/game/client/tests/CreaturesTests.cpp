// SPDX-License-Identifier: MIT
// The creatures on the wire, in every version: the block that creates one, standing, walking, flying, a vehicle,
// and its values, byte for byte as the official servers sent them (1.12.1, 2.4.1, 3.3.5a); the question about its name
// and the answer, the same way; both readers bounded.
#include "game/client/packets/Queries.h"
#include "game/client/packets/Units.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;
using Bytes = std::vector<std::uint8_t>;

namespace
{

Bytes block(CreatedUnit const& unit, UnitPath const* path)
{
    Bytes out;
    switch (detail::process_expansion())
    {
    case Expansion::classic:
        write_create_unit_block<Expansion::classic>(out, unit, path);
        break;
    case Expansion::tbc:
        write_create_unit_block<Expansion::tbc>(out, unit, path);
        break;
    case Expansion::wotlk:
        write_create_unit_block<Expansion::wotlk>(out, unit, path);
        break;
    }
    return out;
}

// The official blocks.
constexpr std::string_view classic_standing = // Balir Frosthammer (713), a mace in hand
    "02f30617c90201f003700000000064d6bf4c3e44c2c53280a9431cbabf43dd357a40000000000000204000000041000090407"
    "21c974000002040db0f494001000000061f00409a3e43000000000000000000c01e000a001000000006170000c90201f00900"
    "0000c90200000000803f640000006400000040420f00640000006400000040420f000500000037000000000100010e1d00000"
    "204020d0300000000130000dc050000dc050000fca9b13e0000c03f4b0500004b0500000000803f0200000001000000";
constexpr std::string_view classic_walking = // 853, on a path of 12 points; two auras
    "02f38469550301f003700101400064d6bf4c0352c1c50620bf43d013c5435776843e000000000000204000000041000090407"
    "21c974000002040db0f494000000000591c0000781f000069fa561a0c00000083dec1c5bb7bbc4381ccc24322d7c1c53fadbc"
    "4381ccc243e8c2c1c50035bd434b19c3433cbdc1c5005abd435f3ac343c4adc1c5809bbd435f8ac343d48ec1c5801ebe435fda"
    "c343a077c1c5c080be435f4ac4432868c1c540c2be435f9ac443b058c1c5c003bf435feac4433849c1c54045bf435f4ac543c4"
    "42c1c56760bf435f7ac543c442c1c56760bf435f7ac543c442c1c56760bf435f7ac54301000000061f00409abe530000000000"
    "00200002c01e0002001000000084690000550301f009000000550300000000803f640000006400000040420f00640000006400"
    "000040420f00370000003900000000010001391d0000c119000002060111020000000203011a0010000004000000ff000000d0"
    "070000d0070000fca9b13e0000c03f3e0600003e0600000000803f01000000";
constexpr std::string_view tbc_standing = // John Burnside (2457), a banker of Stormwind
    "02dbce01990930f1037000000000005cbe8f121bad0bc66d221b444336c742c092013f000000000000204000000041000090"
    "40721c9740000020400000e04000009040db0f49400b000000081f00409a1e40000000000000000040000000d80340010000"
    "0000020000000000ce010099090030f109000000990900000000803f640000006400000040420f0064000000640000004042"
    "0f002d0000000c00000000010001001200003a000000d0070000d007000008ac9c3e0000c03f9d0500009d0500000000803f"
    "0100020001100000";
constexpr std::string_view tbc_turning = // 5595, running to where it will face an angle
    "02db0851db1530f103700100000800196faa2eab30a3c51541ccc4f9faf84319d4283f000000000000204000000041000090"
    "40721c9740000020400000e04000009040db0f494000010400b7d63340ba010000d2060000031c4e00040000003445a3c5c2"
    "6eccc4f9faf843b048a3c5908bccc4f9faf84355daa2c55635cbc4f9faf84355daa2c55635cbc4f9faf84355daa2c55635cb"
    "c4f9faf8430b000000081f00409a7e4f000000000000000000040000d803400100000000020000000000085100db150030f1"
    "09000000db1500000000803f640000006400000040420f00640000006400000040420f00410000003900000000010001541d"
    "0000d82a00000200ff010d0300000406ff010e0400001090080009000000d0070000d0070000fca9b13e0000c03fc70d0000"
    "c70d00000000803f0100000001100000";
constexpr std::string_view tbc_flying = // 21722
    "02de8108da5430f1037001040008005cb5111cb4f984c58ce7cf435077a0425afad43e000000007155d53f00000041000090"
    "40721c9740000020400000e04000009040db0f4940000300006c0300003103000053f0a30104000000ba2985c5ff2acf4366"
    "9c9c42ba2585c525bcce43669c9c42f3f784c5c1f3cf43ce9ea042f3f784c5c1f3cf43ce9ea042f3f784c5c1f3cf43ce9ea0"
    "420b000000081f00409a1e40000000000000000040000000d803400000000000020000000000008108da540030f109000000"
    "da5400000000803f640000006400000040420f00640000006400000040420f00450000003e00000000010201008000004600"
    "0000d0070000d00700009a99993e0000803f0c4e00000c4e00000000803f01100000";
constexpr std::string_view wotlk_standing = // 40374, a paladin with its mana, a weapon in hand
    "02db0f74a09d30f10360000000000000005764b2f0d08c49c4ffeb9bc52c248c4165089440000000000000204000000041000"
    "09040721c9740000020400000e04000009040db0f4940db0f4940051f00803b3b00c0d91e00010000000001000004000f7400"
    "a09d0030f109000000b69d00000000803f00020000383100009a0f0000640000006400000040420f00383100009a0f0000640"
    "000006400000040420f00500000007e000000c54d00000083000000080000d0070000d00700008716093f000028404b7c00004"
    "b7c00000000803f2a1100000000803f";
constexpr std::string_view wotlk_turning = // 3297
    "02dbf91ee10c30f1036000010000080000d48fb9f070995ec4a8ca9ac5379584414c5dd83e000000000000204000000041000"
    "09040721c9740000020400000e04000009040db0f4940db0f4940001002008a458e4062060000280a000080e732000000803f"
    "0000803f000000000000000007000000aafc61c418fd9ac5e40f7741003b62c4e8fe9ac5e40f7741a02d60c460e19ac561418"
    "041a05a5ec420c79ac56141854160fc5cc470b39ac561418a4114555cc40eaa9ac541c78d4114555cc40eaa9ac541c78d4100"
    "14555cc40eaa9ac541c78d41051f0080393900c0d91e0001000000000400000400f91e00e10c0030f109000000e10c0000000"
    "0803f00010001aa060000640000006400000040420f00aa060000640000006400000040420f001c0000006d03000070070000"
    "1000000000080000d0070000d007000008ac9c3e0000c03ff30f0000f30f00000000803f010100000000803f";
constexpr std::string_view wotlk_flying = // 40363
    "02db6aeeab9d30f10360000104000800005764b2f0725849c40f129cc5744e9f413567594000000000000080400000604100"
    "009040721c9740000020400000e04000009040db0f4940db0f4940003000001100000097020000504f2f000000803f0000803"
    "f0000000000000000040000009e9649c4f5139cc5744e9f41725849c40f129cc5744e9f417f964bc4ca249cc5744e9f417f96"
    "4bc4ca249cc5744e9f41017f964bc4ca249cc5744e9f41051f0080393900c0d81e00010000000004000004006aee00ab9d003"
    "0f109000000ab9d00000000803f000102012a000000640000006400000040420f002a000000640000006400000040420f0001"
    "000000230000000003000200080000d0070000d00700003333333e3333b33ef1580000f15800000000803f010000000000803f";
constexpr std::string_view wotlk_vehicle = // 33778
    "02db130bf28350f103e0000000000100008c8589a97c51b545871ce743c8b624440805ac40000000000000204000000041000"
    "09040721c97400000204000006041000090401904863f1904863f6c0000000805ac40051f0080393900c0d81a040100000000"
    "0400000400130b00f2830050f109000000f28300000000803f00010201ad8e0000640000006400000040420f00ad8e0000640"
    "000006400000040420f004f000000160800000080000200080000d0070000d00700000000803fc7570000c757000001000000"
    "0000803f010000000000803f";

// A block without the last words of its mask when they are 0: the official servers give a creature's whole mask (8
// words in 2.4.1), ours ends at the last value, as a player's does.
Bytes trimmed(Bytes bytes)
{
    auto const read = read_create_unit_block(bytes);
    if (!read || read->values.empty())
        return {};
    auto const needed = std::size_t{read->values.back().index} / 32 + 1;
    std::size_t blocks = needed;
    std::size_t const before = bytes.size() - 4 * read->values.size(); // the values start there
    while (bytes[before - 4 * blocks - 1] != blocks)
        ++blocks;
    auto const at = static_cast<std::ptrdiff_t>(before);
    auto const spare = static_cast<std::ptrdiff_t>(4 * (blocks - needed));
    bytes[before - 4 * blocks - 1] = static_cast<std::uint8_t>(needed);
    bytes.erase(bytes.begin() + at - spare, bytes.begin() + at);
    return bytes;
}

struct Official
{
    Expansion expansion;
    std::string_view bytes;
};
constexpr std::array official{
    Official{Expansion::classic, classic_standing}, Official{Expansion::classic, classic_walking},
    Official{Expansion::tbc, tbc_standing},         Official{Expansion::tbc, tbc_turning},
    Official{Expansion::tbc, tbc_flying},           Official{Expansion::wotlk, wotlk_standing},
    Official{Expansion::wotlk, wotlk_turning},      Official{Expansion::wotlk, wotlk_flying},
    Official{Expansion::wotlk, wotlk_vehicle}};

} // namespace

BOOST_AUTO_TEST_SUITE(creatures)

BOOST_AUTO_TEST_CASE(the_official_blocks_are_written_the_same)
{
    for (auto const& [expansion, text] : official)
        BOOST_TEST_CONTEXT(to_string(expansion) << " " << text.substr(0, 24))
        {
            ScopedVersion const version{expansion};
            auto const bytes = from_hex(text);
            auto const read = read_create_unit_block(bytes);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            BOOST_TEST(read->size == bytes.size());
            auto written = block(read->unit, read->moves ? &read->path : nullptr);
            write_creature_values(written, read->unit.guid, read->values);
            BOOST_TEST(written == trimmed(bytes), boost::test_tools::per_element());
        }
}

BOOST_AUTO_TEST_CASE(what_the_official_blocks_say)
{
    {
        ScopedVersion const version{Expansion::classic};
        auto const walking = read_create_unit_block(from_hex(classic_walking));
        BOOST_TEST_REQUIRE(walking.has_value());
        BOOST_TEST(walking->unit.guid == 0xF001'0355'0000'6984U);
        BOOST_TEST(int{walking->unit.motion} == int{unit_motion::walking});
        BOOST_TEST(walking->moves);
        BOOST_TEST(!walking->path.running);
        BOOST_TEST(walking->path.points.size() == 12U);
        BOOST_TEST((walking->path.points.back() == walking->path.end));
        BOOST_TEST(walking->unit.speeds[7] == std::numbers::pi_v<float>); // the turn, after five speeds and not seven
    }
    {
        ScopedVersion const version{Expansion::tbc};
        auto const turning = read_create_unit_block(from_hex(tbc_turning));
        BOOST_TEST_REQUIRE(turning.has_value());
        BOOST_TEST(turning->path.running);
        BOOST_TEST((turning->path.facing == PathFacing::angle));
        BOOST_TEST(turning->path.passed_ms == 442U);
        BOOST_TEST(turning->path.duration_ms == 1746U);
        auto const flying = read_create_unit_block(from_hex(tbc_flying));
        BOOST_TEST_REQUIRE(flying.has_value());
        BOOST_TEST(int{flying->unit.motion} == int{unit_motion::levitating});
        BOOST_TEST(flying->path.flying);
    }
    ScopedVersion const version{Expansion::wotlk};
    auto const vehicle = read_create_unit_block(from_hex(wotlk_vehicle));
    BOOST_TEST_REQUIRE(vehicle.has_value());
    BOOST_TEST(vehicle->unit.vehicle == 108U);
    BOOST_TEST(int{vehicle->unit.motion} == int{unit_motion::can_fly});
}

// Every option of the block, written then read, in every version.
BOOST_AUTO_TEST_CASE(a_block_of_every_kind_is_read_back)
{
    CreatedUnit unit;
    unit.guid = 0xF130'0009'9900'01CEU;
    unit.appears = true;
    unit.target = 0x2DDAC3;
    unit.vehicle = 25;
    unit.motion = unit_motion::rooted | unit_motion::swimming | unit_motion::hovering;
    unit.time_ms = 77;
    unit.x = 1;
    unit.y = -2;
    unit.z = 3;
    unit.orientation = 4;
    unit.pitch = 0.5F;
    UnitPath path;
    path.id = 9;
    path.passed_ms = 100;
    path.duration_ms = 200;
    path.cyclic = true;
    path.points = {{1, 2, 3}, {4, 5, 6}};
    path.end = {4, 5, 6};
    for (auto const expansion : testing::all_versions)
        for (auto const facing : {PathFacing::none, PathFacing::angle, PathFacing::target, PathFacing::point})
            BOOST_TEST_CONTEXT(to_string(expansion) << " " << int{std::to_underlying(facing)})
            {
                ScopedVersion const version{expansion};
                path.facing = facing;
                path.angle = facing == PathFacing::angle ? 1.5F : 0.0F;
                path.target = facing == PathFacing::target ? 0xF130'0001'0200'0304U : 0U;
                path.point = facing == PathFacing::point ? PathPoint{7, 8, 9} : PathPoint{};
                auto bytes = block(unit, &path);
                auto const values = creature_values({});
                write_creature_values(bytes, unit.guid, values);
                auto const read = read_create_unit_block(bytes);
                BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
                BOOST_TEST(read->unit.appears);
                BOOST_TEST(read->unit.target == unit.target);
                BOOST_TEST(read->unit.vehicle == (expansion == Expansion::wotlk ? 25U : 0U));
                BOOST_TEST(int{read->unit.motion} == int{unit.motion});
                BOOST_TEST(read->unit.pitch == 0.5F);
                BOOST_TEST((read->path == path));
                BOOST_TEST(read->values.size() == values.size());
                BOOST_TEST(read->values[0].value == 0x9900'01CEU);
                BOOST_TEST(read->values[1].value == 0xF130'0009U);
                // Cut anywhere, it is refused.
                for (std::size_t size = 0; size < bytes.size(); ++size)
                    BOOST_TEST_REQUIRE(!read_create_unit_block(std::span{bytes}.first(size)).has_value());
            }
}

BOOST_AUTO_TEST_CASE(a_block_that_is_not_a_creatures_is_refused)
{
    ScopedVersion const version{Expansion::tbc};
    auto const with = [](std::size_t at, std::uint8_t value) {
        auto bytes = from_hex(tbc_standing);
        bytes[at] = value;
        return read_create_unit_block(bytes).has_value();
    };
    // The packed GUID takes 8 bytes here: the type is the 9th after the kind.
    auto const bytes = from_hex(tbc_standing);
    std::size_t const type = 2 + static_cast<std::size_t>(std::popcount(bytes[1]));
    BOOST_TEST(with(0, 2));
    BOOST_TEST(!with(0, 0));        // values
    BOOST_TEST(!with(type, 4));     // a player
    BOOST_TEST(!with(type + 1, 0x71)); // its own client's
    BOOST_TEST(!with(type + 3, 0x02)); // on a transport
}

// The whole of a banker of Stormwind, from what is known of it.
BOOST_AUTO_TEST_CASE(a_creature_is_told_as_the_official_servers_did)
{
    ScopedVersion const version{Expansion::tbc};
    CreatedUnit unit;
    unit.guid = 0xF130'0009'9900'01CEU;
    unit.time_ms = 311410268;
    unit.x = -8939.2763671875F;
    unit.y = 620.5379028320312F;
    unit.z = 99.6059799194336F;
    unit.orientation = 0.5061454772949219F;
    CreatureLook look;
    look.entry = 2457;
    look.level = 45;
    look.faction = 12;
    look.unit_flags = 0x1200;
    look.npc_flags = 0x20001;
    look.bounding_radius = 0.306F;
    look.combat_reach = 1.5F;
    look.display = look.native_display = 1437;
    look.sheath_state = 1;
    auto bytes = block(unit, nullptr);
    write_creature_values(bytes, unit.guid, creature_values(look));
    auto expected = trimmed(from_hex(tbc_standing));
    // It has an aura's state (0x76 = 0x3A, its level's field without an aura): not told here, and its bit neither.
    std::size_t const mask = block(unit, nullptr).size() + 1;
    expected[mask + 4 * (0x76 / 32) + (0x76 % 32) / 8] &= static_cast<std::uint8_t>(~(1U << (0x76 % 8)));
    auto const level = std::ranges::search(expected, from_hex("3a000000"));
    BOOST_TEST_REQUIRE(!level.empty());
    expected.erase(level.begin(), level.end());
    BOOST_TEST(bytes == expected, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(what_it_holds_is_told_in_each_versions_way)
{
    CreatureLook look;
    look.unit_class = 2;
    look.gender = 1;
    look.mana = look.max_mana = 0xF9A;
    look.sheath_state = 1;
    look.pvp_flags = 1;
    look.unit_flags_2 = 0x800;
    // A sword that sounds as itself, in the main hand; a bow.
    look.weapons[0] = {.item = 25, .display = 0x1D0E, .item_class = 2, .item_subclass = 7, .sound_subclass = 0xFF,
                       .material = 1, .inventory_type = 13, .sheath = 3};
    look.weapons[2] = {.item = 2504, .display = 0x19C1, .item_class = 2, .item_subclass = 2, .sound_subclass = 0xFF,
                       .material = 2, .inventory_type = 15, .sheath = 0};
    for (auto const expansion : testing::all_versions)
        BOOST_TEST_CONTEXT(to_string(expansion))
        {
            ScopedVersion const version{expansion};
            auto const values = creature_values(look);
            BOOST_TEST(std::ranges::is_sorted(values, std::ranges::less_equal{}, &IndexedValue::index));
            auto const get = [&](Field field, std::uint16_t offset = 0) -> std::uint32_t {
                auto const at = slot(field);
                if (!at)
                    return 0xDEAD;
                auto const found = std::ranges::find(values, at->position + offset, &IndexedValue::index);
                return found == values.end() ? 0 : found->value;
            };
            bool const wotlk = expansion == Expansion::wotlk;
            bool const classic = expansion == Expansion::classic;
            BOOST_TEST(get(Field::UNIT_FIELD_BYTES_0) == 0x00010200U);
            BOOST_TEST(get(Field::UNIT_FIELD_POWER1) == 0xF9AU);
            BOOST_TEST(get(Field::UNIT_FIELD_MAXPOWER3) == 100U);
            BOOST_TEST(get(Field::UNIT_FIELD_MAXPOWER4) == (wotlk ? 100U : 0U));
            BOOST_TEST(get(Field::UNIT_FIELD_MAXPOWER5) == 1'000'000U);
            BOOST_TEST(get(Field::UNIT_FIELD_BYTES_2) == (wotlk ? 0x101U : classic ? 0x1U : 0x1001U));
            if (wotlk)
            {
                BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_ID) == 25U);
                BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_ID, 1) == 0U);
                BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_ID, 2) == 2504U);
                BOOST_TEST(get(Field::UNIT_FIELD_FLAGS_2) == 0x800U);
                BOOST_TEST(get(Field::UNIT_FIELD_BASE_MANA) == 0xF9AU);
                BOOST_TEST(get(Field::UNIT_FIELD_HOVERHEIGHT) == 0x3F80'0000U);
                continue;
            }
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_DISPLAY) == 0x1D0EU);
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_DISPLAY, 1) == 0U);
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_SLOT_DISPLAY, 2) == 0x19C1U);
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_INFO) == (classic ? 0x0D010702U : 0x01FF0702U));
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_INFO, 1) == (classic ? 0x3U : 0x30DU));
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_INFO, 4) == (classic ? 0x0F020202U : 0x02FF0202U));
            BOOST_TEST(get(Field::UNIT_VIRTUAL_ITEM_INFO, 5) == (classic ? 0U : 0x0FU));
        }
}

BOOST_AUTO_TEST_CASE(the_question_about_a_creature)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        auto const bytes = write_creature_query({68, 0xF130'0000'4400'0001U});
        BOOST_TEST((bytes == Bytes{68, 0, 0, 0, 1, 0, 0, 0x44, 0, 0, 0x30, 0xF1}));
        auto const read = read_creature_query(bytes);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->entry == 68U);
        BOOST_TEST(read->guid == 0xF130'0000'4400'0001U);
        BOOST_TEST(!read_creature_query(std::span{bytes}.first(11)).has_value());
        auto longer = bytes;
        longer.push_back(0);
        BOOST_TEST(!read_creature_query(longer).has_value());
        BOOST_TEST(!read_creature_query({}).has_value());
    }
}

BOOST_AUTO_TEST_CASE(the_answers_of_the_official_servers)
{
    auto const check = [](Expansion expansion, std::string_view text, CreatureAnswer const& answer) {
        BOOST_TEST_CONTEXT(to_string(expansion) << " " << answer.name)
        {
            ScopedVersion const version{expansion};
            auto const bytes = from_hex(text);
            auto const written = write_creature_query_response(answer);
            BOOST_TEST_REQUIRE(written.has_value());
            BOOST_TEST(*written == bytes, boost::test_tools::per_element());
            auto const read = read_creature_query_response(bytes);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            BOOST_TEST((*read == answer));
            for (std::size_t size = 0; size < bytes.size(); ++size)
                BOOST_TEST_REQUIRE(!read_creature_query_response(std::span{bytes}.first(size)).has_value());
        }
    };
    CreatureAnswer thrall;
    thrall.entry = 4949;
    thrall.name = "Thrall";
    thrall.subname = "Warchief";
    thrall.type_flags = 0x08C91000;
    thrall.type = 7;
    thrall.rank = 3;
    thrall.displays = {4527};
    thrall.racial_leader = true;
    check(Expansion::classic,
          "55130000546872616c6c000000005761726368696566000010c9080700000000000000030000000000000000000000af1100000001",
          thrall);
    CreatureAnswer balir;
    balir.entry = 713;
    balir.name = "Balir Frosthammer";
    balir.type_flags = 0x08480066;
    balir.type = 7;
    balir.displays = {1355};
    balir.civilian = true;
    check(Expansion::classic,
          "c902000042616c69722046726f737468616d6d6572000000000066004808070000000000000000000000000000000000000"
          "04b0500000100",
          balir);
    CreatureAnswer guard;
    guard.entry = 1423;
    guard.name = "Stormwind Guard";
    guard.icon = "Directions";
    guard.type = 7;
    guard.displays = {3258, 3257};
    guard.health_multiplier = 3;
    check(Expansion::tbc,
          "8f05000053746f726d77696e642047756172640000000000446972656374696f6e7300000000000700000000000000000000"
          "000000000000000000ba0c0000b90c00000000000000000000000040400000803f00",
          guard);
    CreatureAnswer beast;
    beast.entry = 16347;
    beast.name = "Starving Ghostclaw";
    beast.type_flags = 1;
    beast.type = 1;
    beast.family = 2;
    beast.displays = {18167};
    beast.quest_items = {22570};
    beast.movement_info = 144;
    check(Expansion::wotlk,
          "db3f00005374617276696e672047686f7374636c6177000000000000010000000100000002000000000000000000000000000000f7"
          "4600000000000000000000000000000000803f0000803f002a580000000000000000000000000000000000000000000090000000",
          beast);
}

BOOST_AUTO_TEST_CASE(an_unknown_creature_and_what_cannot_be_answered)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        CreatureAnswer unknown;
        unknown.entry = 0x1234;
        unknown.known = false;
        auto const bytes = write_creature_query_response(unknown);
        BOOST_TEST_REQUIRE(bytes.has_value());
        BOOST_TEST((*bytes == Bytes{0x34, 0x12, 0, 0x80}));
        auto const read = read_creature_query_response(*bytes);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST((*read == unknown));
        unknown.entry = 0x8000'0001;
        BOOST_TEST(!write_creature_query_response(unknown).has_value());
        CreatureAnswer cut;
        cut.entry = 1;
        cut.name = std::string{"a\0b", 3};
        BOOST_TEST(!write_creature_query_response(cut).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
