// SPDX-License-Identifier: MIT
// 500 players in one place, all of whom see all the others: what a turn takes, said in the output. The time itself is not judged: it is
// that of the computer. What they are told is.
#define BOOST_TEST_MODULE map_crowd
#include <boost/test/included/unit_test.hpp>

#include "map/World.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"

#include <algorithm>
#include <format>
#include <iostream>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::Opcode;

namespace
{

constexpr Guid crowd = 500;

struct Timed
{
    std::vector<double> ms;
    template <class F>
    void operator()(F const& f)
    {
        auto const from = std::chrono::steady_clock::now();
        f();
        ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    }
    void say(std::string const& what)
    {
        std::ranges::sort(ms);
        std::cout << std::format("{:<58} median {:9.3f} ms, longest {:9.3f} ms\n", what, ms[ms.size() / 2], ms.back());
    }
};

} // namespace

BOOST_AUTO_TEST_CASE(five_hundred_in_one_place)
{
    client::VersionOf const scope{link::Expansion::wotlk};
    cm::log::Log log;
    std::size_t deliveries = 0;
    std::size_t packets = 0;
    World world{link::Expansion::wotlk, std::make_shared<Tables>(), log,
        World::Handlers{.send = [&](std::span<const std::uint64_t> to, Opcode, Bytes const&) { deliveries += to.size(); ++packets; },
            .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}}};
    Clock::time_point now{1000h};
    auto const move = [&](Guid guid, float x) {
        client::MovementInfo info;
        info.flags = client::move_flag::forward;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = x;
        info.y = static_cast<float>(guid % 20);
        world.packet(guid, client::wire(Opcode::MSG_MOVE_HEARTBEAT).value(), client::write_movement(info, guid), now);
    };
    for (Guid guid = 1; guid <= crowd; ++guid)
    {
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player";
        who.identity.race = 1;
        who.identity.class_id = 1;
        who.place.pos_x = static_cast<double>(guid % 25);
        BOOST_REQUIRE(world.enter(guid, who, {}, now));
    }
    Timed first;
    deliveries = packets = 0;
    first([&] { world.turn(now += 100ms); });
    first.say("the turn when they all see each other for the first time");
    // Each has been told of 64 at the most of those before it as it came in; the rest of the 499 now, 64 at a time; and the light around each, two
    // packets. In 3.3.5a the auras of each that is told now, though there are none.
    std::size_t expected = 0;
    for (std::size_t before = 0; before < crowd; ++before)
    {
        auto const now_told = crowd - 1 - std::min<std::size_t>(before, 64);
        expected += (now_told + 63) / 64 + now_told + 2;
    }
    BOOST_TEST(packets == expected);
    BOOST_TEST(world.afar(1)->seen_by.size() == crowd - 1);

    Timed still;
    deliveries = 0;
    for (int i = 0; i < 40; ++i) // less than 5 s: no clock is asked
        still([&] { world.turn(now += 100ms); });
    still.say("a turn when nobody does anything");
    BOOST_TEST(deliveries == 0U);

    Timed walk;
    Timed turns;
    deliveries = 0;
    for (int i = 0; i < 30; ++i)
    {
        now += 1s;
        walk([&] {
            for (Guid guid = 1; guid <= crowd; ++guid)
                move(guid, static_cast<float>(guid % 25) + static_cast<float>(i % 2) * 11); // far enough to look again
        });
        turns([&] { world.turn(now += 100ms); });
    }
    walk.say("one movement of each, told to the 499 others");
    turns.say("the turn after it, when each looks again");
    BOOST_TEST(deliveries > std::size_t{crowd} * (crowd - 1) * 30);

    Timed changes;
    for (int i = 0; i < 30; ++i)
    {
        for (Guid guid = 1; guid <= crowd; ++guid)
            world.set_guild(guid, static_cast<std::uint32_t>(1 + i % 2), 0);
        changes([&] { world.turn(now += 100ms); });
    }
    changes.say("a turn when a value of each changed, told to all");

    Timed talk;
    auto const line = client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = "Hello"}).value();
    for (Guid guid = 1; guid <= crowd; ++guid)
        talk([&] { world.packet(guid, client::wire(Opcode::CMSG_MESSAGECHAT).value(), line, now); });
    talk.say("a line said, heard by all");
}
