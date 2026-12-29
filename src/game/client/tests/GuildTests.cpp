// SPDX-License-Identifier: MIT
// The guilds in every version, byte for byte as each client reads them.
#include "game/client/packets/Guild.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <array>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

// Two ranks; Anna plays, away from her keyboard; Bo left a day and a half ago.
GuildRoster roster()
{
    return {.motd = "Hi", .info = "Us", .rights = {0x1FF, 3},
        .members = {{.guid = 1, .status = member_status::online | member_status::afk, .name = "Anna", .rank = 0, .level = 70, .class_id = 8, .gender = 1,
                        .zone = 12, .days_away = 0, .note = "n", .officer_note = ""},
            {.guid = 2, .status = member_status::away, .name = "Bo", .rank = 1, .level = 5, .class_id = 1, .gender = 0, .zone = 40, .days_away = 1.5F, .note = "",
                .officer_note = "o"}}};
}

std::string no_bank()
{
    return "00000000" + std::string(96, '0');
}

} // namespace

BOOST_AUTO_TEST_SUITE(guilds)

BOOST_AUTO_TEST_CASE(the_roster_as_each_client_reads_it)
{
    auto const per_element = boost::test_tools::per_element();
    {
        ScopedVersion scope{Expansion::classic}; // no bank, no gender
        BOOST_TEST(write_guild_roster(roster()) == from_hex("02000000" "486900" "557300" "02000000" "ff010000" "03000000"
                                                            "0100000000000000" "03" "416e6e6100" "00000000" "46" "08" "0c000000" "6e00" "00"
                                                            "0200000000000000" "00" "426f00" "01000000" "05" "01" "28000000" "0000c03f" "00" "6f00"),
            per_element);
    }
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion scope{version};
        BOOST_TEST(write_guild_roster(roster()) ==
                       from_hex("02000000" "486900" "557300" "02000000" "ff010000" + no_bank() + "03000000" + no_bank() +
                                "0100000000000000" "03" "416e6e6100" "00000000" "46" "08" "01" "0c000000" "6e00" "00"
                                "0200000000000000" "00" "426f00" "01000000" "05" "01" "00" "28000000" "0000c03f" "00" "6f00"),
            per_element);
    }
}

// Past 10 ranks or 3 strings the clients write over their own memory.
BOOST_AUTO_TEST_CASE(never_too_many)
{
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        GuildRoster many;
        many.rights.assign(20, 1);
        BOOST_TEST(read_guild_roster(write_guild_roster(many))->rights.size() == max_guild_ranks_shown);
        std::array<std::string_view, 5> const strings{"a", "b", "c", "d", "e"};
        BOOST_TEST(read_guild_event(write_guild_event(GuildNews::promoted, strings))->strings.size() == 3u);
        std::vector<std::string> const names(20, "Rank");
        BOOST_TEST(write_guild_query_response(1, "G", names).size() == 4u + 2u + 10u * 5u + 20u + (version == Expansion::wotlk ? 4u : 0u));
        std::string const long_text(2000, 'x');
        std::array<std::string_view, 1> const one{long_text};
        BOOST_TEST(read_guild_event(write_guild_event(GuildNews::motd, one))->strings[0].size() == (version == Expansion::classic ? 255u : 511u));
    }
}

BOOST_AUTO_TEST_CASE(what_is_written_is_read)
{
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        auto const read = read_guild_roster(write_guild_roster(roster()));
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->motd == "Hi");
        BOOST_TEST(read->rights[0] == 0x1FFu);
        BOOST_TEST_REQUIRE(read->members.size() == 2u);
        BOOST_TEST(read->members[1].days_away == 1.5F);
        BOOST_TEST(read->members[1].officer_note == "o");
    }
}

