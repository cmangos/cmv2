// SPDX-License-Identifier: MIT
// The message of the day: what each version is told, where, and when.
#define BOOST_TEST_MODULE cm_relay_motd
#include <boost/test/included/unit_test.hpp>

#include "map/tests/PlayBench.h"
#include "relay/Motd.h"

#include "game/client/packets/People.h"

using namespace cm;
using namespace cm::map::test;

namespace
{

// The lines it is told up to its own creation, and the packet before the first of them.
struct Told
{
    std::vector<std::string> lines;
    std::optional<std::uint32_t> after;
};

Told told(Player& player)
{
    VersionOf const scope{player.version()};
    bool const classic = player.version() == Expansion::classic;
    Told out;
    std::uint32_t before = 0;
    for (;;)
    {
        auto const packet = player.next(40s);
        BOOST_REQUIRE(packet.has_value());
        std::vector<std::string> lines;
        if (!classic && packet->opcode == client::wire(Opcode::SMSG_MOTD))
            lines = client::read_motd(packet->body).value();
        else if (classic && packet->opcode == client::wire(Opcode::SMSG_MESSAGECHAT))
            lines.push_back(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, packet->body).value().text);
        if (!lines.empty() && !out.after)
            out.after = before;
        out.lines.insert(out.lines.end(), lines.begin(), lines.end());
        if (packet->opcode == client::wire(Opcode::SMSG_UPDATE_OBJECT))
            return out;
        before = packet->opcode;
    }
}

Told comes_in(Player& player, std::uint64_t guid)
{
    VersionOf const scope{player.version()};
    player.send(Opcode::CMSG_PLAYER_LOGIN, client::write_player_login(guid));
    return told(player);
}

} // namespace

BOOST_AUTO_TEST_SUITE(motd)

// As a server of 1.12.1 said it in October 2006.
BOOST_AUTO_TEST_CASE(as_the_official_servers)
{
    VersionOf const scope{Expansion::classic};
    auto const packets = relay::motd_packets("Welcome to the World of Warcraft!");
    BOOST_TEST_REQUIRE(packets.size() == 1U);
    std::string wanted{"\x0A\0\0\0\0\0\0\0\0\0\0\0\0\x22\0\0\0", 17};
    wanted += "Welcome to the World of Warcraft!";
    wanted.append(2, '\0');
    BOOST_TEST((packets[0].opcode == Opcode::SMSG_MESSAGECHAT));
    BOOST_TEST((packets[0].body == Bytes{wanted.begin(), wanted.end()}));
    BOOST_TEST(relay::motd_packets("").empty());
    BOOST_TEST(relay::motd_packets(" \n").empty());
}

BOOST_AUTO_TEST_CASE(who_enters_is_told_it_as_it_is_now)
{
    PlayBench bench;
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& player = bench.master_in_world(version, "Maria");
            auto const guid = bench.guid(version, "Maria");
            auto const set = [&](std::string const& text) {
                bench.ok("realm.set", {{"realm", std::to_string(realm_of(version))}, {"motd", text}});
            };
            // Told to the relay within a beat of the login service; the realm of who is connected already is not an old one.
            auto const becomes = [&](std::vector<std::string> const& wanted) {
                Told last;
                BOOST_TEST(eventually([&] {
                    PlayBench::log_out(player);
                    last = comes_in(player, guid);
                    return last.lines == wanted;
                }));
                return last;
            };
            set("Welcome!\n|cffff0000Have fun|r");
            auto const first = becomes({"Welcome!", "|cffff0000Have fun|r"});
            VersionOf const scope{version};
            BOOST_TEST_REQUIRE(first.after.has_value());
            BOOST_TEST(*first.after == client::wire(relay::before_motd()).value());
            // On another map: not again.
            PlayBench::type(player, ".go 100 200 30 1");
            BOOST_REQUIRE(player.wait_for(Opcode::SMSG_NEW_WORLD).has_value());
            player.send(Opcode::MSG_MOVE_WORLDPORT_ACK);
            BOOST_TEST(told(player).lines.empty());
            set("");
            becomes({});
        }
}

BOOST_AUTO_TEST_SUITE_END()
