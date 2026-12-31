// SPDX-License-Identifier: MIT
// From the handshake to the arrival, in every version: every reader bounded, and the bytes the official servers wrote
// (the players' names replaced).
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Addons.h"
#include "game/client/packets/Auth.h"
#include "game/client/packets/CharCreate.h"
#include "game/client/packets/CharEnum.h"
#include "game/client/packets/Ping.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;
using testing::same_bytes;

BOOST_AUTO_TEST_SUITE(entering)

BOOST_AUTO_TEST_CASE(the_handshake_reads_what_it_writes_in_every_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            AuthChallenge challenge;
            challenge.server_seed = 0xDEADBEEF;
            BOOST_TEST(read_auth_challenge(write(challenge)).value().server_seed == 0xDEADBEEFU);

            AuthSession session;
            session.build = 8606;
            session.account = "ALICE";
            session.client_seed = 77;
            session.digest.fill(3);
            session.addons = {1, 2, 3};
            auto const body = write(session);
            auto const read = read_auth_session(body).value();
            BOOST_TEST(read.account == "ALICE");
            BOOST_TEST(read.client_seed == 77U);
            BOOST_TEST((read.digest == session.digest));
            BOOST_TEST((read.addons == session.addons));
            auto const proof = session_proof(read, 0x5EED);
            BOOST_TEST(proof.size() == 28U);
            BOOST_TEST(proof[0] == 77);
            BOOST_TEST(proof[4] == 0xED);
            // Every cut of the body is refused, never read past.
            for (std::size_t cut = 0; cut < body.size() - session.addons.size(); ++cut)
                BOOST_TEST(!read_auth_session(std::span{body}.first(cut)).has_value());
            auto long_name = session;
            long_name.account = std::string(17, 'A');
            BOOST_TEST(!read_auth_session(write(long_name)).has_value());

            for (auto const& response : {AuthResponse{ResponseCode::AUTH_OK, true, 1, 0},
                                         AuthResponse{ResponseCode::AUTH_WAIT_QUEUE, true, 1, 12},
                                         AuthResponse{ResponseCode::AUTH_WAIT_QUEUE, false, 0, 3},
                                         AuthResponse{ResponseCode::AUTH_OK, false, 0, 0},
                                         AuthResponse{ResponseCode::AUTH_BANNED, false, 0, 0}})
            {
                auto const back = read_auth_response(write(response).value()).value();
                BOOST_TEST((back.code == response.code));
                BOOST_TEST(back.full == response.full);
                BOOST_TEST(back.queue_position == response.queue_position);
                BOOST_TEST(back.expansion == (since(Expansion::tbc) ? response.expansion : 0));
            }
            BOOST_TEST(write(AuthResponse{ResponseCode::AUTH_OK, true, 1, 0}).value().size() ==
                       (since(Expansion::tbc) ? 11U : 10U));
            BOOST_TEST(read_pong(write_pong(9)).value() == 9U);
            BOOST_TEST(read_ping(write(Ping{4, 30})).value().latency == 30U);
            BOOST_TEST(!read_ping(write_pong(9)).has_value());
        }
    }
}

// The challenge to the byte: 3.3.5a's client works for the zero bits it is asked, for ever when they are too many.
BOOST_AUTO_TEST_CASE(the_challenge_of_each_version)
{
    AuthChallenge challenge;
    challenge.server_seed = 0xDEADBEEF;
    challenge.seeds[0] = 0x11;
    challenge.seeds[31] = 0x22;
    for (auto const version : testing::all_versions)
    {
        ScopedVersion const scope{version};
        BOOST_TEST(write(challenge) == from_hex(version == Expansion::wotlk
                                                    ? "01000000" "efbeadde" "11" + std::string(60, '0') + "22"
                                                    : std::string{"efbeadde"}),
                   boost::test_tools::per_element());
    }
}

