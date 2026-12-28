// SPDX-License-Identifier: MIT
// The movements: read bounded with their optional parts, refused when they lie, written back for the others; the orders and
// their acknowledgements; as the clients and the official servers wrote them.
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Movement.h"
#include "game/client/packets/Update.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;
using testing::same_bytes;

BOOST_AUTO_TEST_SUITE(movements)

BOOST_AUTO_TEST_CASE(a_movement_reads_back_with_its_optional_parts)
{
    ScopedVersion scope{Expansion::tbc};
    MovementInfo walk;
    walk.flags = move_flag::forward;
    walk.time = 1000;
    walk.x = -8949.95f;
    walk.y = -132.493f;
    walk.z = 83.5312f;
    walk.orientation = 1.5f;
    auto const body = write_movement(walk);
    BOOST_TEST(body.size() == 29u); // flags, flags2, time, position, fall time
    auto const back = read_movement(body);
    BOOST_TEST_REQUIRE(back.has_value(), (back ? std::string{} : back.error()));
    BOOST_TEST((*back == walk));

    // Swimming (a pitch), jumping (its four numbers), on a spline's elevation: each part where its flag says.
    MovementInfo all = walk;
    all.flags = move_flag::forward | move_flag::swimming | move_flag::falling | move_flag::spline_elevation;
    all.pitch = -0.25f;
    all.fall_time = 300;
    all.jump_vz = -7.955547f;
    all.jump_cos = 0.5f;
    all.jump_sin = 0.866f;
    all.jump_xy_speed = 7.0f;
    all.spline_elevation = 2.0f;
    auto const full = write_movement(all);
    BOOST_TEST(full.size() == 29u + 4u + 16u + 4u);
    auto const read = read_movement(full);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST((*read == all));

    // What the others are told: the mover's packed GUID, then the same movement.
    std::vector<std::uint8_t> told;
    BOOST_TEST(write_moved<Expansion::tbc>(told, 0x2A, all));
    auto const moved = read_moved(told);
    BOOST_TEST_REQUIRE(moved.has_value(), (moved ? std::string{} : moved.error()));
    BOOST_TEST(moved->guid == 0x2Au);
    BOOST_TEST((moved->movement == all));
}

// CMSG_MOVE_TIME_SKIPPED: a u64 GUID in 1.12.1 and 2.4.3, packed in 3.3.5a , then the ms; what
// the others are told: the packed GUID and the ms, in the three versions.
BOOST_AUTO_TEST_CASE(a_time_skipped_reads_back_in_every_version)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion scope{version};
        TimeSkipped const skipped{0x2A, 750};
        auto const body = write_time_skipped(skipped);
        BOOST_TEST(body.size() == (version == Expansion::wotlk ? 2u + 4u : 8u + 4u));
        auto const back = read_time_skipped(body);
        BOOST_TEST_REQUIRE(back.has_value(), (back ? std::string{} : back.error()));
        BOOST_TEST(back->guid == 0x2Au);
        BOOST_TEST(back->ms == 750u);
        BOOST_TEST(!read_time_skipped(std::span{body}.first(body.size() - 1)).has_value());
        auto longer = body;
        longer.push_back(0);
        BOOST_TEST(!read_time_skipped(longer).has_value());
        std::vector<std::uint8_t> told;
        write_time_skipped_told(told, skipped);
        BOOST_TEST(told.size() == 2u + 4u);
        auto const read = read_time_skipped_told(told);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->guid == 0x2Au);
        BOOST_TEST(read->ms == 750u);
    }
}

