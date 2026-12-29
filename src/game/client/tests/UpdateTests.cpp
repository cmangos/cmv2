// SPDX-License-Identifier: MIT
// The updates of objects: values, items, players, those out of range; as the official servers wrote them (the players' names
// replaced).
#include "game/client/packets/Update.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <bit>
#include <initializer_list>
#include <string>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;

BOOST_AUTO_TEST_SUITE(updates)

// The send phase's writers: a block of values, its mask by index; the same bytes as Values for the same fields.
BOOST_AUTO_TEST_CASE(a_block_of_values_reads_back)
{
    ScopedVersion scope{Expansion::tbc};
    auto const health = slot(Field::UNIT_FIELD_HEALTH).value().position;
    auto const coinage = slot(Field::PLAYER_FIELD_COINAGE).value().position;
    std::vector<IndexedValue> const words{{health, 50}, {coinage, 7}};
    std::vector<std::uint8_t> body;
    BOOST_TEST(write_values_head<Expansion::tbc>(body, 0x0102));
    write_values(body, words);
    auto const read = read_values_update(body);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST(read->guid == 0x0102u);
    BOOST_TEST(std::ranges::count(read->set, true) == 2);
    BOOST_TEST(read->values.at(health) == 50u);
    BOOST_TEST(read->values.at(coinage) == 7u);

    // The head tells a transport, which the clients do in a pass of their own.
    BOOST_TEST(body.at(4) == 0U);
    for (std::uint64_t const guid : {0xF120'0000'0500'0001U, 0x1FC0'0000'0000'0001U, 0xF110'0000'0500'0001U})
    {
        std::vector<std::uint8_t> one;
        write_values_head<Expansion::tbc>(one, guid);
        BOOST_TEST(one.at(4) == ((guid >> 48) == 0xF110 ? 0U : 1U));
    }

    Values values{Field::PLAYER_END};
    values.set(Field::UNIT_FIELD_HEALTH, 50);
    values.set(Field::PLAYER_FIELD_COINAGE, 7);
    std::vector<std::uint8_t> by_values;
    values.write(by_values);
    std::vector<std::uint8_t> by_index;
    write_values(by_index, words);
    BOOST_TEST(by_index == by_values, boost::test_tools::per_element());
}

// An update that creates two items, then the player: each block read back, in order.
BOOST_AUTO_TEST_CASE(items_are_created_before_their_player)
{
    ScopedVersion scope{Expansion::tbc};
    std::uint64_t const bag = (std::uint64_t{0x4000} << 48) | 1;
    std::uint64_t const arrow = (std::uint64_t{0x4000} << 48) | 2;
    std::vector<std::uint8_t> out;
    write_update_head<Expansion::tbc>(out, 3);
    BOOST_TEST(write_create_item_block<Expansion::tbc>(out, bag, true));
    write_values(out, std::vector<IndexedValue>{{2, 2101}});
    // As the official servers: created (2), then the GUID's low word and its high word.
    BOOST_TEST((std::vector<std::uint8_t>(out.begin() + 5, out.begin() + 19) ==
                std::vector<std::uint8_t>{2, 0x81, 0x01, 0x40, 2, 0x18, 1, 0, 0, 0, 0, 0, 0, 0x40}));
    BOOST_TEST(write_create_item_block<Expansion::tbc>(out, arrow, false));
    write_values(out, std::vector<IndexedValue>{{2, 2512}});
    auto const self_at = out.size();
    BOOST_TEST(write_create_self_block<Expansion::tbc>(out, 42, {}));
    BOOST_TEST(out[self_at] == 3); // CREATE_OBJECT2: the active player's, at the official servers' entries
    write_values(out, std::vector<IndexedValue>{{0, 42}});
    auto const objects = read_create_objects(out);
    BOOST_TEST_REQUIRE(objects.has_value(), (objects ? std::string{} : objects.error()));
    BOOST_TEST_REQUIRE(objects->size() == 3U);
    BOOST_TEST((*objects)[0].guid == bag);
    BOOST_TEST((*objects)[0].type_id == 2U);
    BOOST_TEST((*objects)[0].flags == 0x18U);
    BOOST_TEST((*objects)[0].values.at(2) == 2101U);
    BOOST_TEST((*objects)[1].type_id == 1U);
    BOOST_TEST((*objects)[1].values.at(2) == 2512U);
    auto const player = read_create_active_player(out);
    BOOST_TEST_REQUIRE(player.has_value(), (player ? std::string{} : player.error()));
    BOOST_TEST(player->guid == 42U);
    // An update whose last block is not the player's is not its creation.
    std::vector<std::uint8_t> alone;
    write_update_head<Expansion::tbc>(alone, 1);
    BOOST_TEST(write_create_item_block<Expansion::tbc>(alone, bag, false));
    write_values(alone, std::vector<IndexedValue>{{2, 2101}});
    BOOST_TEST(!read_create_active_player(alone).has_value());
}

// The creations as the official servers wrote them, up to their values (1.12.1; 3.3.5a, build 12340): the client's own
// player, another in motion, an item. GUIDs of players replaced: 42 and 43.
template <Expansion E>
void creations(Movement self, std::string const& self_block, std::string const& other_block, std::uint64_t item,
               std::string const& item_block)
{
    ScopedVersion scope{E};
    std::vector<IndexedValue> const words{{0, 42}, {2, 0x19}};
    std::vector<std::uint8_t> own;
    BOOST_TEST(write_create_self_block<E>(own, 42, self));
    BOOST_TEST(own == from_hex(self_block), boost::test_tools::per_element());
    std::vector<std::uint8_t> made;
    BOOST_TEST(write_create_item_block<E>(made, item, false));
    BOOST_TEST(made == from_hex(item_block), boost::test_tools::per_element());

    // Another's, read then written again.
    auto const other = from_hex(other_block);
    std::vector<std::uint8_t> update;
    write_update_head<E>(update, 1);
    update.insert(update.end(), other.begin(), other.end());
    write_values(update, words);
    auto const read = read_update_blocks(update);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST_REQUIRE(read->created.size() == 1U);
    auto const& seen = read->created.front();
    BOOST_TEST(seen.guid == 43U);
    BOOST_TEST(seen.type_id == 4);
    BOOST_TEST(seen.values.at(2) == 0x19U);
    std::vector<std::uint8_t> again;
    BOOST_TEST(write_create_player_block<E>(again, 43, seen.motion, seen.movement.speeds));
    BOOST_TEST(again == other, boost::test_tools::per_element());

    // An arrival, read back: its item, then the player; cut short, refused; then its values alone.
    std::vector<std::uint8_t> arrival;
    write_update_head<E>(arrival, 2);
    BOOST_TEST(arrival.size() == (E == Expansion::wotlk ? 4U : 5U));
    for (auto const* const block : {&made, &own})
    {
        arrival.insert(arrival.end(), block->begin(), block->end());
        write_values(arrival, words);
    }
    auto const player = read_create_active_player(arrival);
    BOOST_TEST_REQUIRE(player.has_value(), (player ? std::string{} : player.error()));
    BOOST_TEST(player->guid == 42U);
    BOOST_TEST(player->movement.x == self.x);
    BOOST_TEST(player->movement.speeds[7] == self.speeds[7]);
    for (std::size_t size = 0; size < arrival.size(); ++size)
        BOOST_TEST(!read_update_blocks(std::span{arrival}.first(size)).has_value());
    std::vector<std::uint8_t> changed;
    BOOST_TEST(write_values_head<E>(changed, 42));
    write_values(changed, words);
    BOOST_TEST(read_values_update(changed).value().guid == 42U);
    // Those out of range: the same block in the three versions.
    std::vector<std::uint8_t> gone;
    std::vector<std::uint64_t> const guids{0x1234};
    BOOST_TEST(write_out_of_range_block<E>(gone, guids));
    BOOST_TEST((gone == from_hex("0401000000033412")));
}

Movement standing(std::uint32_t time, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t orientation)
{
    Movement m;
    m.time_ms = time;
    m.x = std::bit_cast<float>(x);
    m.y = std::bit_cast<float>(y);
    m.z = std::bit_cast<float>(z);
    m.orientation = std::bit_cast<float>(orientation);
    return m;
}

BOOST_AUTO_TEST_CASE(the_creations_of_1_12_1_and_3_3_5a_as_the_official_servers_wrote_them)
{
    // 1.12.1 (the capture's own player was falling: without its jump here); a ghost on water, a quarter faster.
    creations<Expansion::classic>(
        standing(0x4cbfd664, 0xc5c23da9, 0x43a4abe3, 0x43bfb138, 0x40ab151d),
        "03012a0471" "00000000" "64d6bf4c" "a93dc2c5e3aba44338b1bf431d15ab40" "00000000"
        "00002040" "0000e040" "00009040" "721c9740" "00002040" "db0f4940" "01000000",
        "02012b0470" "00000010" "c0bac14c" "cfa1c0c51b29a8438de5c74311b20340" "00000000"
        "00002040" "00000c41" "00009040" "8ee3bc40" "00002040" "db0f4940" "01000000",
        0x4000000017'94D262, "028f62d29417400110" "01000000");
    // 3.3.5a: another that stands, its last fall told.
    creations<Expansion::wotlk>(
        standing(0x79443e53, 0xc5c3028f, 0x43a58439, 0x43bf6106, 0),
        "03012a046100" "00000000" "0000" "533e4479" "8f02c3c53984a5430661bf4300000000" "00000000"
        "00002040" "0000e040" "00009040" "721c9740" "00002040" "0000e040" "00009040" "db0f4940" "db0f4940",
        "02012b046000" "00000000" "0000" "33754479" "c1e5c5c54083b04360c1bc43bc79713f" "95030000"
        "00002040" "0000e040" "00009040" "721c9740" "00002040" "0000e040" "00009040" "db0f4940" "db0f4940",
        0x46000002'6BAA083A, "029f3a08aa6b0246011000" "3a08aa6b");
}

// The client's own player created aboard, as the 2.4.1 servers wrote it (on a ship), up to its speeds; what
// follows them, unused, is another number there. In the other versions: read back.
BOOST_AUTO_TEST_CASE(its_own_player_created_aboard_as_the_official_servers_wrote_it)
{
    for (std::string const official :
         {"03012a0471" "00020000" "00" "b5f46b2c" "fc5881c506ff0dc49921c340bca35f40" "67b002000000c01f"
          "cc7c37c05c3b09419921c3408216a73f" "f8475f90" "00000000"
          "000020400000e04000009040721c9740000020400000e04000009040db0f4940",
          "03012a0471" "00020000" "00" "f16aaf2e" "6e9ac24577422b447404ef4078159440" "b6b002000000c01f"
          "5ccaeac020e22a417404ef40471fd23f" "e409d48a" "00000000"
          "000020400000e04000009040721c9740000020400000e04000009040db0f4940"})
    {
        ScopedVersion scope{Expansion::tbc};
        auto const written = from_hex(official);
        cm::bytes::Reader r{std::span{written}.subspan(5)};
        auto const info = read_movement_info(r);
        BOOST_TEST_REQUIRE(info.has_value(), (info ? std::string{} : info.error()));
        Movement m;
        m.time_ms = info->time;
        m.x = info->x;
        m.y = info->y;
        m.z = info->z;
        m.orientation = info->orientation;
        m.transport = info->transport;
        std::vector<std::uint8_t> out;
        BOOST_TEST(write_create_self_block<Expansion::tbc>(out, 42, m));
        out.resize(out.size() - 4);
        BOOST_TEST(out == written, boost::test_tools::per_element());
    }
    auto const back = []<Expansion E>() {
        ScopedVersion scope{E};
        Movement m;
        m.z = 30;
        m.transport.guid = 0x1FC0000000000005;
        m.transport.x = 2;
        m.transport.orientation = 0.5F;
        std::vector<std::uint8_t> out;
        write_update_head<E>(out, 1);
        BOOST_TEST(write_create_self_block<E>(out, 42, m));
        write_values(out, std::vector<IndexedValue>{{0, 42}});
        auto const read = read_create_active_player(out);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
        BOOST_TEST(read->motion.flags == move_flag::on_transport);
        BOOST_TEST((read->motion.transport == m.transport));
        BOOST_TEST(read->motion.z == 30.0F);
    };
    back.template operator()<Expansion::classic>();
    back.template operator()<Expansion::tbc>();
    back.template operator()<Expansion::wotlk>();
}

BOOST_AUTO_TEST_CASE(another_player_is_created_moving_and_others_are_out_of_range)
{
    ScopedVersion scope{Expansion::tbc};
    MovementInfo running;
    running.flags = move_flag::forward;
    running.x = 1;
    running.y = 2;
    running.z = 3;
    std::vector<std::uint8_t> out;
    write_update_head<Expansion::tbc>(out, 3);
    std::vector<std::uint64_t> const gone{7, 0x1234};
    BOOST_TEST(write_out_of_range_block<Expansion::tbc>(out, gone));
    BOOST_TEST(write_create_player_block<Expansion::tbc>(out, 5, running, Movement{}.speeds));
    write_values(out, std::vector<IndexedValue>{{0, 5}, {2, 0x19}});
    BOOST_TEST(write_create_player_block<Expansion::tbc>(out, 6, MovementInfo{}, Movement{}.speeds));
    write_values(out, std::vector<IndexedValue>{{0, 6}});
    auto const read = read_update_blocks(out);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST(read->out_of_range == gone, boost::test_tools::per_element());
    BOOST_TEST_REQUIRE(read->created.size() == 2u);
    BOOST_TEST(read->created[0].guid == 5u);
    BOOST_TEST(read->created[0].type_id == 4);
    BOOST_TEST(read->created[0].flags == 0x70); // LIVING | HAS_POSITION | HIGHGUID, not SELF
    BOOST_TEST((read->created[0].motion == running));
    BOOST_TEST(read->created[0].values.at(2) == 0x19u);
    BOOST_TEST(read->created[1].guid == 6u);
    // read_create_objects takes only creations.
    BOOST_TEST(!read_create_objects(out).has_value());
}

// How each client knows a transport by its GUID, and what the head says of it.
BOOST_AUTO_TEST_CASE(a_transport_is_known_by_its_guid_in_each_version)
{
    static_assert(transport_guid_high(Expansion::classic, false) == 0x6000);
    static_assert(transport_guid_high(Expansion::classic, true) == 0x8000);
    static_assert(transport_guid_high(Expansion::tbc, false) == 0xF120);
    static_assert(transport_guid_high(Expansion::tbc, true) == 0x1FC0);
    static_assert(transport_guid_high(Expansion::wotlk, false) == 0x1FC0);
    static_assert(transport_guid_high(Expansion::wotlk, true) == 0x1FC0);
    for (auto const version : testing::all_versions)
        for (bool const ship : {false, true})
            BOOST_TEST(is_transport_guid(version, std::uint64_t{transport_guid_high(version, ship)} << 48 | 5));
    BOOST_TEST(!is_transport_guid(Expansion::classic, 0xF120'0000'0000'0005U));
    BOOST_TEST(!is_transport_guid(Expansion::tbc, 0x6000'0000'0000'0005U));
    for (auto const version : testing::all_versions)
        for (auto const guid : std::initializer_list<std::uint64_t>{0x2A, 0xF110'0000'0500'0001U, 0xF130'0000'4400'0001U,
                                                                    0x4000'0000'1794'D262U})
            BOOST_TEST(!is_transport_guid(version, guid), guid);
    std::vector<std::uint8_t> elevator;
    write_values_head<Expansion::classic>(elevator, 0x6000'0000'0000'0005U);
    BOOST_TEST(elevator.at(4) == 1U);
    std::vector<std::uint8_t> door;
    write_values_head<Expansion::classic>(door, 0xF120'0000'0000'0005U);
    BOOST_TEST(door.at(4) == 0U);
    // 3.3.5a has no such byte: the block's kind is there.
    std::vector<std::uint8_t> none;
    write_values_head<Expansion::wotlk>(none, 0x1FC0'0000'0000'0005U);
    BOOST_TEST(none.at(4) == 0U);
    BOOST_TEST(none.at(5) == 0xC1U); // its packed GUID: its bytes 0, 6 and 7
}

BOOST_AUTO_TEST_SUITE_END()