BOOST_AUTO_TEST_CASE(the_character_list_of_each_version)
{
    CharEnumEntry maria;
    maria.guid = 4211;
    maria.name = "Maria";
    maria.race = 1;
    maria.class_id = 1;
    maria.level = 0;
    maria.zone = 12;
    maria.x = -8949.95f;
    maria.flags = char_flags::declined;
    maria.first_login = true;
    maria.items[4] = CharEnumItem{9891, 4, 0};
    auto arthas = maria;
    arthas.guid = 4212;
    arthas.name = "Arthas";
    {
        ScopedVersion scope{Expansion::tbc};
        std::vector<CharEnumEntry> const list{maria, arthas};
        auto const body = write_char_enum(list).value();
        // The count, then per character: guid, name, race to level (9), zone, map, position, guild, flags, first login,
        // pet (12), 20 items (9 each).
        auto const fixed = 8U + 9U + 4U + 4U + 12U + 4U + 4U + 1U + 12U + 20U * 9U;
        BOOST_TEST(body.size() == 1U + 2U * fixed + 6U + 7U);
        BOOST_TEST((read_char_enum(body).value() == list));
        BOOST_TEST(read_char_enum(write_char_enum({}).value()).value().empty());
        for (std::size_t cut = 1; cut < body.size(); cut += 7)
            BOOST_TEST(!read_char_enum(std::span{body}.first(cut)).has_value());
        std::vector<CharEnumEntry> const eleven(11, maria);
        BOOST_TEST(!write_char_enum(eleven).has_value());
    }
    auto const write_one = [](std::vector<CharEnumEntry> const& list) { return write_char_enum(list).value(); };
    {
        // 1.12.1, of its capture: no enchantment's visual, 20 items.
        ScopedVersion scope{Expansion::classic};
        auto const list = same_bytes(
            "012a000000000000004162636465000708000304040203120b00000000000000fb914dc5dc3f18c5d1c594411ba7000000222000010000"
            "00000000000000000000000000000000000000000d270000033b68000004ac310000144d410000069239000007ee4d000008370f000009"
            "954100000a0000000000000000000000000000000000000000de590000109e4f0000110000000000695200001a0000000000190a000012",
            read_char_enum, write_one);
        BOOST_TEST_REQUIRE(list.size() == 1U);
        BOOST_TEST(list[0].race == 7);
        BOOST_TEST(list[0].level == 18);
        BOOST_TEST(list[0].zone == 11U);
        BOOST_TEST((list[0].flags & char_flags::ghost) != 0U);
        BOOST_TEST((list[0].items[2] == CharEnumItem{9997, 3, 0}));
        BOOST_TEST((list[0].items[19] == CharEnumItem{2585, 18, 0})); // its first bag
    }
    {
        // 3.3.5a (build 12340): one more word after the flags, 23 items.
        ScopedVersion scope{Expansion::wotlk};
        std::string const empty_item(18, '0');
        std::array<std::string, 23> items;
        items.fill(empty_item);
        items[3] = "b22600000400000000";
        items[6] = "b92600000700000000";
        items[7] = "bb2600000800000000";
        items[15] = "2a1900000d00000000";
        items[16] = "2a1900001600000000";
        items[17] = "fb9c00001900000000";
        std::string hex =
              "012a0000000000000041626364650007040004050302070100000000000000008f02c3c53984a5430661bf430000000000000000"
              "0000000001000000000000000000000000";
        for (auto const& item : items)
            hex += item;
        auto const list = same_bytes(hex, read_char_enum, write_one);
        BOOST_TEST_REQUIRE(list.size() == 1U);
        BOOST_TEST(list[0].first_login);
        BOOST_TEST(list[0].customise == 0U);
        BOOST_TEST((list[0].items[17] == CharEnumItem{40187, 25, 0}));
        auto bags = list;
        bags[0].items[22] = CharEnumItem{1, 18, 0}; // the fourth bag: told here, not elsewhere
        BOOST_TEST((read_char_enum(write_one(bags)).value() == bags));
        ScopedVersion tbc{Expansion::tbc};
        BOOST_TEST((read_char_enum(write_one(bags)).value() == list));
    }
}

BOOST_AUTO_TEST_CASE(creation_and_deletion_read_bounded_and_answer_by_name)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            CharCreate create{"Maria", 1, 1, 1, 2, 3, 4, 5, 6, 0};
            auto const body = write(create);
            auto const read = read_char_create(body);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
            BOOST_TEST((*read == create));
            BOOST_TEST(!read_char_create(std::span{body}.first(body.size() - 1)).has_value());
            auto longer = body;
            longer.push_back(0);
            BOOST_TEST(!read_char_create(longer).has_value());
            std::vector<std::uint8_t> unterminated(60, 'a');
            BOOST_TEST(!read_char_create(unterminated).has_value());

            auto const guid = read_char_delete(write_char_delete(4211));
            BOOST_TEST_REQUIRE(guid.has_value());
            BOOST_TEST(*guid == 4211u);
            BOOST_TEST(!read_char_delete(std::vector<std::uint8_t>(7)).has_value());

            auto const created = write_char_result(ResponseCode::CHAR_CREATE_SUCCESS);
            BOOST_TEST_REQUIRE(created.has_value());
            BOOST_TEST((read_char_result(*created).value() == ResponseCode::CHAR_CREATE_SUCCESS));
            BOOST_TEST(!read_char_result(std::vector<std::uint8_t>{}).has_value());
        }
    }
    ScopedVersion tbc{cm::link::Expansion::tbc};
    // What the 2.4.3 client takes for a success.
    BOOST_TEST(write_char_result(ResponseCode::CHAR_CREATE_SUCCESS).value().front() == 0x2F);
    BOOST_TEST(write_char_result(ResponseCode::CHAR_DELETE_SUCCESS).value().front() == 0x3B);
}