BOOST_AUTO_TEST_CASE(a_movement_that_lies_is_refused)
{
    ScopedVersion scope{Expansion::tbc};
    MovementInfo m;
    m.x = 10;
    m.y = 20;
    m.z = 30;
    auto const good = write_movement(m);
    BOOST_TEST(read_movement(good).has_value());
    auto refused = [](MovementInfo const& bad) { return !read_movement(write_movement(bad)).has_value(); };
    auto bad = m;
    bad.x = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(refused(bad));
    bad = m;
    bad.y = std::numeric_limits<float>::infinity();
    BOOST_TEST(refused(bad));
    bad = m;
    bad.z = 20000.0f; // beyond a map's edge
    BOOST_TEST(refused(bad));
    bad = m;
    bad.orientation = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(refused(bad));
    bad = m;
    bad.flags = move_flag::falling;
    bad.jump_vz = std::numeric_limits<float>::infinity();
    BOOST_TEST(refused(bad));
    bad = m;
    bad.flags = move_flag::spline_enabled; // never sent by a client
    BOOST_TEST(refused(bad));
    bad = m;
    bad.flags = 0x80000000u;
    BOOST_TEST(refused(bad));
    // What the others are told, bounded: the orientation, the pitch, the jump.
    bad = m;
    bad.orientation = 13.0f;
    BOOST_TEST(refused(bad));
    bad.orientation = -13.0f;
    BOOST_TEST(refused(bad));
    bad = m;
    bad.flags = move_flag::swimming;
    bad.pitch = 6.3f; // past a turn
    BOOST_TEST(refused(bad));
    bad.pitch = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(refused(bad));
    bad = m;
    bad.flags = move_flag::falling;
    bad.jump_cos = 1.0f;
    bad.jump_xy_speed = 3e38f;
    BOOST_TEST(refused(bad));
    bad.jump_xy_speed = 7.0f;
    bad.jump_vz = -1000.0f;
    BOOST_TEST(refused(bad));
    bad.jump_vz = -7.955547f;
    bad.jump_sin = 1.0f; // a direction of length √2
    BOOST_TEST(refused(bad));
    bad.jump_sin = 0.0f;
    BOOST_TEST(!refused(bad));
    // An orientation of 2π comes back as 0; flags2 keeps its known bit only.
    auto full_turn = m;
    full_turn.orientation = 6.2831853f;
    full_turn.flags2 = 0xFF;
    auto const turned = read_movement(write_movement(full_turn));
    BOOST_TEST_REQUIRE(turned.has_value());
    BOOST_TEST(turned->orientation >= 0.0f);
    BOOST_TEST(turned->orientation < 0.001f);
    BOOST_TEST(turned->flags2 == move_flag::flags2_known);
    // On a transport: its place there is read, and bounded as the other.
    auto transport = good;
    transport[1] = 0x02; // flags |= on_transport, its part not carried
    BOOST_TEST(!read_movement(transport).has_value());
    bad = m;
    bad.flags = move_flag::on_transport;
    bad.transport.guid = 7;
    bad.transport.z = std::numeric_limits<float>::infinity();
    BOOST_TEST(refused(bad));
    bad.transport.z = 1;
    bad.transport.orientation = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(refused(bad));
    bad.transport.orientation = 1;
    BOOST_TEST(!refused(bad));
    // Cut short anywhere, or a byte after it.
    for (std::size_t size = 0; size < good.size(); ++size)
        BOOST_TEST(!read_movement(std::span{good}.first(size)).has_value());
    auto longer = good;
    longer.push_back(0);
    BOOST_TEST(!read_movement(longer).has_value());
    // A jump announced but not carried.
    auto jump = good;
    jump[1] = 0x10; // flags |= falling
    BOOST_TEST(!read_movement(jump).has_value());
}