BOOST_AUTO_TEST_CASE(the_news)
{
    auto const per_element = boost::test_tools::per_element();
    std::array<std::string_view, 1> const anna{"Anna"};
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        bool const wotlk = version == Expansion::wotlk;
        // Who came in has its number in all, who joined in 3.3.5a alone.
        BOOST_TEST(write_guild_event(GuildNews::signed_on, anna, 7) == from_hex("0c" "01" "416e6e6100" "0700000000000000"), per_element);
        BOOST_TEST(write_guild_event(GuildNews::joined, anna, 7) == from_hex(wotlk ? "03" "01" "416e6e6100" "0700000000000000" : "03" "01" "416e6e6100"),
            per_element);
        BOOST_TEST(write_guild_event(GuildNews::disbanded, {}) == from_hex("08" "00"), per_element);
        BOOST_TEST(write_guild_result(GuildOperation::quit, "G", GuildResult::ok) == from_hex("03000000" "4700" "00000000"), per_element);
        BOOST_TEST(write_guild_invite("Anna", "Tea") == from_hex("416e6e6100" "54656100"), per_element);
    }
    // Without a number to who joined: 3.3.5a's own answer of who left, read back.
    ScopedVersion scope{Expansion::wotlk};
    BOOST_TEST(read_guild_event(from_hex("04" "01" "416e6e6100" "0700000000000000"))->who == 7u);
}

BOOST_AUTO_TEST_CASE(its_date_its_rights_its_log)
{
    auto const per_element = boost::test_tools::per_element();
    using namespace std::chrono;
    auto const noon = sys_days{2026y / December / 29} + 12h; // the same day in most places
    {
        ScopedVersion scope{Expansion::tbc};
        BOOST_TEST(write_guild_info("G", noon, 3, 2) == from_hex("4700" "1d000000" "0c000000" "ea070000" "03000000" "02000000"), per_element);
        BOOST_TEST(write_guild_permissions(1, 0x43) == from_hex("01000000" "43000000" "00000000" "00" + std::string(96, '0')), per_element);
    }
    {
        ScopedVersion scope{Expansion::wotlk};
        auto const packed = write_guild_info("G", noon, 3, 2);
        BOOST_TEST_REQUIRE(packed.size() == 2u + 4u + 8u);
        auto const date = static_cast<std::uint32_t>(packed[2] | packed[3] << 8U | packed[4] << 16U) | std::uint32_t{packed[5]} << 24U;
        BOOST_TEST((date >> 14U & 0x3FU) == 28u);
        BOOST_TEST((date >> 20U & 0xFU) == 11u);
        BOOST_TEST((date >> 24U) == 26u);
    }
    std::vector<GuildLogRow> const rows{{.what = GuildLogLine::joined, .who = 1, .to_whom = 9, .rank = 0, .seconds_ago = 60},
        {.what = GuildLogLine::promoted, .who = 1, .to_whom = 2, .rank = 3, .seconds_ago = 5}};
    BOOST_TEST(write_guild_log(rows) == from_hex("02" "02" "0100000000000000" "3c000000"
                                                 "03" "0100000000000000" "0200000000000000" "03" "05000000"),
        per_element);
    BOOST_TEST(write_guild_log(std::vector<GuildLogRow>(150, rows[0]))[0] == 100u);
}

BOOST_AUTO_TEST_CASE(what_the_clients_ask)
{
    BOOST_TEST(read_guild_query(from_hex("0b000000")).value() == 11u);
    BOOST_TEST(!read_guild_query(from_hex("0b0000")));
    BOOST_TEST(read_guild_text(from_hex("486900")).value() == "Hi");
    BOOST_TEST(read_guild_text({}).value().empty()); // 1.12.1's empty message of the day
    BOOST_TEST(!read_guild_text(from_hex("4869")));
    BOOST_TEST(read_guild_note(from_hex("426f00" "6e00"))->note == "n");
    {
        ScopedVersion scope{Expansion::classic};
        auto const body = from_hex("02000000" "43000000" "4100");
        auto const rank = read_guild_rank(body);
        BOOST_TEST_REQUIRE(rank.has_value());
        BOOST_TEST(rank->rights == 0x43u);
        BOOST_TEST(rank->name == "A");
    }
    ScopedVersion scope{Expansion::wotlk};
    BOOST_TEST(read_guild_rank(from_hex("02000000" "43000000" "4100" + no_bank())).has_value());
    BOOST_TEST(!read_guild_rank(from_hex("02000000" "43000000" "4100")));
}

BOOST_AUTO_TEST_SUITE_END()