BOOST_AUTO_TEST_CASE(the_account_data_are_read_bounded_and_known_by_their_digest)
{
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        ScopedVersion scope{version};
        BOOST_TEST(!write_account_data_times(AccountDataTimes{}).has_value()); // 3.3.5a's
        BOOST_TEST(!read_account_data_slot_times(std::vector<std::uint8_t>(9, 0)).has_value());
        auto const packed = pack_account_data(4, "abc");
        BOOST_TEST_REQUIRE(packed.has_value());
        auto const body = write_account_data(*packed);
        BOOST_TEST_REQUIRE(body.has_value());
        BOOST_TEST((std::vector<std::uint8_t>(body->begin(), body->begin() + 10) ==
                    std::vector<std::uint8_t>{4, 0, 0, 0, 3, 0, 0, 0, 0x78, 0x01})); // slot, size, a zlib stream (level 1)
        auto const read = read_account_data(*body);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST((*read == *packed));
        // The MD5 of "abc" (RFC 1321).
        AccountDataDigest const abc{0x90, 0x01, 0x50, 0x98, 0x3C, 0xD2, 0x4F, 0xB0,
                                    0xD6, 0x96, 0x3F, 0x7D, 0x28, 0xE1, 0x7F, 0x72};
        BOOST_TEST((digest_of(*read).value() == abc));

        // Bounded: a slot of none, a head cut short; a size that is not the text's, above the bound, bytes not zlib.
        auto wrong = *body;
        wrong[0] = account_data_slots;
        BOOST_TEST(!read_account_data(wrong).has_value());
        BOOST_TEST(!read_account_data(std::span{*body}.first(7)).has_value());
        for (std::uint32_t const size : {0U, 2U, 4U, max_account_data + 1, 0xFFFFFFFFU})
            BOOST_TEST(!digest_of({4, size, packed->data}).has_value());
        BOOST_TEST(!digest_of({4, 3, {1, 2, 3}}).has_value());
        BOOST_TEST(!digest_of({4, 3, {}}).has_value());

        AccountDataDigests digests{};
        digests[4] = abc;
        auto const times = write_account_data_times(digests);
        BOOST_TEST_REQUIRE(times.has_value());
        BOOST_TEST(times->size() == 128u);
        BOOST_TEST((*times)[64] == 0x90);
        BOOST_TEST((read_account_data_times(*times).value() == digests));

        BOOST_TEST(read_request_account_data(write_request_account_data(7)).value() == 7);
        BOOST_TEST(!read_request_account_data(write_request_account_data(8)).has_value());
        BOOST_TEST(!read_request_account_data(std::vector<std::uint8_t>{1, 0, 0}).has_value());
        BOOST_TEST(read_tutorial_flag(write_tutorial_flag(255)).value() == 255u);
        BOOST_TEST(!read_tutorial_flag(write_tutorial_flag(256)).has_value());
        BOOST_TEST(!read_tutorial_flag(std::vector<std::uint8_t>{}).has_value());
    }
    // 3.3.5a: times instead of digests. The account's, then the character's, as an official server told them.
    ScopedVersion wotlk{Expansion::wotlk};
    BOOST_TEST(!write_account_data_times(AccountDataDigests{}).has_value());
    auto const write_times = [](AccountDataTimes const& t) { return write_account_data_times(t).value(); };
    auto const account = same_bytes("6d58874c01150000006242824cdec8804cdfc8804c", read_account_data_slot_times, write_times);
    BOOST_TEST(account.slots == account_slots_mask);
    BOOST_TEST(account.times[2] == 0x4c80c8deU);
    auto const own = same_bytes("6d58874c01aa0000001c58874c0000000038fc0b4c3c56874c", read_account_data_slot_times,
                                write_times);
    BOOST_TEST(own.slots == character_slots_told);
    BOOST_TEST(own.times[3] == 0U); // nothing kept
    BOOST_TEST(own.times[7] == 0x4c87563cU);
    // The character's slots, nothing kept.
    auto const none = read_account_data_slot_times(write_account_data_times().value());
    BOOST_TEST_REQUIRE(none.has_value());
    BOOST_TEST(none->slots == character_slots_told);
    BOOST_TEST((none->times == std::array<std::uint32_t, account_data_slots>{}));
    // A text: its time before its size; given, whose it is first.
    auto sent = pack_account_data(1, "abc").value();
    sent.time = 0x4caa4b29;
    auto const body = write_account_data_sent(sent).value();
    BOOST_TEST((std::vector<std::uint8_t>(body.begin(), body.begin() + 12) == from_hex("01000000294baa4c03000000")));
    BOOST_TEST((read_account_data(body).value() == sent));
    BOOST_TEST((digest_of(sent).value() == digest_of(read_account_data(body).value()).value()));
    sent.owner = 0x252d71d;
    auto const given = write_account_data(sent).value();
    BOOST_TEST((std::vector<std::uint8_t>(given.begin(), given.begin() + 20) ==
                from_hex("1dd752020000000001000000294baa4c03000000")));
    BOOST_TEST((read_account_data_given(given).value() == sent));
    BOOST_TEST(!read_account_data(std::span{body}.first(11)).has_value());
    BOOST_TEST(!read_account_data_given(std::span{given}.first(19)).has_value());
    BOOST_TEST((write_account_data_complete(7) == from_hex("0700000000000000")));
}