// 1.12.1, the capture of its build: what its client sent, and what it was told of the others.
BOOST_AUTO_TEST_CASE(the_movements_of_1_12_1_as_its_client_and_the_official_servers_wrote_them)
{
    ScopedVersion scope{Expansion::classic};
    auto const read = [](std::span<const std::uint8_t> body) { return read_movement(body); };
    auto const write = [](MovementInfo const& m) { return write_movement(m); };
    auto const jump = same_bytes(
        "012000000e768e00317bc2c5650ba743369abf43ab0f2b4000000000d893fec08a6264bfeb4fe73e0000e040", read, write);
    BOOST_TEST(jump.flags == (move_flag::forward | move_flag::falling)); // by 2.4.3's numbers
    BOOST_TEST(jump.jump_xy_speed == 7.0f);
    BOOST_TEST(jump.jump_cos == std::cos(jump.orientation), boost::test_tools::tolerance(0.001f));
    BOOST_TEST(jump.jump_sin == std::sin(jump.orientation), boost::test_tools::tolerance(0.001f));
    auto const falling = same_bytes(
        "01600000fd8f8e005fd9c3c5175dae433a82bd43d6693e40e8030000d893fec0f7767cbf5497293e0000e040", read, write);
    BOOST_TEST(falling.flags == (move_flag::forward | move_flag::falling | move_flag::falling_far));
    // A ghost walks on water.
    auto const ghost = same_bytes("00000010d8eb8f000bc4c5c508868e43a1e3bd4387894c4000000000", read, write);
    BOOST_TEST(ghost.flags == move_flag::water_walking);
    // Its acknowledgements of a root (a whole GUID) and of its end, while it falls.
    auto const root = read_move_order_ack(
        from_hex("a2415900000000000000000000100000bbc58f000bc4c5c508868e43a1e3bd4387894c404f030000"));
    BOOST_TEST_REQUIRE((root.has_value() && root->movement.has_value()));
    BOOST_TEST(root->movement->flags == move_flag::root);
    auto const unroot = from_hex("a2415900000000000100000000200000d8eb8f000bc4c5c508868e43a1e3bd4387894c400000000000000000"
                                 "679f7fbf1d4f5ebd00000000");
    auto const fell = read_move_order_ack(unroot);
    BOOST_TEST_REQUIRE((fell.has_value() && fell->movement.has_value()));
    BOOST_TEST(fell->movement->flags == move_flag::falling);
    BOOST_TEST(write_move_order_ack(*fell) == unroot, boost::test_tools::per_element());
    // What the server tells of another.
    auto const other = same_bytes(
        "070db65d0120000021f2bf4c1a98c3c5769594439ebbbf431dde824000000000d893fec09e5215bf72f04fbf0000e040", read_moved,
        [](Moved const& m) {
            std::vector<std::uint8_t> out;
            write_moved<Expansion::classic>(out, m.guid, m.movement);
            return out;
        });
    BOOST_TEST(other.guid == 0x5DB60DU);
    BOOST_TEST(other.movement.flags == (move_flag::forward | move_flag::falling));

    // Each flag at its own number (the held starts and stops too), and back.
    MovementInfo m;
    for (auto const& [ours, wire] : {std::pair{move_flag::levitating, 0x800U}, std::pair{move_flag::root, 0x1000U},
                                     std::pair{move_flag::falling_far, 0x4000U}, std::pair{0x4000U, 0x8000U},
                                     std::pair{0x80000U, 0x100000U}, std::pair{move_flag::can_fly, 0x800000U},
                                     std::pair{move_flag::flying, 0x1000000U}, std::pair{move_flag::hover, 0x40000000U}})
    {
        m.flags = ours;
        auto const body = write_movement(m);
        BOOST_TEST(body.size() == 28U); // no pitch in flight
        BOOST_TEST((std::uint32_t{body[0]} | std::uint32_t{body[1]} << 8 | std::uint32_t{body[2]} << 16 |
                    std::uint32_t{body[3]} << 24) == wire);
        BOOST_TEST(read_movement(body).value().flags == ours);
    }
    m.flags = move_flag::swimming;
    m.pitch = -0.5f;
    BOOST_TEST(write_movement(m).size() == 32U);
    BOOST_TEST((read_movement(write_movement(m)).value() == m));
    // Those no client sends: a spline, and the bits without a name.
    for (std::uint32_t const wire : {0x200U, 0x400000U, 0x8000000U, 0x80000000U})
    {
        auto body = from_hex("00000010d8eb8f000bc4c5c508868e43a1e3bd4387894c4000000000");
        for (std::size_t i = 0; i < 4; ++i)
            body[i] = static_cast<std::uint8_t>(wire >> (8 * i));
        BOOST_TEST(!read_movement(body).has_value());
    }
    // Aboard: a whole GUID, no time.
    MovementInfo aboard;
    aboard.flags = move_flag::on_transport | move_flag::forward;
    aboard.transport.guid = 0x1FC0000000000034;
    aboard.transport.x = -9.1f;
    aboard.transport.orientation = 1.5f;
    auto const body = write_movement(aboard);
    BOOST_TEST(body.size() == 28U + 24U);
    BOOST_TEST(body[3] == 0x02);
    BOOST_TEST((read_movement(body).value() == aboard));
}

