// SPDX-License-Identifier: MIT
// The objects of the world on the wire, in every version: the block that creates one, a chair, a mailbox, an open
// door, a tilted one, a trap, a chest for a quest, an elevator, byte for byte as the official servers sent them
// (1.12.1, 2.4.1, 3.3.5a); its rotation packed; the question about its name and the answer, the same way; the readers
// bounded.
#include "game/client/packets/Objects.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;
using Bytes = std::vector<std::uint8_t>;

namespace
{

Bytes block(PlacedObject const& object, ObjectLook const& look)
{
    Bytes out;
    switch (detail::process_expansion())
    {
    case Expansion::classic:
        write_create_object_block<Expansion::classic>(out, object, look);
        break;
    case Expansion::tbc:
        write_create_object_block<Expansion::tbc>(out, object, look);
        break;
    case Expansion::wotlk:
        write_create_object_block<Expansion::wotlk>(out, object, look);
        break;
    }
    return out;
}

struct Official
{
    Expansion expansion;
    std::uint32_t entry;
    std::uint8_t type;
    std::string_view bytes;
};

constexpr std::string_view tbc_mailbox =
    "02f99747cf0210f10558c742fec4e7c0a645b51316c1525125c097000047cf0210f1011ff1270197000047cf0210f12100000047cf0200"
    "0000803f651b00004415763f4b208dbe01000000c742fec4e7c0a645b51316c1525125c01300000064000000";
constexpr std::string_view tbc_elevator =
    "02f906a3cb0220f1055acbaefcc4ed55ab455fec564286ceec3e060000a3cb0220f1ef3f420d011ff32701060000a3cb0220f121000000"
    "a3cb02000000803f721b0000280000009fb36a3e602f793f01000000cbaefcc4ed55ab455fec564286ceec3e0b00000064000000";
constexpr std::string_view wotlk_mailbox =
    "02fb7006bce00210f105400300b9672e45c77465448d52b341b9672e45c77465448d52b341f98f94bf00000000313a170000000000011f"
    "e10200700600bce00210f121000000bce002000000803f871e00000000803f0000ffff9e070000011300ff";
constexpr std::string_view wotlk_elevator =
    "02c156c01f05420247c28245c10ca5455ef01d422eb54540daabd82f98fe0f0000000000011f730200560000000000c01f210000002654"
    "02000000803f33060000280000008be97f3fe270d63c00007151010b00ff";

constexpr std::array official{
    // The signpost of Kharanos and its anvil (15/10/2006).
    Official{Expansion::classic, 1572, 5,
             "02c3270201f00550befbc2c5e7c89d435699bf43e00fc93f01000000011ff1270127020000000001f02100000024060000000"
             "0803f1a000000f704353ff704353f01000000befbc2c5e7c89d435699bf43e00fc93f0500000064000000"},
    Official{Expansion::classic, 32847, 8,
             "02c3200c01f0055027afbec52bd2bd43f6c2c543e7cb16c001000000011ff12701200c0000000001f0210000004f800000000"
             "0803fa600000061836c3f0aefc3be0100000027afbec52bd2bd43f6c2c543e7cb16c00800000064000000"},
    Official{Expansion::tbc, 2061, 6, // the fire of a campfire: a trap without a model, with its level
             "02db890c0d0810f105583a5c02c5b0fea545ae7409c23fdc8dbf890c000d080010f1011ff07701890c000d080010f12100000"
             "00d0800000000803ff3b506bfb0b0593f010000003a5c02c5b0fea545ae7409c23fdc8dbf0e00000006000000010000006400"
             "0000"},
    Official{Expansion::tbc, 183203, 11, tbc_elevator},
    Official{Expansion::tbc, 184135, 19, tbc_mailbox},
    Official{Expansion::tbc, 185325, 8, // tilted
             "02fb2102edd30210f10558d5a8d8c435fbad4530101fc2d80f4940210200edd30210f1011ffd2701210200edd30210f121000"
             "000edd302000000803fc000000011c4f9bc9c1a68bd14787f3fb9e2e2ba01000000d5a8d8c435fbad4530101fc2d80f494008"
             "00000064000000"},
    Official{Expansion::tbc, 176116, 3, // a chest of a quest its viewer has
             "02ff0b4c01f4af0210f105581976b0449e7f68c5f7589c424cbe8c3f0b4c01f4af0210f1011ff32f010b4c01f4af0210f1210"
             "00000f4af02000000803f871000000400000077c2053fa0465a3f010000001976b0449e7f68c5f7589c424cbe8c3f09000000"
             "0300000064000000"},
    Official{Expansion::wotlk, 188604, 19, wotlk_mailbox},
    Official{Expansion::wotlk, 152614, 11, wotlk_elevator},
    Official{Expansion::wotlk, 188140, 3, // a node of a quest
             "02ff6b9c26ecde0210f50540030055006d45034dd0459032174355006d45034dd04590321743f504acbf000000002f0a16000"
             "0000000011f6302006b9c26ecde0210f521000000ecde0200cdcccc3e95130000040000000000803f0900ffff010300ff"},
    Official{Expansion::wotlk, 191370, 6, // a trap of level 70
             "02fbc8138aeb0210f1054003008793684582ac0dc5570c33438793684582ac0dc5570c3343b39281bf00000000393e1800000"
             "00000011fe10300c813008aeb0210f1210000008aeb02000000803f9b1000000000803f0000ffff0e00000046000000010600"
             "ff"},
    Official{Expansion::wotlk, 191678, 5, // in Dalaran, whose own rotation it is told
             "02fb4f0abeec0210f10540030046f7b345123319440095244446f7b3451233194400952444241810c000000000038f1100000"
             "00000011f7102004f0a00beec0210f121000000beec02007b142e3fce1f0000bfe8aabef350713f0000ffff010500ff"},
};

} // namespace