BOOST_AUTO_TEST_CASE(the_addon_block_is_inflated_bounded_and_answered_in_order)
{
    ScopedVersion tbc{cm::link::Expansion::tbc};
    std::vector<AddonEntry> const addons{{"Blizzard_AuctionUI", 1, 0x4C1C776D, 0}, {"MyAddon", 0, 0, 0}};
    auto const block = write_addon_block(addons);
    BOOST_TEST_REQUIRE(block.has_value());
    auto const read = read_addon_block(*block);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST((*read == addons));

    auto const answer = write(answer_addons(*read));
    auto const infos = read_addon_info(answer);
    BOOST_TEST_REQUIRE(infos.has_value());
    BOOST_TEST_REQUIRE(infos->size() == 2u);
    BOOST_TEST(infos->front().state == addon_state::secure);
    BOOST_TEST(!infos->front().key_present);
    // The clients check a signature with the key they have: told that one is there when none is, they end.
    BOOST_TEST(infos->front().has_key_info);
    BOOST_TEST(!infos->back().has_key_info);

    // Bounded: a size above the bound, a size that is not the data's, bytes that are not zlib, a cut entry.
    auto oversized = *block;
    oversized[0] = 0xFF;
    oversized[1] = 0xFF;
    oversized[2] = 0xFF;
    oversized[3] = 0x7F;
    BOOST_TEST(!read_addon_block(oversized).has_value());
    auto wrong_size = *block;
    wrong_size[0] = static_cast<std::uint8_t>(wrong_size[0] + 1);
    BOOST_TEST(!read_addon_block(wrong_size).has_value());
    auto garbage = *block;
    for (std::size_t i = 4; i < garbage.size(); ++i)
        garbage[i] = 0x55;
    BOOST_TEST(!read_addon_block(garbage).has_value());
    BOOST_TEST(!read_addon_block(std::vector<std::uint8_t>{1, 0}).has_value());
    BOOST_TEST(!read_addon_info(std::vector<std::uint8_t>{2, 1, 0}).has_value());
    BOOST_TEST(write_addon_block(std::vector<AddonEntry>{}).value().empty());
}

// 3.3.5a the AddOns counted, a last word after them; as many answers, then no ban.
BOOST_AUTO_TEST_CASE(the_addon_block_of_3_3_5a)
{
    ScopedVersion scope{Expansion::wotlk};
    std::vector<AddonEntry> const addons{{"Blizzard_ArenaUI", 1, 0x4C1C776D, 0}, {"MyAddon", 0, 0, 0}};
    auto const block = write_addon_block(addons).value();
    BOOST_TEST(block[0] == 4 + 17 + 9 + 8 + 9 + 4); // inflated
    auto const read = read_addon_block(block);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST((*read == addons));
    {
        // One of 1.12.1 and 2.4.3 has no count: its first name is not taken for one.
        ScopedVersion tbc{Expansion::tbc};
        auto const other = write_addon_block(addons).value();
        ScopedVersion wotlk{Expansion::wotlk};
        BOOST_TEST(!read_addon_block(other).has_value());
    }
    std::string official;
    for (int i = 0; i < 23; ++i)
        official += "0201000000000000";
    official += "00000000";
    std::vector<AddonEntry> const asked(23, AddonEntry{"Blizzard_AuctionUI", 1, 0x4C1C776D, 0});
    BOOST_TEST(write(answer_addons(asked)) == from_hex(official), boost::test_tools::per_element());
    auto const infos = read_addon_info(from_hex(official));
    BOOST_TEST_REQUIRE(infos.has_value());
    BOOST_TEST(infos->size() == 23U);
    BOOST_TEST(!read_addon_info(from_hex("020100000000000001000000")).has_value()); // a ban
}