BOOST_AUTO_TEST_CASE(the_movements_of_3_3_5a_as_its_client_wrote_them)
{
    ScopedVersion scope{Expansion::wotlk};
    auto const read = [](std::span<const std::uint8_t> body) {
        return read_client_movement(body);
    };
    auto const write = [](Moved const& m) { return write_movement(m.movement, m.guid); };
    // A jump (build 12340): whom it moves, first.
    auto const jump = same_bytes("8feb50600304011000000000a70ad800ab8f95c5549262c495f9f843d019c04000000000d893fec01b07763f"
                                 "d1828dbe0000e040",
                                 read, write);
    BOOST_TEST(jump.guid == 0x0400000003'6050EBULL);
    BOOST_TEST(jump.movement.flags == (move_flag::forward | move_flag::falling));
    // On a boat, standing, then jumping; in a vehicle's seat; the vehicle it drives, on a slope.
    auto const boat = same_bytes("8fa7bcfd02060102000000002f73fc24099a01c6b517b1444c1ff9406caac63fc128c01fc853b240a370fe405"
                                 "8fdfa409c94964024070100ff39000000",
                                 read, write);
    BOOST_TEST((boat.movement.transport.guid >> 48) == 0x1FC0U);
    BOOST_TEST(boat.movement.transport.seat == TransportPlace::no_seat);
    BOOST_TEST(boat.movement.transport.time == 0x10724U);
    BOOST_TEST(boat.movement.fall_time == 0x39U);
    auto const leap = same_bytes("8fe59e48030501120000000005299f028c3aa2442b788fc5cfcd5142486cae40c119c01fcee6d3c0596701c1c2"
                                 "dd97c1013a033f16720100ffec000000000000003dae683f6980d53e0000e040",
                                 read, write);
    BOOST_TEST(leap.movement.flags == (move_flag::forward | move_flag::on_transport | move_flag::falling));
    auto const seat = same_bytes("8f5e78cb0206000a0000000080f202020728b545b35d064433a12b440a65e63f8fac4c0403060000000000000"
                                 "000000000000000000004000000017e000000",
                                 read, write);
    BOOST_TEST(seat.movement.transport.seat == 1);
    // A pitch: in flight, in water, and for a unit that may always pitch.
    BOOST_TEST(same_bytes("df962451177f50f501000003000075f76528223e77455c33d645f3b30344b977c640d79906bf00000000", read,
                          write)
                   .movement.pitch < 0);
    same_bytes("8fbbb05e02020500200000006f0525006aecaa4517c694457c7d48c3a505b64000000080c4030000", read, write);
    auto const always =
        same_bytes("df64d5161c7650f5000800002300d2ce0a5ced80c3456e7cba42e881cd43c19a463fc7b8b23e00000000", read, write);
    BOOST_TEST((always.movement.flags2 & move_flag::flags2_always_pitch) != 0);
    BOOST_TEST(always.movement.pitch > 0);

    // Its client goes below 0: brought into the turn, not refused.
    auto const turned = read_movement(
        from_hex("0101" "011000000000132be1007c82e1c50ce935c593b3d040d40bbbbe0000000000000000231b6f3fcde9b6be00002040"));
    BOOST_TEST_REQUIRE(turned.has_value(), (turned ? std::string{} : turned.error()));
    BOOST_TEST(turned->orientation == 6.2831853f - 0.3653246f, boost::test_tools::tolerance(0.0001f));
    // The next time of an interpolated movement.
    auto next = boat;
    next.movement.flags2 = move_flag::flags2_interpolated;
    next.movement.transport.next_time = 77;
    auto const body = write(next);
    BOOST_TEST(body.size() == write(boat).size() + 4U);
    BOOST_TEST((read(body).value().movement == boat.movement)); // read, and not kept
    // An acknowledgement: one GUID, packed.
    auto const ack = write_move_order_ack({0x2A, 3, jump.movement});
    BOOST_TEST(ack.size() == 2U + 4U + 46U);
    BOOST_TEST((read_move_order_ack(ack).value().movement == jump.movement));
}

// The root's order and its acknowledgement (MoveOrders.h): the order the same in the three versions, the
// acknowledgement's GUID packed in 3.3.5a; a real acknowledgement (2.4.1) read.
BOOST_AUTO_TEST_CASE(a_root_order_and_its_acknowledgement_in_each_version)
{
    std::vector<std::uint8_t> const order{0x07, 0x13, 0x08, 0x2e, 0x21, 0, 0, 0};
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        testing::ScopedVersion const version{expansion};
        BOOST_TEST(write_move_order({0x2e0813, 0x21}) == order, boost::test_tools::per_element());
        auto const read = read_move_order(order);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->guid == 0x2e0813U);
        BOOST_TEST(read->counter == 0x21U);
        BOOST_TEST(write_move_order_ack({0x2e0813, 0x21, std::nullopt}).size() ==
                   (expansion == Expansion::wotlk ? 8U : 12U));
        auto const ack = read_move_order_ack(write_move_order_ack({0x2e0813, 0x21, std::nullopt}));
        BOOST_TEST_REQUIRE(ack.has_value());
        BOOST_TEST(ack->guid == 0x2e0813U);
        BOOST_TEST(ack->counter == 0x21U);
        BOOST_TEST(!ack->movement.has_value());
        BOOST_TEST(!read_move_order_ack(std::vector<std::uint8_t>{0x07, 0x13}).has_value());
        BOOST_TEST((write_stand_state_update(1) == std::vector<std::uint8_t>{1}));
    }
    testing::ScopedVersion const version{Expansion::tbc};
    std::vector<std::uint8_t> const real{0x13, 0x08, 0x2e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                         0x00, 0x08, 0x00, 0x00, 0x00, 0x3d, 0x31, 0x3f, 0x03, 0xce, 0xfc, 0x0e,
                                         0x45, 0xbc, 0x49, 0xa6, 0xc5, 0xf7, 0xba, 0xb4, 0x42, 0x3f, 0x7f, 0x9b,
                                         0x40, 0x00, 0x00, 0x00, 0x00};
    auto const ack = read_move_order_ack(real);
    BOOST_TEST_REQUIRE(ack.has_value());
    BOOST_TEST_REQUIRE(ack->movement.has_value());
    BOOST_TEST(ack->movement->flags == move_flag::root);
    BOOST_TEST(write_move_order_ack(*ack) == real, boost::test_tools::per_element());
}

