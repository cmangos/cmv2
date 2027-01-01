// SPDX-License-Identifier: MIT
// Falling slowly, walking on the water, floating: what its client is ordered, what the others are told, and what a fall then costs.
#include "map/tests/DeathPlay.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t feather = 62100;  // 15 s
constexpr std::uint32_t levitate = 62101; // 6 s: falls slowly, floats, walks on the water
constexpr std::uint32_t barkskin = 62102; // no blow of this world

} // namespace

namespace cm::map::test
{

struct Falls : Deaths
{
    explicit Falls(Expansion given) : Deaths(given)
    {
        constexpr std::uint8_t itself = 1;
        auto magic = small_magic(version);
        auto const before = magic.spells.client.rows();
        std::vector<gamedata::Spell> all{before.begin(), before.end()};
        auto const make = [&](std::uint32_t number, std::uint8_t lasts, std::initializer_list<Effect> effects) {
            auto& out = all.emplace_back(spell(number, "Of The Test"));
            for (auto const& one : effects)
                add(out, one);
            out.duration_index = lasts;
            out.start_recovery_time = 0;
            out.start_recovery_category = 0;
        };
        make(feather, 8, {{.effect = 6, .target = itself, .aura = 105}});
        make(levitate, 32, {{.effect = 6, .target = itself, .aura = 105}, {.effect = 6, .target = itself, .aura = 106}, {.effect = 6, .target = itself, .aura = 104}});
        make(barkskin, 8, {{.effect = 6, .target = itself, .aura = 39, .misc = 1}});
        magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
        magic.spells.index();
        shared_tables->set_magic(version, std::move(magic));
        open();
        enter(1, priest, {feather, levitate, barkskin}, 30);
        enter(2, priest, {}, 30, home_x + 5);
        turn(2);
        told.clear();
    }
    // What it was told of these, in its order: "+water +feather +float", "-feather".
    std::string orders()
    {
        static constexpr std::array words{std::pair{Opcode::SMSG_MOVE_WATER_WALK, "+water"}, std::pair{Opcode::SMSG_MOVE_LAND_WALK, "-water"}, std::pair{Opcode::SMSG_MOVE_FEATHER_FALL, "+feather"},
            std::pair{Opcode::SMSG_MOVE_NORMAL_FALL, "-feather"}, std::pair{Opcode::SMSG_MOVE_SET_HOVER, "+float"}, std::pair{Opcode::SMSG_MOVE_UNSET_HOVER, "-float"}, std::pair{Opcode::SMSG_SPELL_START, "start"}};
        std::string out;
        for (auto const& one : told)
            if (auto const word = std::ranges::find(words, one.opcode, &decltype(words)::value_type::first); word != words.end() && one.session == 101)
            {
                out += (out.empty() ? "" : " ") + std::string{word->second};
                if (one.opcode != Opcode::SMSG_SPELL_START)
                    counters.push_back(client::read_move_order(one.body).value().counter);
            }
        told.clear();
        return out;
    }
    void obeys(Opcode opcode, std::uint32_t flags, float z = home_z)
    {
        client::MoveOrderAck said{.guid = 1, .counter = counters.empty() ? 0 : counters.back(), .movement = client::MovementInfo{}};
        said.movement->flags = flags;
        said.movement->time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        said.movement->x = home_x;
        said.movement->y = home_y;
        said.movement->z = z;
        auto body = client::write_move_order_ack(said);
        body.insert(body.end(), {0, 0, 0x80, 0x3F});
        say(1, opcode, body);
        turn(2);
    }
    void step(float z, std::uint32_t flags, Opcode opcode)
    {
        client::MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = home_x;
        info.y = home_y;
        info.z = z;
        say(1, opcode, client::write_movement(info, 1));
        turn();
    }
    // How its movement is for one who comes now.
    std::uint32_t seen_as(Guid who)
    {
        told.clear();
        enter(who, priest, {}, 30, home_x + 8);
        turn(2);
        for (auto const& update : heard(who, Opcode::SMSG_UPDATE_OBJECT))
            if (auto const blocks = client::read_update_blocks(update))
                for (auto const& one : blocks->created)
                    if (one.guid == 1)
                        return one.motion.flags;
        return ~0U;
    }