// Sizes that changed: the weather lost its sound after 1.12.1, the game time gained a word in 3.3.5a.
BOOST_AUTO_TEST_CASE(the_weather_and_the_game_time_have_their_versions_size)
{
    for (auto const& [version, weather, time] :
         {std::tuple{Expansion::classic, 13U, 8U}, std::tuple{Expansion::tbc, 9U, 8U}, std::tuple{Expansion::wotlk, 9U, 12U}})
    {
        ScopedVersion scope{version};
        BOOST_TEST(write_weather({}, false).size() == weather);
        BOOST_TEST(write_login_set_time_speed(0x0830EC18, 1.0f / 60.0f).size() == time);
    }
}

// As the official servers wrote it since 2.3; 1.12.1's client reads a kind, and its sound.
BOOST_AUTO_TEST_CASE(the_weather_is_a_number_of_the_client_or_a_kind_and_a_sound)
{
    using Bytes = std::vector<std::uint8_t>;
    Weather const medium_rain{3, 0.5F};
    Weather const heavy_sand{22, 1.0F};
    Weather const northrend{98, 0.28F};
    {
        ScopedVersion scope{Expansion::classic};
        BOOST_TEST(write_weather(medium_rain, false) == (Bytes{1, 0, 0, 0, 0, 0, 0, 0x3F, 0x55, 0x21, 0, 0, 0}), boost::test_tools::per_element()); // 8533
        BOOST_TEST(write_weather(heavy_sand, true) == (Bytes{3, 0, 0, 0, 0, 0, 0x80, 0x3F, 0x6E, 0x21, 0, 0, 1}), boost::test_tools::per_element());
        BOOST_TEST(write_weather({6, 0.5F}, true) == (Bytes{2, 0, 0, 0, 0, 0, 0, 0x3F, 0x58, 0x21, 0, 0, 1}), boost::test_tools::per_element());
        BOOST_TEST(write_weather({}, false) == Bytes(13), boost::test_tools::per_element());
        BOOST_TEST(write_weather({0xFFFF, 1}, false) == Bytes(13), boost::test_tools::per_element());
    }
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion scope{version};
        BOOST_TEST(write_weather(medium_rain, false) == (Bytes{3, 0, 0, 0, 0, 0, 0, 0x3F, 0}), boost::test_tools::per_element());
        BOOST_TEST(write_weather(heavy_sand, true) == (Bytes{22, 0, 0, 0, 0, 0, 0x80, 0x3F, 1}), boost::test_tools::per_element());
        BOOST_TEST(write_weather({1, 0.5F}, true) == (Bytes{1, 0, 0, 0, 0, 0, 0, 0, 1}), boost::test_tools::per_element()); // fine: nothing falls
        BOOST_TEST(write_weather({3, 7}, false) == (Bytes{3, 0, 0, 0, 0, 0, 0x80, 0x3F, 0}), boost::test_tools::per_element());
        // One of Northrend: 2.4.3 does not have it.
        BOOST_TEST(has_weather(98) == (version == Expansion::wotlk));
        BOOST_TEST(write_weather(northrend, false).at(0) == (version == Expansion::wotlk ? 98 : 1));
    }
}

// The game time: the machine's local time. An official server's (2.4.1, 4 April 2008): 23:26:05 UTC, told as 16:24, seven
// hours behind (the clock of the capture about two minutes ahead of theirs).
BOOST_AUTO_TEST_CASE(the_game_time_is_the_local_time)
{
#ifndef _WIN32
    char const* const old = std::getenv("TZ");
    std::optional<std::string> const kept = old ? std::optional<std::string>{old} : std::nullopt;
    ::setenv("TZ", "PDT7", 1);
    ::tzset();
    using std::chrono::system_clock;
    BOOST_TEST(packed_time(system_clock::from_time_t(1207351565 - 120)) == 0x0830EC18U);
    if (kept)
        ::setenv("TZ", kept->c_str(), 1);
    else
        ::unsetenv("TZ");
    ::tzset();
#endif
}