// A place given at once: a bench of 3.2.2a (the layout of 3.3.5a) and another's answer, 2.4.1's and its own.
BOOST_AUTO_TEST_CASE(teleports_as_the_official_servers_sent_them)
{
    auto const check = [](Expansion expansion, std::string_view order, std::string_view ack, std::uint64_t guid,
                          std::uint32_t counter, std::uint32_t answered, std::uint32_t time) {
        testing::ScopedVersion const version{expansion};
        auto const read = read_teleport(from_hex(order));
        BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
        BOOST_TEST(read->order.guid == guid);
        BOOST_TEST(read->order.counter == counter);
        BOOST_TEST(read->to.flags == 0U);
        BOOST_TEST(write_teleport(read->order, read->to) == from_hex(order), boost::test_tools::per_element());
        auto const answer = read_teleport_ack(from_hex(ack));
        BOOST_TEST_REQUIRE(answer.has_value());
        BOOST_TEST(answer->guid == guid);
        BOOST_TEST(answer->counter == answered);
        BOOST_TEST(write_teleport_ack(*answer, time) == from_hex(ack), boost::test_tools::per_element());
        BOOST_TEST(!read_teleport_ack(from_hex(ack.substr(2))).has_value());
        BOOST_TEST(!read_teleport(from_hex(order.substr(0, order.size() - 2))).has_value());
    };
    check(Expansion::wotlk,
          "cf863c34018006130000000000000000005b537417ced1fac5e87ea2c5bc4e9e40e417f93f35010000",
          "cf863c34018006a80000006d3d2302", 0x0680'0000'0134'3C86, 0x13, 0xA8, 0x0223'3D6D);
    check(Expansion::tbc, "0713082e4c000000000000000054b3622c98cadfc5ce1d70c573e50a41389f2f40ce010000",
          "13082e00000000004c0000005d3ff402", 0x2E'0813, 0x4C, 0x4C, 0x02F4'3F5D);
}

