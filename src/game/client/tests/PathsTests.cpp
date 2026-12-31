// SPDX-License-Identifier: MIT
// The paths the server moves a unit along, in every version, byte for byte as the official servers sent them (1.12.1, 2.3.3, 3.3.5a; a player on a taxi
// in the block that creates it: 1.10, 2.3.2, 3.3.5a). GUIDs of players replaced: 42 and 43.
#include "game/client/packets/Paths.h"
#include "game/client/packets/Update.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"
#include "game/movement/Curve.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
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

constexpr std::string_view classic_straight =
    "f38269550301f05af2c2c51dc6a8436ba0bf43f41f571a00000000007302000001000000dbfcc2c5cd2ea9436b80bf43";
constexpr std::string_view classic_points =
    "f34419550301f055dec0c5546dbe43ee3cc7439247571a0000000000df110000030000006c05c1c5404db9435f7ac743f0ef7e00f64f7f00";
constexpr std::string_view classic_target =
    "f7175965c10201f0d820c4c5b0068a43e8a4bf43af25571a032a000000000000000001000018160000020000002e71c3c558f3964351c3bf4330c881"
    "ff";
constexpr std::string_view classic_angle =
    "f7c7a465c30201f069c5c5c51afd8f433510be431834591a040ed215400001000005110000030000002b78c5c5f9939f430659bd431530c2fe058880"
    "ff";
constexpr std::string_view classic_stop =
    "f7175965c10201f0eadbc3c563188f436ccabf430131571a01";
constexpr std::string_view tbc_aboard =
    "c7f71b2409f0c34851c01ff918c441173b07418ea18a41a25bc20900000100009902000003000000b5969341dca4304120779741f70f80ff08f03fff";
constexpr std::string_view tbc_aboard_angle =
    "c7f71b2409f0c34851c01f5274c841fe72c94059f98041d12cc209042ea4bc3f0001000000000000010000005274c841fe72c94059f98041";
constexpr std::string_view tbc_aboard_stop =
    "fbc944ded65e40f1c7b6b002c01f6fac22c0445ce6c03929c340ac4e880401";
constexpr std::string_view wotlk_walk =
    "d11b5e30f100184b3b43561b92444034993e3d3400000000000000350b000003000000094b3d430def924488260340feeffffffcaf3fff";
constexpr std::string_view wotlk_run =
    "012a00e03d0f4565a7ab44d86f9544880e000000001000000202000002000000996c0f45a4fcab44f08d9544fe1fc0ff";
constexpr std::string_view wotlk_target =
    "012a007e31b645c4d82444c37818445e740501032a00000000000000001000002202000002000000c502b645c7582844b3d81844f5bf4000";
constexpr std::string_view wotlk_angle =
    "d9513e5d30f100f98f9044a18d61c564af2043b5a5d100047767e93f0010000016020000020000004d199144ecbc61c5707d1f43fe07c0ff";
constexpr std::string_view wotlk_stop =
    "012a00985c0f45f16cab44f87d95449c0e000001";
constexpr std::string_view wotlk_leaves =
    "012a40cc048e44a543e641fd408a42e207000000001000000000000001000000cc048e44a543e641fd408a42";
constexpr std::string_view wotlk_flies =
    "d9e86c5e30f1005ece8844e6979cc5f312264171fc1e050000300000502a000003000000d5507c44cb9e9dc58fc23542a5ee8244d5e79dc5ba7d8742"
    "0d43854420489dc529e5a142";
constexpr std::string_view wotlk_jumps =
    "012a002c4e9944747e9d420e6f4c42fd1700000000580000220400002e549a41000000000100000032149844eecb964282d45442";
constexpr std::string_view wotlk_stance =
    "dbb4d16b6c50f100adb169442c5b84447d06b843041e1200000030200000000000002d07000001000000212d6c441b358444d2fbb343";
constexpr std::string_view wotlk_round =
    "dfe2fc39016730f1003d0a5945a46438c58b6c4a434cf9010700003018003f51000004000000b63f5645ce7637c5acb55743630654458ee334c5acb5"
    "5743049158454a6134c5acb55743341f5945ab9937c5acb55743";