// The action bar: each button its action and type, the others empty; a button past the bar is refused.
BOOST_AUTO_TEST_CASE(the_action_bar_carries_its_buttons)
{
    ScopedVersion scope{Expansion::tbc};
    std::vector<ActionButton> const buttons{{0, 6603, 0}, {11, 117, 128}};
    auto const bar = write_action_buttons(buttons);
    BOOST_TEST_REQUIRE(bar.has_value());
    BOOST_TEST_REQUIRE(bar->size() == 132U * 4U);
    BOOST_TEST(((*bar)[0] == 0xCB && (*bar)[1] == 0x19 && (*bar)[2] == 0 && (*bar)[3] == 0));
    BOOST_TEST(((*bar)[44] == 117 && (*bar)[47] == 128));
    BOOST_TEST((*bar)[4] == 0);
    std::vector<ActionButton> const past{{132, 1, 0}};
    BOOST_TEST(!write_action_buttons(past).has_value());
}

// CMSG_SET_ACTION_BUTTON: as clients sent it (a macro, an item, a spell, a button emptied), the
// bar of each version, what no client sends refused.
BOOST_AUTO_TEST_CASE(a_button_changed_is_read_and_bounded)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion scope{expansion};
        BOOST_TEST_CONTEXT("expansion " << static_cast<int>(expansion))
        {
            auto const macro = read_set_action_button(std::vector<std::uint8_t>{7, 0x0C, 0, 0, 0x40});
            BOOST_TEST_REQUIRE(macro.has_value());
            BOOST_TEST(macro->button == 7U);
            BOOST_TEST(macro->action == 12U);
            BOOST_TEST(macro->type == action_type::macro);
            auto const item = read_set_action_button(std::vector<std::uint8_t>{33, 0x59, 0x56, 0, 0x80});
            BOOST_TEST_REQUIRE(item.has_value());
            BOOST_TEST(item->action == 22105U);
            BOOST_TEST(item->type == action_type::item);
            auto const spell = read_set_action_button(std::vector<std::uint8_t>{38, 0xF2, 0x37, 0, 0});
            BOOST_TEST_REQUIRE(spell.has_value());
            BOOST_TEST(spell->action == 14322U);
            BOOST_TEST(spell->type == action_type::spell);
            auto const emptied = read_set_action_button(std::vector<std::uint8_t>{38, 0, 0, 0, 0});
            BOOST_TEST_REQUIRE(emptied.has_value());
            BOOST_TEST(emptied->action == 0U);

            auto const reads = [](ActionButton const& b) {
                return read_set_action_button(write_set_action_button(b)).has_value();
            };
            auto const bar = static_cast<std::uint8_t>(action_bar_size());
            BOOST_TEST(int{bar} == (expansion == Expansion::classic ? 120 : expansion == Expansion::tbc ? 132 : 144));
            BOOST_TEST(reads({static_cast<std::uint8_t>(bar - 1), action_max, action_type::character_macro}));
            BOOST_TEST(!reads({bar, 78, 0}));
            BOOST_TEST(!reads({255, 0, 0}));
            BOOST_TEST(!reads({0, 0, action_type::item}));
            BOOST_TEST(reads({0, 1, action_type::equipment_set}) == (expansion == Expansion::wotlk));
            for (std::uint8_t const type : std::initializer_list<std::uint8_t>{0x01, 0x10, 0x60, 0x81, 0xFF})
                BOOST_TEST(!reads({0, 78, type}));
            BOOST_TEST(!read_set_action_button({}).has_value());
            BOOST_TEST(!read_set_action_button(std::vector<std::uint8_t>{1, 78, 0, 0}).has_value());
            BOOST_TEST(!read_set_action_button(std::vector<std::uint8_t>{1, 78, 0, 0, 0, 0}).has_value());

            for (int mask = 0; mask < 256; ++mask)
                BOOST_TEST(read_set_action_bar_toggles(std::vector<std::uint8_t>{static_cast<std::uint8_t>(mask)})
                               .has_value() == (mask <= 0x0F));
            BOOST_TEST(!read_set_action_bar_toggles({}).has_value());
            BOOST_TEST(!read_set_action_bar_toggles(std::vector<std::uint8_t>{1, 0}).has_value());
        }
    }
}