// The keys that tilt a swimmer or a flyer stop at ±π/2 in 1.12.1, at nothing after: brought to the same angle within
// half a turn.
BOOST_AUTO_TEST_CASE(a_swimmer_tilts_past_the_vertical)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const tbc = version != Expansion::classic;
            MovementInfo m;
            m.flags = move_flag::swimming;
            auto const pitch_read = [&](float pitch) -> std::optional<float> {
                m.pitch = pitch;
                auto const read = read_movement(write_movement(m));
                return read ? std::optional{read->pitch} : std::nullopt;
            };
            BOOST_TEST(pitch_read(1.5707964f).value() == 1.5707964f);
            BOOST_TEST(pitch_read(-1.5707964f).value() == -1.5707964f);
            for (float const pitch : {2.0f, -3.0f, 4.0f, -4.0f, 6.28f, -6.28f})
            {
                auto const read = pitch_read(pitch);
                BOOST_TEST(read.has_value() == tbc, pitch);
                if (!read)
                    continue;
                BOOST_TEST(std::fabs(*read) <= 3.1415928f);
                BOOST_TEST(std::sin(*read) == std::sin(pitch), boost::test_tools::tolerance(0.001f));
                BOOST_TEST(std::cos(*read) == std::cos(pitch), boost::test_tools::tolerance(0.001f));
            }
            BOOST_TEST(!pitch_read(6.3f).has_value());
            BOOST_TEST(!pitch_read(-6.3f).has_value());
        }
}

// A server may place a player facing -2.5: its client says so in all it sends until it turns. Refused, nobody would see it move.
BOOST_AUTO_TEST_CASE(an_orientation_is_brought_into_the_turn_in_every_version)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            for (float const orientation : {-2.5f, -0.5f, -1e-9f, 0.0f, 3.0f, 6.28f, 7.0f, 12.0f, -12.0f})
            {
                MovementInfo m;
                m.flags = move_flag::on_transport;
                m.orientation = orientation;
                m.transport.guid = 5;
                m.transport.orientation = orientation;
                auto const read = read_movement(write_movement(m));
                BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
                for (float const told : {read->orientation, read->transport.orientation})
                {
                    BOOST_TEST((told >= 0.0f && told < 6.2831853f), told);
                    BOOST_TEST(std::fabs(std::sin(told) - std::sin(orientation)) < 0.001f);
                    BOOST_TEST(std::fabs(std::cos(told) - std::cos(orientation)) < 0.001f);
                }
            }
        }
}

// What a 3.3.5a client says for itself: on a path of the server's, and its interpolations. Read, and not told to the others.
BOOST_AUTO_TEST_CASE(what_a_client_says_for_itself_is_not_kept)
{
    ScopedVersion const scope{Expansion::wotlk};
    MovementInfo m;
    m.flags = move_flag::swimming | move_flag::spline_enabled;
    m.flags2 = 0x1C00 | 0x0040;
    m.pitch = 0.5f;
    m.fall_time = 9;
    auto const read = read_movement(write_movement(m, 42));
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST(read->flags == move_flag::swimming);
    BOOST_TEST(read->flags2 == 0x0040);
    BOOST_TEST(read->pitch == 0.5f);
    BOOST_TEST(read->fall_time == 9U);
    std::vector<std::uint8_t> told;
    write_moved<Expansion::wotlk>(told, 42, *read);
    BOOST_TEST(told.size() == 2U + 4U + 2U + 4U + 16U + 4U + 4U);
}

// A refusal to sit or to stand up is always an answer.
BOOST_AUTO_TEST_CASE(a_stand_state_refused_is_answered)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            auto const refusal = stand_state_refused(3);
            bool const classic = version == Expansion::classic;
            BOOST_TEST(wire(refusal.opcode).value() == (classic ? 0x261U : 0x29DU));
            BOOST_TEST(refusal.body == (classic ? std::vector<std::uint8_t>{} : std::vector<std::uint8_t>{3}),
                       boost::test_tools::per_element());
        }
}

BOOST_AUTO_TEST_SUITE_END()