constexpr std::string_view wotlk_aboard =
    "db898e3d7c30f1c11dc01fff0000aceb40003865c0785b7d41a77dc200000000000022080000030000000020364000bc7cc06d7d5b41faffbffe05f8"
    "bf00";
constexpr std::string_view wotlk_taxi =
    "012a0013396fc5f3268dc50ad62841cacee80500003000007dc101000d000000b7216fc5ed2b8dc538883641e4de70c5cf6b8ec5410ba741320172c5"
    "171990c5ae27f04144746fc5bd8592c524a24742ce4866c5b0ee92c5826d8542b20c5cc57ec78fc5d5428242477a3cc54b7e86c5e7b5f141325f21c5"
    "ffdc80c5e7b5f1412d490bc50e0774c5e7b5f141c1ccaac4f90b7bc5e7b5f141ee5b7ac4ab9d74c5e7b5f141633161c4659d6fc5e7b5f141a9c75fc4"
    "0eda6bc57ddd5741";
constexpr std::string_view wotlk_taxi_end =
    "012a00a9c75fc40eda6bc585dd57411446e90500001000000000000001000000a9c75fc40eda6bc585dd5741";
constexpr std::string_view wotlk_taxi_outland =
    "012a00855ae5c47189a54542da46c1b847a8040000300000ac4701000f00000024abe5c495b6a545810d37c1ee99e3c430e9a54552a9d1c004badfc4"
    "53e6a545e09f62bf8e2ad3c4b564a5457407844125a6bbc4b70ba3452e2073429490a2c4800ba3452410ad42f2c785c4397ea745e0818c427df55ac4"
    "e702af45539e974235bfe9c3322fb345539e97426ba505c3d568b94575e5bf428e1f7342e7febe45c4f2094372d9f742a22ec145712b1643676e5543"
    "6d22c045ad791c43922864430235be453d9d1a43c0855843a87dbd4520561643";
// The blocks, up to their values.
constexpr std::string_view classic_block =
    "02012b047001004000f0fa72450b1a0bc61b51e643c3b9ef4260237040b2030000000020400000f04100009040721c974000002040db0f4940000300"
    "00250b00001a300100fb2f05011f000000361a0ac6663cf5434939db4240160ac64b2af5434939db42a24e0ac6a046f9431583de4211570ac6ee48f8"
    "43b207df42a2950ac6ae2ff343a4dde842e6a70bc60ed9df438733f4422c060dc630dcfa438733f44294570ec6f9c5ec433efd1443d27d10c66d92be"
    "4383241843fdc211c61dead8437e9d0243309012c62b44d84394149c4285ad13c69542c14300b7634283d214c6ae08b84364b85542880416c620c5cb"
    "43afe75142a95817c684e6ea431ed922427d1a18c67d0a0a44e64a1d420f3b18c68e561b440ab31742a2fb18c647432044997f3142f8de19c645321e"
    "4444983042d0571bc6aeb41e4409513142d2411cc62ded2c44b8ff184294ca1cc693df44448261fa41c2191dc67c3c5a44e4ba2a42706d1ec68bed68"
    "4445be3b42733c20c65e917644da451e42561a21c64fce8544bf674f4201f121c6bd0c8b4412432d429de623c63d8f894452d06d42477125c6217c86"
    "44c51a3c42431426c642ee81443dd11742431426c642ee81443dd11742431426c642ee81443dd117428cd43f64";
constexpr std::string_view tbc_block =
    "02012b047001000009007c67ec9dc6ff1bc5765b8745a5f04e432a63804000000000000020400000e04000009040721c9740000020400000e0400000"
    "9040db0f494000030000ba040000019a0000120b7c180600000021271bc5dbd9874502cd4d4369321bc52fd4874502cd4d43283c33c52dbd73450bbb"
    "724385e345c5dd2265458d80a3438b5652c5542464453c8b8f438b5652c5542464453c8b8f438b5652c5542464453c8b8f4308000000";