BOOST_AUTO_TEST_SUITE(objects)

BOOST_AUTO_TEST_CASE(the_official_blocks_are_written_the_same)
{
    for (auto const& [expansion, entry, type, text] : official)
        BOOST_TEST_CONTEXT(to_string(expansion) << " " << entry)
        {
            ScopedVersion const version{expansion};
            auto const bytes = from_hex(text);
            auto const read = read_create_object_block(bytes);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            BOOST_TEST(read->size == bytes.size());
            BOOST_TEST(read->look.entry == entry);
            BOOST_TEST(int{read->look.type} == int{type});
            BOOST_TEST(block(read->object, read->look) == bytes, boost::test_tools::per_element());
            // Cut anywhere, it is refused.
            for (std::size_t size = 0; size < bytes.size(); ++size)
                BOOST_TEST_REQUIRE(!read_create_object_block(std::span{bytes}.first(size)).has_value());
        }
}

// From what is known of them: a mailbox and an elevator of Shattrath.
BOOST_AUTO_TEST_CASE(an_object_is_told_as_the_official_servers_did)
{
    ObjectLook look;
    look.entry = 184135;
    look.display = 7013;
    look.type = 19;
    PlacedObject object;
    object.guid = 0xF110'02CF'4700'0097U;
    object.x = -2034.0868F;
    object.y = 5336.1128F;
    object.z = -9.3798113F;
    object.orientation = -2.5830882F;
    object.rotation = {0, 0, std::sin(object.orientation / 2) * -1, std::cos(object.orientation / 2) * -1};
    {
        ScopedVersion const version{Expansion::tbc};
        auto const read = read_create_object_block(block(object, look));
        auto const told = read_create_object_block(from_hex(tbc_mailbox));
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST_REQUIRE(told.has_value());
        BOOST_TEST((read->look == told->look));
        BOOST_TEST(read->object.guid == told->object.guid);
        BOOST_TEST(read->object.x == told->object.x, boost::test_tools::tolerance(1e-6F));
        BOOST_TEST(read->object.orientation == told->object.orientation, boost::test_tools::tolerance(1e-6F));
        BOOST_TEST(read->object.rotation.z == told->object.rotation.z, boost::test_tools::tolerance(1e-6F));
        BOOST_TEST(read->object.rotation.w == told->object.rotation.w, boost::test_tools::tolerance(1e-5F));
    }
    {
        ScopedVersion const version{Expansion::tbc};
        auto const elevator = read_create_object_block(from_hex(tbc_elevator));
        BOOST_TEST_REQUIRE(elevator.has_value());
        BOOST_TEST(elevator->look.flags == 0x28U);
        BOOST_TEST(elevator->object.time_ms == 222'445'551U);
    }
    ScopedVersion const version{Expansion::wotlk};
    auto const elevator = read_create_object_block(from_hex(wotlk_elevator));
    BOOST_TEST_REQUIRE(elevator.has_value());
    BOOST_TEST(elevator->object.time_ms == 802'728'922U);
    BOOST_TEST(elevator->object.progress == 20849U);
    auto const mailbox = read_create_object_block(from_hex(wotlk_mailbox));
    BOOST_TEST_REQUIRE(mailbox.has_value());
    BOOST_TEST((mailbox->object.path_rotation == Rotation{}));
}