// The choices about a faction: as clients sent them (inactive; watched; watched, none).
BOOST_AUTO_TEST_CASE(a_choice_about_a_faction_is_read_and_bounded)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion scope{expansion};
        auto const inactive = read_faction_choice(std::vector<std::uint8_t>{0x4A, 0, 0, 0, 1});
        BOOST_TEST_REQUIRE(inactive.has_value());
        BOOST_TEST(inactive->index == 74U);
        BOOST_TEST(inactive->on);
        BOOST_TEST(!read_faction_choice(write_faction_choice({74, false}))->on);
        BOOST_TEST(!read_faction_choice(std::vector<std::uint8_t>{0x4A, 0, 0, 0, 2}).has_value());
        BOOST_TEST(!read_faction_choice(std::vector<std::uint8_t>{0x4A, 0, 0, 0}).has_value());
        BOOST_TEST(!read_faction_choice(std::vector<std::uint8_t>{0x4A, 0, 0, 0, 1, 0}).has_value());
        BOOST_TEST(!read_faction_choice({}).has_value());
        BOOST_TEST(read_set_watched_faction(std::vector<std::uint8_t>{0x26, 0, 0, 0}).value() == 38U);
        BOOST_TEST(read_set_watched_faction(std::vector<std::uint8_t>{255, 255, 255, 255}).value() ==
                   no_watched_faction);
        BOOST_TEST(!read_set_watched_faction(std::vector<std::uint8_t>{0x26, 0, 0}).has_value());
        BOOST_TEST(!read_set_watched_faction(std::vector<std::uint8_t>{0x26, 0, 0, 0, 0}).has_value());
    }
}

// The rest of an arrival in 3.3.5a (build 12340): its spells' ids whole, the bar after its byte, the names packed.
BOOST_AUTO_TEST_CASE(the_spells_buttons_and_names_of_3_3_5a)
{
    ScopedVersion scope{Expansion::wotlk};
    std::vector<std::uint32_t> const spells{668, 203, 80000};
    BOOST_TEST(write_initial_spells(spells).value() == from_hex("0003009c0200000000cb000000000080380100" "0000" "0000"),
               boost::test_tools::per_element());
    // The bar of a capture begins 00 cb190000 d8060000: the spells 6603 and 1752 on the first two buttons.
    std::vector<ActionButton> const buttons{{0, 6603, 0}, {1, 1752, 0}, {143, 5, action_type::item}};
    auto const bar = write_action_buttons(buttons).value();
    BOOST_TEST(bar.size() == 577U);
    BOOST_TEST((std::vector<std::uint8_t>(bar.begin(), bar.begin() + 9) == from_hex("00cb190000d8060000")));
    BOOST_TEST((std::vector<std::uint8_t>(bar.end() - 4, bar.end()) == from_hex("05000080")));
    BOOST_TEST(!write_action_buttons(std::vector<ActionButton>{{144, 5, 0}}).has_value());
    BOOST_TEST((write_empty_action_buttons().value() == std::vector<std::uint8_t>(577, 0)));

    auto const write = [](NameAnswer const& a) { return write_name_query_response(a).value(); };
    auto const known = same_bytes("0573100041626364650000" "010001" "00", read_name_query_response, write);
    BOOST_TEST(known.guid == 0x100073U);
    BOOST_TEST(known.name == "Abcde");
    BOOST_TEST(known.class_id == 1);
    auto const unknown = same_bytes("8301024001", read_name_query_response, write);
    BOOST_TEST(unknown.guid == 0x4000000000000201U);
    BOOST_TEST(unknown.name.empty());
    NameAnswer const declined{7, "Ivan", 1, 0, 1, {"Ivana", "Ivanu", "Ivana", "Ivanom", "Ivane"}};
    BOOST_TEST((read_name_query_response(write(declined)).value().declined_names == declined.declined_names));
}

// SMSG_NAME_QUERY_RESPONSE as the official servers wrote it: 2.4.1 (a name; an unknown GUID, an empty
// name in 23 bytes), and 1.12.1 (no byte after the class).
BOOST_AUTO_TEST_CASE(the_name_answer_as_the_official_servers_wrote_it)
{
    {
        ScopedVersion scope{Expansion::tbc};
        auto const known = write_name_query_response({0x2DDAC3, "Abcd", 3, 0, 1, {}});
        BOOST_REQUIRE(known.has_value());
        BOOST_TEST((*known == from_hex("c3da2d000000000041626364000003000000000000000100000000")));
        auto const nobody = write_name_query_response({0x2D7450, {}, 0, 0, 0, {}});
        BOOST_REQUIRE(nobody.has_value());
        BOOST_TEST((*nobody == from_hex("50742d0000000000000000000000000000000000000000")));
        BOOST_TEST(nobody->size() == 23U);
        // Declined names (the clients that have them): a 1, then the 5 cases.
        NameAnswer const declined{7, "Ivan", 1, 0, 1, {"Ivana", "Ivanu", "Ivana", "Ivanom", "Ivane"}};
        auto const written = write_name_query_response(declined);
        BOOST_REQUIRE(written.has_value());
        BOOST_TEST(written->size() == 8U + 5U + 1U + 12U + 1U + 6U + 6U + 6U + 7U + 6U);
        auto const read = read_name_query_response(*written);
        BOOST_REQUIRE(read.has_value());
        BOOST_TEST((read->declined_names == declined.declined_names));
    }
    {
        ScopedVersion scope{Expansion::classic};
        // No declined names in 1.12.1, whatever the answer holds.
        auto const known = write_name_query_response({0x5941A2, "Abcdefgh", 3, 0, 4, {"a", "b", "c", "d", "e"}});
        BOOST_REQUIRE(known.has_value());
        BOOST_TEST((*known == from_hex("a24159000000000041626364656667680000030000000000000004000000")));
        BOOST_TEST(known->size() == 30U);
        auto const read = read_name_query_response(*known);
        BOOST_REQUIRE(read.has_value());
        BOOST_TEST(read->name == "Abcdefgh");
        BOOST_TEST(read->class_id == 4U);
    }
}