constexpr std::string_view wotlk_block =
    "02012b046000010000080000ba83b4141ddb5a45aa5db7434d126042b931e93e61030000000020400000e04000009040721c9740000020400000e040"
    "00009040db0f4940db0f494000300000994600002e480000f63426000000803f0000803f0000000000000000090000002a385f4589758c436d8bab43"
    "75425f4587d78c436d8bab4307326045498e8b433811ac43a03862457d955243d5deae43ce995f458e04c0423d148a43b1e15445e4d4e54266612943"
    "184e50454b888443db42c8429a805b45651aba4349a256429a805b45651aba4349a25642019a805b45651aba4349a25642";

struct Official
{
    Expansion expansion;
    std::string_view name;
    std::string_view bytes;
    bool aboard = false;
};
constexpr std::array moves{
    Official{Expansion::classic, "straight", classic_straight}, Official{Expansion::classic, "points", classic_points},
    Official{Expansion::classic, "target", classic_target}, Official{Expansion::classic, "angle", classic_angle}, Official{Expansion::classic, "stop", classic_stop},
    Official{Expansion::tbc, "aboard", tbc_aboard, true}, Official{Expansion::tbc, "aboard, angle", tbc_aboard_angle, true},
    Official{Expansion::tbc, "aboard, stop", tbc_aboard_stop, true}, Official{Expansion::wotlk, "walk", wotlk_walk}, Official{Expansion::wotlk, "run", wotlk_run},
    Official{Expansion::wotlk, "target", wotlk_target}, Official{Expansion::wotlk, "angle", wotlk_angle}, Official{Expansion::wotlk, "stop", wotlk_stop},
    Official{Expansion::wotlk, "leaves a vehicle", wotlk_leaves}, Official{Expansion::wotlk, "flies", wotlk_flies}, Official{Expansion::wotlk, "jumps", wotlk_jumps},
    Official{Expansion::wotlk, "stance", wotlk_stance}, Official{Expansion::wotlk, "round", wotlk_round}, Official{Expansion::wotlk, "aboard", wotlk_aboard, true},
    Official{Expansion::wotlk, "taxi", wotlk_taxi}, Official{Expansion::wotlk, "taxi of Outland", wotlk_taxi_outland}, Official{Expansion::wotlk, "end of a taxi", wotlk_taxi_end}};

UnitMove read(Expansion expansion, std::string_view bytes, bool aboard = false)
{
    ScopedVersion const version{expansion};
    auto move = read_unit_move(from_hex(bytes), aboard);
    BOOST_TEST_REQUIRE(move.has_value(), (move ? "" : move.error()));
    return *move;
}

double length_of(UnitMove const& move)
{
    double length = 0;
    auto at = move.from;
    for (auto const& point : move.points)
        length += cm::movement::distance(std::exchange(at, point), point);
    return length;
}

bool near(PathPoint const& a, PathPoint const& b)
{
    return cm::movement::distance(a, b) < 0.01;
}

UnitMove official(char const* hex)
{
    auto const body = from_hex(hex);
    auto const read = read_unit_move(body);
    BOOST_TEST_REQUIRE(read.has_value(), read.error());
    BOOST_TEST(write_unit_move(*read) == body, boost::test_tools::per_element());
    for (std::size_t i = 0; i < body.size(); ++i)
        BOOST_TEST(!read_unit_move(std::span{body}.first(i)).has_value());
    return *read;
}

} // namespace

BOOST_AUTO_TEST_SUITE(paths)

