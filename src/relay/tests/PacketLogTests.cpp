// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_relay_packet_log
#include <boost/test/included/unit_test.hpp>

#include "relay/PacketLog.h"

#include <cm/test/TempDir.h>

#include <algorithm>
#include <iterator>
#include <vector>

using cm::relay::PacketLog;
using namespace std::chrono_literals;

namespace
{

using Bytes = std::vector<std::uint8_t>;
constexpr PacketLog::Clock::time_point t0{1h};

std::vector<std::filesystem::path> files(std::filesystem::path const& folder)
{
    std::vector<std::filesystem::path> out;
    for (auto const& one : std::filesystem::directory_iterator{folder})
        out.push_back(one.path());
    std::ranges::sort(out);
    return out;
}

Bytes read(std::filesystem::path const& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}

} // namespace

BOOST_AUTO_TEST_CASE(what_the_tools_for_captures_read)
{
    cm::test::TempDir const dir{"cm_packets"};
    std::filesystem::path const folder = dir / "packets";
    PacketLog log{folder};
    BOOST_TEST(log.add(1, "BOB", 12340, PacketLog::From::server, 0x1EE, Bytes{12}, t0).empty());
    BOOST_TEST(!std::filesystem::exists(folder)); // nobody asked
    BOOST_REQUIRE(log.start("", 60s, t0).has_value());
    BOOST_TEST(log.add(1, "BOB", 12340, PacketLog::From::server, 0x1EE, Bytes{12, 13}, t0 + 5ms).empty());
    BOOST_TEST(log.add(1, "BOB", 12340, PacketLog::From::client, 0x37, Bytes{}, t0 + 258ms).empty());
    auto const all = files(folder);
    BOOST_REQUIRE(all.size() == 1U);
    auto bytes = read(all.front());
    BOOST_REQUIRE(bytes.size() == 66U + 26U + 24U);
    BOOST_TEST((Bytes(bytes.begin(), bytes.begin() + 14) == Bytes{'P', 'K', 'T', 1, 3, 0, 0x34, 0x30, 0, 0, 'e', 'n', 'U', 'S'}));
    BOOST_TEST(std::all_of(bytes.begin() + 14, bytes.begin() + 54, [](auto byte) { return byte == 0; })); // no key
    BOOST_TEST((Bytes(bytes.begin() + 58, bytes.begin() + 66) == Bytes{5, 0, 0, 0, 0, 0, 0, 0}));
    BOOST_TEST((Bytes(bytes.begin() + 66, bytes.end()) == Bytes{'S', 'M', 'S', 'G', 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0, 0xEE, 1, 0, 0, 12, 13,
                                                              'C', 'M', 'S', 'G', 0, 0, 0, 0, 2, 1, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0x37, 0, 0, 0}));
}

BOOST_AUTO_TEST_CASE(one_account_for_a_time_and_a_file_for_each_session)
{
    cm::test::TempDir const dir{"cm_packets"};
    PacketLog log{dir / "packets"};
    BOOST_REQUIRE(log.start("BOB", 60s, t0).has_value());
    auto const add = [&](std::uint64_t session, char const* account, PacketLog::Clock::time_point at) {
        BOOST_TEST(log.add(session, account, 8606, PacketLog::From::server, 1, Bytes{1}, at).empty());
    };
    add(1, "BOB", t0);
    add(2, "EVE", t0);
    add(3, "BOB", t0 + 59s);
    BOOST_TEST(log.status(t0 + 59s).at("left_s").as_int64() == 1);
    BOOST_TEST(log.status(t0 + 59s).at("files").as_array().size() == 2U);
    add(4, "BOB", t0 + 60s);
    BOOST_TEST(!log.on(t0 + 60s));
    BOOST_TEST(files(dir / "packets").size() == 2U);
}

BOOST_AUTO_TEST_CASE(a_file_has_an_end_and_a_name_stays_in_its_folder)
{
    cm::test::TempDir const dir{"cm_packets"};
    PacketLog log{dir / "packets", 66 + 25 + 10};
    BOOST_REQUIRE(log.start("", 60s, t0).has_value());
    auto const add = [&] { return log.add(1, "../../b\\ob", 5875, PacketLog::From::client, 1, Bytes{1}, t0); };
    BOOST_TEST(add().empty());
    BOOST_TEST(add().find("is full") != std::string::npos);
    BOOST_TEST(add().empty()); // said once
    auto const all = files(dir / "packets");
    BOOST_REQUIRE(all.size() == 1U);
    BOOST_TEST(read(all.front()).size() == 66U + 25U);
}