// A game master's ticket: 3.3.5a's client reads its number first, and does without one nothing.
BOOST_AUTO_TEST_CASE(a_ticket_has_its_number_in_3_3_5a)
{
    TicketShown ticket;
    ticket.id = 0x0102;
    ticket.text = "Help";
    ticket.category = 3;
    ticket.age_days = 1.0f;
    ticket.seen = true;
    std::string const after = "48656c7000" "03" "0000803f" "00000000" "00000000" "00" "01";
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const wotlk = version == Expansion::wotlk;
            BOOST_TEST(write_gm_ticket(ticket).value() == from_hex((wotlk ? "0600000002010000" : "06000000") + after),
                       boost::test_tools::per_element());
            auto nameless = ticket;
            nameless.id = 0;
            BOOST_TEST(write_gm_ticket(nameless).has_value() == !wotlk);
            // Its text within what the client holds: past it, the rest would be lost.
            auto longer = ticket;
            longer.text.assign(5000, 'a');
            BOOST_TEST(write_gm_ticket(longer).value().size() == (wotlk ? 8U : 4U) + 1999U + 1U + 15U);
        }
}

BOOST_AUTO_TEST_CASE(a_difficulty_has_one_word_in_2_4_3_and_two_in_3_3_5a)
{
    for (auto const& [version, size] : {std::pair{Expansion::tbc, 4U}, std::pair{Expansion::wotlk, 8U}})
    {
        ScopedVersion const scope{version};
        auto const body = write_instance_difficulty(1);
        BOOST_TEST(body.size() == size);
        BOOST_TEST(body[0] == 1U);
    }
}

// What 3.3.5a's client needs for its windows of talents and achievements.
BOOST_AUTO_TEST_CASE(the_talents_and_the_achievements_of_3_3_5a)
{
    TalentSpec first;
    first.talents = {{0x0102, 2}, {7, 0}};
    first.glyphs[1] = 0x0304;
    std::vector<TalentSpec> const specs{first, {}};
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        ScopedVersion const scope{version};
        BOOST_TEST(!write_talents(0, 0, specs).has_value());
        BOOST_TEST(!write_no_achievements().has_value());
    }
    ScopedVersion const scope{Expansion::wotlk};
    BOOST_TEST(write_talents(5, 1, specs).value() ==
                   from_hex("00" "05000000" "02" "01"
                            "02" "02010000" "02" "07000000" "00" "06" "0000" "0403" "0000000000000000"
                            "00" "06" "000000000000000000000000"),
               boost::test_tools::per_element());
    BOOST_TEST(!write_talents(0, 2, specs).has_value()); // no such spec
    BOOST_TEST(!write_talents(0, 0, {}).has_value());
    BOOST_TEST(!write_talents(0, 0, std::vector<TalentSpec>(3)).has_value());
    first.talents.resize(256);
    BOOST_TEST(!write_talents(0, 0, std::vector<TalentSpec>{first}).has_value());
    BOOST_TEST(write_no_achievements().value() == from_hex("ffffffffffffffff"), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(a_slot_of_no_account_data_and_a_name_too_long_are_not_written)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion const scope{version};
        AccountData data;
        data.slot = account_data_slots;
        BOOST_TEST(!write_account_data(data).has_value());
        BOOST_TEST(!write_account_data_sent(data).has_value());
        NameAnswer answer;
        answer.guid = 7;
        answer.name.assign(max_character_name, 'a');
        BOOST_TEST(read_name_query_response(write_name_query_response(answer).value()).value().name == answer.name);
        answer.name += 'a';
        BOOST_TEST(!write_name_query_response(answer).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