BOOST_AUTO_TEST_CASE(in_1_12_1)
{
    ScopedVersion const version{Expansion::classic};
    auto const three = official("a7e0870140f02e28cf4410f8d544aee41343c77056000000010000b705000003000000588bce442115d544ae641543f487bf00feefbfff");
    BOOST_TEST(three.points.size() == 3U);
    BOOST_TEST(three.ms == 1463U);
    BOOST_TEST(std::abs(three.points.at(0).x - 1655.354F) < 0.01F);
    BOOST_TEST(std::abs(three.points.at(1).y - 1705.410F) < 0.01F);
    BOOST_TEST(std::abs(three.points.at(2).z - 149.393F) < 0.01F);
    auto const turns = official("a3d32810f0e589c2c5a02fa04357a2bf43096804010495c3cf3f000100000000000001000000e589c2c5a02fa04357a2bf43");
    BOOST_TEST(turns.turned.has_value());
    BOOST_TEST((turns.points == std::vector<PathPoint>{turns.from}));
}

BOOST_AUTO_TEST_CASE(in_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const four = official("fb77f99f8f6f40f10005010bc6b0821e449b0bc742e1a2660b00001000005707000004000000dbb30ac60bf52044ac74c0420f3800fe092000fef9e73ffe");
    BOOST_TEST(four.points.size() == 4U);
    BOOST_TEST(std::abs(four.points.at(0).x + 8890.359F) < 0.01F);
    BOOST_TEST(std::abs(four.points.at(2).y - 639.935F) < 0.01F);
    BOOST_TEST(std::abs(four.points.at(1).z - 99.875F) < 0.01F);
    BOOST_TEST(official("dbdd5fe00c30f1002fe202458a9f92c5717a24420dd7550901").points.empty()); // it stops
    BOOST_TEST(official("db145c5e7a30f1004712cd45be97e14494681d44f6b2f90404ff99cebf0010000000000000010000004712cd45be97e14494681d44").turned.has_value());
}

BOOST_AUTO_TEST_CASE(in_each_version)
{
    UnitMove const move{.guid = 7, .from = {.x = 100, .y = -50, .z = 10}, .id = 9, .points = {{.x = 95.25F, .y = -60, .z = 12.5F}, {.x = 80, .y = -70, .z = 8}}, .ms = 4000, .turned = {}};
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        auto const body = write_unit_move(move);
        BOOST_TEST((read_unit_move(body).value() == move));
        BOOST_TEST(body.size() == (expansion == Expansion::wotlk ? 48U : 47U));
        BOOST_TEST((write_client_control(7, false) == std::vector<std::uint8_t>{1, 7, 0}));
        BOOST_TEST((write_client_control(7, true) == std::vector<std::uint8_t>{1, 7, 1}));
    }
}

BOOST_AUTO_TEST_CASE(the_official_moves_are_written_the_same)
{
    for (auto const& [expansion, name, bytes, aboard] : moves)
        BOOST_TEST_CONTEXT(to_string(expansion) << " " << name)
        {
            ScopedVersion const version{expansion};
            auto const move = testing::same_bytes(bytes, [&](auto body) { return read_unit_move(body, aboard); }, write_unit_move);
            BOOST_TEST((opcode_of(move) == Opcode::SMSG_MONSTER_MOVE_TRANSPORT) == aboard);
        }
}