    std::vector<std::uint32_t> counters{};
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(ways_to_move)

// The water, then the fall, then the height, whatever the order of its effects; before the spell itself. The others hear of it when it obeys.
BOOST_DATA_TEST_CASE(it_floats, each_version, version)
{
    Falls play{version};
    play.cast(1, levitate);
    play.turn();
    BOOST_TEST(play.orders() == "+water +feather +float start");
    BOOST_TEST(play.counters == (std::vector{play.counters.at(0), play.counters.at(0) + 1, play.counters.at(0) + 2}), one_after_the_other);
    play.obeys(Opcode::CMSG_MOVE_WATER_WALK_ACK, f::water_walking);
    play.obeys(Opcode::CMSG_MOVE_FEATHER_FALL_ACK, f::water_walking | f::safe_fall);
    play.obeys(Opcode::CMSG_MOVE_HOVER_ACK, f::water_walking | f::safe_fall | f::hover);
    for (auto const opcode : {Opcode::MSG_MOVE_WATER_WALK, Opcode::MSG_MOVE_FEATHER_FALL, Opcode::MSG_MOVE_HOVER})
    {
        BOOST_TEST(play.heard(2, opcode).size() == 1U);
        BOOST_TEST(play.heard(1, opcode).empty());
    }
    BOOST_TEST(play.seen_as(3) == (f::water_walking | f::safe_fall | f::hover));
    // Set down elsewhere, it floats all the same.
    play.type(1, std::format(".go {} {} {}", home_x + 1, home_y, home_z));
    play.land(1);
    BOOST_TEST(play.seen_as(4) == (f::water_walking | f::safe_fall | f::hover));
    play.told.clear();
    play.wait(6s);
    BOOST_TEST(play.orders() == "-water -feather -float");
    play.obeys(Opcode::CMSG_MOVE_WATER_WALK_ACK, f::safe_fall | f::hover);
    play.obeys(Opcode::CMSG_MOVE_FEATHER_FALL_ACK, f::hover);
    play.obeys(Opcode::CMSG_MOVE_HOVER_ACK, 0);
    BOOST_TEST(play.seen_as(5) == 0U);
}

BOOST_DATA_TEST_CASE(the_last_that_gives_it_takes_it_away, each_version, version)
{
    Falls play{version};
    play.cast(1, feather);
    play.turn();
    BOOST_TEST(play.orders() == "+feather start");
    play.cast(1, levitate);
    play.turn();
    BOOST_TEST(play.orders() == "+water +float start");
    play.wait(6s);
    BOOST_TEST(play.orders() == "-water -float");
    // Another map: its client forgot.
    play.type(1, ".go 100 200 30 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(play.orders() == "+feather start"); // the light of who comes
    play.type(1, ".die");
    play.turn();
    BOOST_TEST(play.orders() == "-feather");
}

// Nothing when it lands with it; when it ends on the way, what is left of the fall, from there.
BOOST_DATA_TEST_CASE(what_a_fall_costs, each_version, version)
{
    Falls play{version};
    auto const costs = [&] { return play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).size(); };
    play.cast(1, feather);
    play.fall(1, 300);
    BOOST_TEST(costs() == 0U);
    for (float const left : {10.0F, 30.0F})
    {
        play.told.clear();
        play.cast(1, feather);
        play.step(home_z + 300, 0, Opcode::MSG_MOVE_HEARTBEAT);
        play.step(home_z + 300, f::falling | f::safe_fall, Opcode::MSG_MOVE_JUMP);
        play.step(home_z + left, f::falling | f::falling_far | f::safe_fall, Opcode::MSG_MOVE_HEARTBEAT);
        play.cancel(1, Opcode::CMSG_CANCEL_AURA, feather);
        play.step(home_z, 0, Opcode::MSG_MOVE_FALL_LAND); // its client may say it before it obeyed
        BOOST_TEST(costs() == (left > 14.57F ? 1U : 0U), left);
        BOOST_TEST((play.life(1) == Life::alive));
    }
    play.told.clear();
    play.cast(1, barkskin);
    play.fall(1, 300);
    BOOST_TEST(costs() == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