BOOST_AUTO_TEST_CASE(the_values_of_every_version)
{
    PlacedObject object;
    object.guid = 0xF110'0000'0100'0002U;
    object.x = 1;
    object.y = 0; // a value of 0 is not told
    object.z = 0;
    object.orientation = 0.5F;
    object.offer = object_offer::usable | object_offer::sparkles;
    object.path_rotation = {0, 0, 0.6F, 0.8F};
    object.progress = 7;
    ObjectLook look{.entry = 1, .display = 2, .scale = 1, .flags = 4, .faction = 35, .level = 9, .type = 3,
                    .state = object_state::open, .artkit = 21};
    for (auto const expansion : testing::all_versions)
        BOOST_TEST_CONTEXT(to_string(expansion))
        {
            ScopedVersion const version{expansion};
            auto values = object_values(object, look);
            BOOST_TEST(std::ranges::is_sorted(values.all(), std::ranges::less{}, &IndexedValue::index));
            auto const get = [&](Field field, std::uint16_t offset = 0) -> std::uint32_t {
                auto const at = slot(field);
                if (!at)
                    return 0xDEAD;
                auto const all = values.all();
                auto const found = std::ranges::find(all, at->position + offset, &IndexedValue::index);
                return found == all.end() ? 0 : found->value;
            };
            BOOST_TEST(get(Field::OBJECT_FIELD_TYPE) == 0x21U);
            BOOST_TEST(get(Field::GAMEOBJECT_FACTION) == 35U);
            BOOST_TEST(get(Field::GAMEOBJECT_LEVEL) == 9U);
            if (expansion == Expansion::wotlk)
            {
                BOOST_TEST(get(Field::GAMEOBJECT_DYNAMIC) == 0xFFFF'0009U);
                BOOST_TEST(get(Field::GAMEOBJECT_BYTES_1) == 0xFF15'0300U);
                BOOST_TEST(get(Field::GAMEOBJECT_PARENTROTATION, 2) == 0x3F19'999AU);
                look.type = 11;
                values = object_values(object, look);
                BOOST_TEST(get(Field::GAMEOBJECT_DYNAMIC) == 0x0007'0009U);
                look.type = 35; // a trapdoor: a transport's block, and no progress
                values = object_values(object, look);
                BOOST_TEST(get(Field::GAMEOBJECT_DYNAMIC) == 0xFFFF'0009U);
                object.time_ms = 5;
                auto const trapdoor = read_create_object_block(block(object, look));
                BOOST_TEST_REQUIRE(trapdoor.has_value(), (trapdoor ? "" : trapdoor.error()));
                BOOST_TEST(trapdoor->object.time_ms == 5U);
                look.type = 3;
            }
            else
            {
                BOOST_TEST(get(Field::GAMEOBJECT_DYN_FLAGS) == 9U);
                BOOST_TEST(get(Field::GAMEOBJECT_STATE) == 0U); // open
                BOOST_TEST(get(Field::GAMEOBJECT_ARTKIT) == 21U);
                BOOST_TEST(get(Field::GAMEOBJECT_ANIMPROGRESS) == 100U);
                BOOST_TEST(get(Field::GAMEOBJECT_POS_X) == 0x3F80'0000U);
                BOOST_TEST(get(Field::GAMEOBJECT_POS_Z) == 0U);
                BOOST_TEST(get(Field::GAMEOBJECT_ROTATION, 3) == 0x3F80'0000U);
            }
        }
}

BOOST_AUTO_TEST_CASE(a_rotation_packed)
{
    constexpr float s = 0.70710678F;
    for (auto const& r : {Rotation{}, Rotation{0, 0, 1, 0}, Rotation{0, 0, -1, 0}, Rotation{1, 0, 0, 0},
                          Rotation{0, -1, 0, 0}, Rotation{0, 0, s, s}, Rotation{0, 0, -s, s},
                          Rotation{0.5F, -0.5F, 0.5F, 0.5F}, Rotation{0.1F, 0.2F, -0.3F, 0.9273618F}})
    {
        auto const back = unpack_rotation(pack_rotation(r));
        BOOST_TEST(std::abs(back.x * r.x + back.y * r.y + back.z * r.z + back.w * r.w) > 0.99999F);
        BOOST_TEST((pack_rotation(r) >> 63) == (r.x < 0 ? 1U : 0U));
        if (r.w != 0) // the same rotation
            BOOST_TEST(pack_rotation({-r.x, -r.y, -r.z, -r.w}) == pack_rotation(r));
    }
    BOOST_TEST(pack_rotation({}) == 0U);
    BOOST_TEST(pack_rotation({0, 0, s, s}) == 741'455U); // 0.70710678 x 2^20 = 741 455.2
}

BOOST_AUTO_TEST_CASE(a_block_that_is_not_an_objects_is_refused)
{
    {
        ScopedVersion const version{Expansion::tbc};
        auto const with = [](std::size_t at, std::uint8_t value) {
            auto bytes = from_hex(tbc_mailbox); // its GUID: 1 + 6 bytes after the kind
            bytes[at] = value;
            return read_create_object_block(bytes).has_value();
        };
        BOOST_TEST(with(0, 3));
        BOOST_TEST(!with(0, 0));    // values
        BOOST_TEST(!with(8, 3));    // a creature
        BOOST_TEST(!with(9, 0x5A)); // a transport's flags
        BOOST_TEST(!with(9, 0x50));
        BOOST_TEST(!with(26, 1));  // another GUID
        BOOST_TEST(!with(34, 2));  // a longer mask
        auto const size = from_hex(tbc_mailbox).size();
        BOOST_TEST(!with(size - 4, 99)); // an animation not over
        BOOST_TEST(!with(size - 8, 11)); // a transport's type
    }
    ScopedVersion const version{Expansion::wotlk};
    auto const with = [](std::size_t at, std::uint8_t value) {
        auto bytes = from_hex(wotlk_mailbox);
        bytes[at] = value;
        return read_create_object_block(bytes).has_value();
    };
    BOOST_TEST(with(0, 3));
    BOOST_TEST(!with(9, 0x50)); // a word of garbage more
    BOOST_TEST(!with(11, 1));   // it rides something
}

BOOST_AUTO_TEST_CASE(the_question_about_an_object)
{
    auto const bytes = write_object_query({31, 0xF110'0000'1F00'0001U});
    BOOST_TEST((bytes == Bytes{31, 0, 0, 0, 1, 0, 0, 0x1F, 0, 0, 0x10, 0xF1}));
    auto const read = read_object_query(bytes);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->entry == 31U);
    BOOST_TEST(read->guid == 0xF110'0000'1F00'0001U);
    BOOST_TEST(!read_object_query(std::span{bytes}.first(11)).has_value());
    auto longer = bytes;
    longer.push_back(0);
    BOOST_TEST(!read_object_query(longer).has_value());
    BOOST_TEST(!read_object_query({}).has_value());
}

BOOST_AUTO_TEST_CASE(the_answers_of_the_official_servers)
{
    // 24 fields, `first` ones given.
    auto const zeros = [](std::size_t words) { return std::string(8 * words, '0'); };
    auto const check = [](Expansion expansion, std::string const& text, ObjectAnswer const& answer) {
        BOOST_TEST_CONTEXT(to_string(expansion) << " " << answer.name)
        {
            ScopedVersion const version{expansion};
            auto const bytes = from_hex(text);
            auto const written = write_object_query_response(answer);
            BOOST_TEST_REQUIRE(written.has_value());
            BOOST_TEST(*written == bytes, boost::test_tools::per_element());
            auto const read = read_object_query_response(bytes);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            BOOST_TEST((*read == answer));
            for (std::size_t size = 0; size < bytes.size(); ++size)
                BOOST_TEST_REQUIRE(!read_object_query_response(std::span{bytes}.first(size)).has_value());
        }
    };
    std::string const vein = "c30600000300000036010000436f70706572205665696e00000000";
    ObjectAnswer copper;
    copper.entry = 1731;
    copper.type = 3;
    copper.display = 310;
    copper.name = "Copper Vein";
    copper.fields = {38, 1502, 0, 1, 2, 4};
    // 1.12.0, from a client's cache, which writes the first name in the place of the empty ones; no size yet.
    check(Expansion::classic, vein + "00" + "26000000de05000000000000010000000200000004000000" + zeros(18), copper);
    copper.size = 0.5F;
    check(Expansion::tbc,
          vein + "000000" + "26000000de05000000000000010000000200000004000000" + zeros(18) + "0000003f", copper);
    copper.fields = {38, 1502, 0, 1, 1, 1};
    check(Expansion::wotlk,
          vein + "000000" + "26000000de05000000000000010000000100000001000000" + zeros(18) + "0000003f" + zeros(6),
          copper);
    ObjectAnswer wardrobe;
    wardrobe.entry = 290;
    wardrobe.type = 3;
    wardrobe.display = 4;
    wardrobe.name = "Furlbrow's Wardrobe";
    wardrobe.fields = {93, 1687, 30};
    wardrobe.quest_items = {841};
    check(Expansion::wotlk,
          "2201000003000000040000004675726c62726f7727732057617264726f626500000000000000" "5d000000970600001e000000" +
              zeros(21) + "0000803f" "49030000" + zeros(5),
          wardrobe);
}

BOOST_AUTO_TEST_CASE(an_unknown_object_and_what_cannot_be_answered)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        ObjectAnswer unknown;
        unknown.entry = 0x7458;
        unknown.known = false;
        auto const bytes = write_object_query_response(unknown);
        BOOST_TEST_REQUIRE(bytes.has_value());
        BOOST_TEST((*bytes == Bytes{0x58, 0x74, 0, 0x80})); // as 2.4.1 answered
        auto const read = read_object_query_response(*bytes);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST((*read == unknown));
        unknown.entry = 0x8000'0001;
        BOOST_TEST(!write_object_query_response(unknown).has_value());
        ObjectAnswer cut;
        cut.entry = 1;
        cut.name = std::string{"a\0b", 3};
        BOOST_TEST(!write_object_query_response(cut).has_value());
    }
}

// The official servers' (3.2.0a, 3.2.2a: the layout of 3.3.5a): an iron gate opened, a button once it moves no more.
BOOST_AUTO_TEST_CASE(a_change_as_the_official_servers_told_it)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const change = [](std::uint64_t guid, std::uint32_t before_flags, std::uint8_t before, std::uint32_t flags,
                           std::uint8_t now) {
        PlacedObject object;
        object.guid = guid;
        ObjectLook was;
        was.flags = before_flags;
        was.state = before;
        auto is = was;
        is.flags = flags;
        is.state = now;
        Bytes out;
        write_object_change<Expansion::wotlk>(out, object, was, is);
        return out;
    };
    BOOST_TEST(change(0xF1'1002'ADFF'007E'58, 0x30, 1, 0x31, 0) ==
                   from_hex("0100000000fb587effad0210f1010002020031000000000000ff"),
               boost::test_tools::per_element());
    BOOST_TEST(change(0xF1'1002'F8B3'000D'26, 0x31, 0, 0x30, 0) ==
                   from_hex("0100000000fb260db3f80210f1010002000030000000"),
               boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(using_one_and_reading_it)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion const version{expansion};
        BOOST_TEST(read_object_use(from_hex("587e00ffad0210f1")).value() == 0xF110'02AD'FF00'7E58U);
        BOOST_TEST(!read_object_use(from_hex("587e00ffad0210")).has_value());
        BOOST_TEST(!read_object_use(from_hex("587e00ffad0210f100")).has_value());
        // 2.4.1's question.
        auto const query = read_page_query(from_hex("6b090000acab661401000040"));
        BOOST_TEST_REQUIRE(query.has_value());
        BOOST_TEST(query->page == 0x96BU);
        BOOST_TEST(query->read == 0x4000'0001'1466'ABACU);
        BOOST_TEST(read_page_query(from_hex("6b090000")).has_value() == (expansion == Expansion::classic));
        BOOST_TEST(!read_page_query(from_hex("6b090000acab6614010000")).has_value());
        BOOST_TEST(write_page(0xC63, "Ab", 0xC64) == from_hex("630c0000416200640c0000"),
                   boost::test_tools::per_element());
        BOOST_TEST(!read_page(from_hex("630c0000416200640c00")).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