BOOST_AUTO_TEST_CASE(what_the_official_moves_say)
{
    // The speed tells whether the points are read from the right place: 2.5 yards a second at a walk, in a line that is nearly straight.
    for (auto const& [expansion, bytes, aboard] : {std::tuple{Expansion::classic, classic_points, false}, std::tuple{Expansion::wotlk, wotlk_walk, false}})
    {
        auto const walk = read(expansion, bytes, aboard);
        BOOST_TEST(walk.points.size() == 3U);
        BOOST_TEST(walk.walks);
        BOOST_TEST(length_of(walk) / walk.ms * 1000 == 2.5, boost::test_tools::tolerance(0.03));
        BOOST_TEST(length_of(walk) < 1.03 * cm::movement::distance(walk.from, walk.points.back()));
    }
    auto const target = read(Expansion::classic, classic_target);
    BOOST_TEST(target.faces.has_value());
    BOOST_TEST(target.faces.value() == 42U);
    BOOST_TEST(!target.walks);
    auto const aboard = read(Expansion::tbc, tbc_aboard, true);
    BOOST_TEST(aboard.transport == 0x1FC0'0000'0000'5148U);
    BOOST_TEST(length_of(aboard) < 1.2 * cm::movement::distance(aboard.from, aboard.points.back()));
    BOOST_TEST(read(Expansion::tbc, tbc_aboard_stop, true).points.empty());
    BOOST_TEST(read(Expansion::wotlk, wotlk_leaves).leaves_vehicle);
    BOOST_TEST(int{read(Expansion::wotlk, wotlk_aboard, true).seat} == int{TransportPlace::no_seat});
    auto const jump = read(Expansion::wotlk, wotlk_jumps);
    BOOST_TEST_REQUIRE(jump.jump.has_value());
    BOOST_TEST(jump.jump->fall == 19.29F, boost::test_tools::tolerance(0.001F));
    BOOST_TEST(jump.keeps_facing);
    BOOST_TEST_REQUIRE(read(Expansion::wotlk, wotlk_stance).stance.has_value());

    // A taxi, 30 yards a second; then it stands where it was.
    for (auto const bytes : {wotlk_taxi, wotlk_taxi_outland})
    {
        auto const flight = read(Expansion::wotlk, bytes);
        BOOST_TEST((flight.flying && !flight.walks && !flight.cyclic));
        BOOST_TEST(length_of(flight) / flight.ms * 1000 == 30, boost::test_tools::tolerance(0.001));
        BOOST_TEST(cm::movement::passing_times(flight.from, flight.points, 30).back() == flight.ms); // to the millisecond
    }
    BOOST_TEST(read(Expansion::wotlk, wotlk_taxi).points.size() == 13U);
    BOOST_TEST(read(Expansion::wotlk, wotlk_taxi_outland).points.size() == 15U);
    BOOST_TEST(read(Expansion::wotlk, wotlk_taxi_outland).ms == 83884U);
    auto const end = read(Expansion::wotlk, wotlk_taxi_end);
    BOOST_TEST((end.ms == 0U && end.points.size() == 1U && end.points.front() == end.from && !end.walks && !end.flying));
}

// Every option, written then read, in every version: what a version does not have is not told.
BOOST_AUTO_TEST_CASE(a_move_of_every_kind_is_read_back)
{
    UnitMove plain;
    plain.guid = 0xF130'0001'0200'0304U;
    plain.from = {100, -200, 30};
    plain.id = 77;
    plain.ms = 1234;
    plain.falling = plain.cyclic = true;
    plain.points = {{110, -190, 31}, {120.25F, -180.5F, 29.75F}, {130, -170, 28}};
    for (auto const expansion : testing::all_versions)
        for (int const facing : {0, 1, 2, 3})
            for (bool const flying : {false, true})
                BOOST_TEST_CONTEXT(to_string(expansion) << " " << facing << flying)
                {
                    ScopedVersion const version{expansion};
                    auto expected = plain;
                    expected.flying = flying;
                    expected.walks = flying;
                    if (facing == 1)
                        expected.turned = 1.5F;
                    if (facing == 2)
                        expected.faces = 0xF130'0001'0200'0305U;
                    if (facing == 3)
                        expected.looks_at = PathPoint{7, 8, 9};
                    auto move = expected;
                    move.jump = PathJump{.fall = 19, .start_ms = 5};
                    move.stance = PathStance{.which = 2, .start_ms = 6};
                    move.keeps_facing = true;
                    if (expansion == Expansion::wotlk)
                        expected = move;
                    auto const back = read_unit_move(write_unit_move(move));
                    BOOST_TEST_REQUIRE(back.has_value(), (back ? "" : back.error()));
                    BOOST_TEST((*back == expected));
                }
}

BOOST_AUTO_TEST_CASE(a_point_too_far_to_be_said_is_left_out)
{
    for (auto const expansion : testing::all_versions)
        BOOST_TEST_CONTEXT(to_string(expansion))
        {
            ScopedVersion const version{expansion};
            UnitMove move;
            move.guid = 5;
            // Between its two ends at the same place, a point 255.75 yards before: the farthest that is said.
            move.points = {{-255.75F, 0, 0}, {}};
            BOOST_TEST((read_unit_move(write_unit_move(move)).value() == move));
            for (auto const& far : {PathPoint{-256, 0, 0}, PathPoint{0, 300, 0}, PathPoint{0, 0, -128}, PathPoint{0, 0, 129}, PathPoint{std::numeric_limits<float>::quiet_NaN(), 0, 0}})
            {
                move.points.front() = far;
                move.flying = false;
                BOOST_TEST((read_unit_move(write_unit_move(move)).value().points == std::vector<PathPoint>{{}}));
                move.flying = true; // said whole
                BOOST_TEST(read_unit_move(write_unit_move(move)).value().points.size() == 2U);
            }
            move.points.assign(max_path_points + 1, {});
            BOOST_TEST(!read_unit_move(write_unit_move(move)).has_value());
        }
}

// Who comes into sight on a path: another player on a taxi, as the official servers wrote its block.
BOOST_AUTO_TEST_CASE(a_player_on_a_taxi_is_created_as_the_official_servers_did)
{
    auto const check = []<Expansion E>(std::string_view hex, std::size_t points) {
        BOOST_TEST_CONTEXT(to_string(E))
        {
            ScopedVersion const version{E};
            auto const block = from_hex(hex);
            Bytes update;
            write_update_head<E>(update, 1);
            update.insert(update.end(), block.begin(), block.end());
            write_values(update, std::vector<IndexedValue>{{0, 43}});
            auto const back = read_update_blocks(update);
            BOOST_TEST_REQUIRE(back.has_value(), (back ? "" : back.error()));
            auto const& seen = back->created.at(0);
            BOOST_TEST_REQUIRE(seen.moves);
            BOOST_TEST(seen.guid == 43U);
            BOOST_TEST((seen.path.flying && seen.path.running));
            BOOST_TEST(seen.path.points.size() == points);
            Bytes again;
            auto still = seen.motion; // who is on a path goes forward, whether its movement says it or not
            BOOST_TEST((still.flags & move_flag::forward) != 0U);
            still.flags &= ~move_flag::forward;
            BOOST_TEST(write_create_player_block<E>(again, 43, still, seen.movement.speeds, &seen.path));
            BOOST_TEST_REQUIRE(again.size() == block.size());
            again.resize(block.size() - (E < Expansion::wotlk ? 4 : 0)); // the last word is not used, and is another there
            BOOST_TEST((again == Bytes(block.begin(), block.begin() + static_cast<std::ptrdiff_t>(again.size()))));
            for (std::size_t size = 0; size < update.size(); ++size)
                BOOST_TEST_REQUIRE(!read_update_blocks(std::span{update}.first(size)).has_value());

            // The same path, made from the move those who saw it leave were told.
            auto const& all = seen.path.points;
            UnitMove move;
            move.id = seen.path.id;
            move.from = all.at(1);
            move.points.assign(all.begin() + 2, all.end() - 1);
            move.ms = seen.path.duration_ms;
            move.flying = true;
            auto const facing = std::atan2(all[1].y - all[0].y, all[1].x - all[0].x);
            auto const made = under_way(move, facing, seen.path.passed_ms);
            BOOST_TEST(made.points.size() == all.size());
            BOOST_TEST(near(made.points.at(0), all[0]));
            BOOST_TEST((made.points.at(1) == all[1] && made.points.back() == all.back() && made.end == seen.path.end));
            BOOST_TEST((made.passed_ms == seen.path.passed_ms && made.id == seen.path.id && !made.entering));
        }
    };
    check.template operator()<Expansion::classic>(classic_block, 31);
    check.template operator()<Expansion::tbc>(tbc_block, 6);
    check.template operator()<Expansion::wotlk>(wotlk_block, 9);
}

// One that goes round, seen by who came in its first round, then later: the points the official servers gave.
BOOST_AUTO_TEST_CASE(who_comes_later_sees_a_path_that_goes_round)
{
    auto const move = read(Expansion::wotlk, wotlk_round);
    BOOST_TEST((move.cyclic && move.points.size() == 4U && move.ms == 20799U));
    auto const points = [](std::string_view hex) {
        auto const bytes = from_hex(hex);
        cm::bytes::Reader r{bytes};
        std::vector<PathPoint> out;
        while (r.remaining() >= 12)
        {
            auto const x = r.f32();
            auto const y = r.f32();
            out.push_back({x, y, r.f32()});
        }
        return out;
    };
    auto const first = points("c7075945d55438c58b6c4a433d0a5945a46438c58b6c4a43b63f5645ce7637c5acb55743630654458ee334c5acb55743049158454a6134c5acb55743341f5945ab9937c5acb55743"
                              "b63f5645ce7637c5acb55743630654458ee334c5acb55743");
    auto const later = points("341f5945ab9937c5acb55743b63f5645ce7637c5acb55743630654458ee334c5acb55743049158454a6134c5acb55743341f5945ab9937c5acb55743"
                              "b63f5645ce7637c5acb55743630654458ee334c5acb55743");
    auto const entering = under_way(move, std::atan2(first[1].y - first[0].y, first[1].x - first[0].x), 14446);
    BOOST_TEST_REQUIRE(entering.points.size() == first.size());
    for (std::size_t i = 0; i < first.size(); ++i)
        BOOST_TEST(near(entering.points[i], first[i]), i);
    BOOST_TEST((entering.entering && entering.end == first.back() && entering.passed_ms == 14446U));
    auto const round = under_way(move, 0, 20799 + 15300);
    BOOST_TEST((round.points == later));
    BOOST_TEST((round.cyclic && !round.entering && round.end == PathPoint{} && round.passed_ms == 15300U));
    ScopedVersion const version{Expansion::wotlk};
    for (auto const& path : {entering, round})
    {
        cm::bytes::Writer w;
        write_path<Expansion::wotlk>(w, path);
        cm::bytes::Reader r{w.view()};
        BOOST_TEST(cm::bytes::Reader{r}.u32() == (path.entering ? 0x183000U : 0x83000U));
        BOOST_TEST((read_path(r).value() == path));
        BOOST_TEST(r.at_end());
    }
}

BOOST_AUTO_TEST_CASE(its_commands_are_taken_and_given_back)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        BOOST_TEST((write_client_control(42, false) == Bytes{1, 42, 0}));
        testing::same_bytes("cfbe7a4303800200", read_client_control, [](ClientControl const& one) { return write_client_control(one.guid, one.allowed); }); // 3.3.5a
        testing::same_bytes("07ecf42d00", read_client_control, [](ClientControl const& one) { return write_client_control(one.guid, one.allowed); });       // 2.3.3
    }
}

BOOST_AUTO_TEST_CASE(what_a_client_says_at_the_end)
{
    {
        ScopedVersion const version{Expansion::tbc};
        auto const done = testing::same_bytes("001000000040794f014f5b1bc573f4894544cdd6420000000000000000000000000000803f0000000000000000f0cd4410", read_path_done, write_path_done);
        BOOST_TEST(done.id == 0x1044'CDF0U);
        BOOST_TEST(done.movement.flags == move_flag::falling);
    }
    {
        ScopedVersion const version{Expansion::wotlk};
        auto const done = testing::same_bytes("012a001000000000d7c56d0a00c05543007ebd455c4f144350c38740000000000000000000" "c9e7bed74364bf000000003de3a804", read_path_done, write_path_done);
        BOOST_TEST(done.guid == 42U);
        BOOST_TEST(done.id == 0x04A8'E33DU);
    }
    ScopedVersion const version{Expansion::classic};
    PathDone done;
    done.id = 9;
    done.progress = 0.5F;
    auto const back = read_path_done(write_path_done(done));
    BOOST_TEST_REQUIRE(back.has_value());
    BOOST_TEST((back->id == 9U && back->progress == 0.5F));
}

BOOST_AUTO_TEST_SUITE_END()
