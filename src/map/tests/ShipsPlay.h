// SPDX-License-Identifier: MIT
// Where a ship sails: invented here, from beside the players of the tests, on the map 0, to the map 1 and back.
#pragma once

#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Duels.h"
#include "game/client/packets/Inventory.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Movement.h"
#include "game/client/packets/Objects.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/Transfer.h"
#include "game/client/packets/WorldInfo.h"
#include "map/world/Aboard.h"
#include "map/world/Bodies.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Reaching.h"
#include "map/world/Sight.h"
#include "map/world/Transports.h"
#include "map/world/Travel.h"
#include "rules/Game.h"

namespace cm::map::test
{

inline constexpr std::uint32_t swift = 900; // the ship
inline constexpr std::uint32_t slow = 901;  // another one, 700 yards from there: it goes up, and round
inline constexpr float there_x = 1000;      // the quay of the map 1
inline constexpr float there_y = 500;
inline constexpr float deck = 10; // above the middle of the ship

class Sailors : public Play
{
public:
    explicit Sailors(Expansion given) : Play(given)
    {
        using gamedata::Places;
        shared_tables->set_places(version, Places{{{0, {.kind = Places::Kind::world}}, {1, {.kind = Places::Kind::world}}, {2, {.kind = Places::Kind::world}}},
            {{.name = "Menethil, Wetlands", .map = 0, .x = home_x, .y = home_y, .z = home_z, .flight_master = true}, {.name = "Theramore, Dustwallow", .map = 1, .x = there_x, .y = there_y, .z = 0, .flight_master = true}}});
        shared_tables->set_graveyards(version, gamedata::Graveyards{{{.id = 1, .map = 0, .x = home_x + 200, .y = home_y, .z = home_z}}});
        auto const node = [](std::uint32_t map, float x, float y, float z, std::uint32_t seconds = 0) {
            return movement::ShipNode{.map = map, .at = {x, y, z}, .leaps = false, .stops = seconds != 0, .wait_ms = seconds * 1000};
        };
        auto const here = [&](float x, std::uint32_t seconds = 0) { return node(0, home_x + x, home_y, home_z - deck, seconds); };
        auto const up = [&](float x, float z, std::uint32_t seconds = 0) { return node(0, home_x + x, home_y, home_z - deck + z, seconds); };
        auto const there = [&](float y, std::uint32_t seconds = 0) { return node(1, there_x, there_y + y, 0, seconds); };
        shared_tables->set_transports(version, gamedata::Transports{{{90, {here(-100), here(-50), here(0, 20), here(100), here(300), here(400), there(-300), there(-200), there(0, 30), there(100), there(200)}},
            {91, {up(700, 0), up(700, 0, 5), up(750, 0), up(800, 60), up(850, 60), up(900, 60)}}}});
        sail({{swift, {.path = 90, .speed = 10, .acceleration = 10, .display = 3015, .rocks = 1, .name = "Ship (The Swift)"}},
            {slow, {.path = 91, .speed = 5, .acceleration = 5, .display = 3031, .rocks = 0, .name = "Zeppelin (The Slow)"}}});
        now += std::chrono::milliseconds{(2 * period()) - (ms() % period()) + moored_at + 1000}; // it is at the quay for 19 seconds more
        world->give_corpse_numbers(501, 600);
    }
    void sail(gamedata::ShipKinds ships)
    {
        auto game = std::make_shared<rules::Game>(rules::original_game(version));
        game->ships = std::move(ships);
        game->rules = world::shared_of(*world).game;
        world->set_game(std::move(game));
    }
    void rule(rules::Rule which, double value)
    {
        auto rules = world::shared_of(*world).game;
        BOOST_REQUIRE(rules.set(which, value));
        world->set_rules(rules);
    }
    [[nodiscard]] std::uint32_t ms() const { return world::MapCopy::ms_at(now); }
    [[nodiscard]] world::Ship const& ship(std::uint32_t entry = swift)
    {
        return **std::ranges::find(world::fleet_of(world::shared_of(*world)).ships, entry, [](auto const& one) { return one->entry; });
    }
    [[nodiscard]] std::uint32_t period() { return ship().path.period_ms(); }
    [[nodiscard]] world::Place of_ship() { return world::place_of(ship().path.at(ms())); }
    [[nodiscard]] std::uint64_t guid() { return ship().guid; }

    void arrive(Guid guid, float x = home_x, std::vector<std::uint32_t> const& spells = {}, std::uint32_t map = 0)
    {
        auto who = character(guid, priest, spells, 10, x);
        who.place.map_id = static_cast<std::int32_t>(map);
        if (map == 1)
        {
            who.place.pos_y = there_y;
            who.place.pos_z = deck;
        }
        who.progress.played_total = 100;
        who.progress.health = 100;
        who.rows.character_sheet->outfit_given = true;
        enter(std::move(who));
    }
    // It says it is there on the ship: `flags` besides that.
    void aboard(Guid guid, world::Place const& on, std::uint32_t flags = 0, Opcode opcode = Opcode::MSG_MOVE_HEARTBEAT, std::uint64_t what = 0)
    {
        auto const in_the_world = world::carried(of_ship(), on);
        client::MovementInfo info;
        info.flags = flags | client::move_flag::on_transport;
        info.time = ms();
        info.x = in_the_world.x;
        info.y = in_the_world.y;
        info.z = in_the_world.z;
        info.orientation = in_the_world.orientation;
        info.transport = {.guid = what == 0 ? this->guid() : what, .x = on.x, .y = on.y, .z = on.z, .orientation = on.orientation, .time = ms()};
        say(guid, opcode, client::write_movement(info, guid));
    }
    // As its client says it: a word of its own since 2.4.3.
    void board(Guid guid, world::Place const& on) { aboard(guid, on, 0, version == Expansion::classic ? Opcode::MSG_MOVE_HEARTBEAT : Opcode::CMSG_MOVE_CHNG_TRANSPORT); }
    void step_off(Guid guid, float x)
    {
        client::MovementInfo info;
        info.time = ms();
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        if (version != Expansion::classic) // the flag still, and nothing that carries it
        {
            info.flags = client::move_flag::on_transport;
            info.transport = {.guid = 0, .x = info.x, .y = info.y, .z = info.z, .orientation = 0, .time = ms()};
        }
        say(guid, version == Expansion::classic ? Opcode::MSG_MOVE_HEARTBEAT : Opcode::CMSG_MOVE_CHNG_TRANSPORT, client::write_movement(info, guid));
    }
    void until(std::uint32_t path_ms) // the next time
    {
        auto left = static_cast<std::int64_t>(path_ms) - static_cast<std::int64_t>(ms() % period());
        for (left += left < 0 ? static_cast<std::int64_t>(period()) : 0; left > 0; left -= 100)
            turn();
    }
    [[nodiscard]] std::uint32_t leaves_the_map() { return ship().path.leg(0).end_ms; }
    void ready(Guid guid) { say(guid, Opcode::MSG_MOVE_WORLDPORT_ACK); }

    [[nodiscard]] world::Place place(Guid guid) { return map(guid).place(entity(guid)); }
    [[nodiscard]] bool sees(Guid viewer, std::uint64_t what) { return world::contains(map(viewer).registry().get<world::Sight>(entity(viewer)).seen, what); }
    [[nodiscard]] bool is_aboard(Guid guid) { return world::is_aboard(map(guid), entity(guid)); }
    [[nodiscard]] std::uint32_t map_of(Guid guid) { return map(guid).key().map; }
    // The updates that create something, whole: a head that is wrong about the transports makes them fail.
    [[nodiscard]] std::vector<client::UpdateBlocks> updates(Guid viewer) const
    {
        std::vector<client::UpdateBlocks> out;
        for (auto const& body : heard(viewer, Opcode::SMSG_UPDATE_OBJECT))
            if (!client::read_values_update(body))
            {
                auto read = client::read_update_blocks(body);
                BOOST_REQUIRE_MESSAGE(read, (read ? "" : read.error()));
                out.push_back(std::move(*read));
            }
        return out;
    }
    // The last time; what it came after, in the same update.
    [[nodiscard]] std::optional<client::CreatedObject> created(Guid viewer, std::uint64_t whose, std::vector<std::uint64_t>* before = nullptr) const
    {
        std::optional<client::CreatedObject> out;
        for (auto const& update : updates(viewer))
        {
            std::vector<std::uint64_t> earlier;
            for (auto const& one : update.created)
            {
                if (one.guid == whose)
                {
                    out = one;
                    if (before != nullptr)
                        *before = earlier;
                }
                earlier.push_back(one.guid);
            }
        }
        return out;
    }
    // Everything `viewer` was told since `told` was cleared, in its order: nobody that rides a ship it does not know.
    void check_its_passengers(Guid viewer, bool knows_it)
    {
        for (auto const& one : told)
        {
            if (one.session != 100 + viewer)
                continue;
            if (one.opcode == Opcode::SMSG_NEW_WORLD)
                knows_it = false;
            else if (one.opcode == Opcode::SMSG_DESTROY_OBJECT && one.body == client::write_destroy_object(guid()))
                knows_it = false;
            else if (one.opcode == Opcode::SMSG_UPDATE_OBJECT)
            {
                if (client::read_values_update(one.body))
                    continue;
                auto const read = client::read_update_blocks(one.body).value();
                knows_it = knows_it && !std::ranges::contains(read.out_of_range, guid());
                for (auto const& block : read.created)
                {
                    knows_it = knows_it || block.guid == guid();
                    BOOST_TEST((knows_it || block.motion.transport.guid == 0));
                }
            }
            else if (auto const moved = client::to_string(one.opcode).starts_with("MSG_MOVE_") ? client::read_moved(one.body) : cm::unexpected(std::string{}))
                BOOST_TEST((knows_it || moved->movement.transport.guid == 0));
        }
    }

    static constexpr std::uint32_t moored_at = 5500; // 50 yards at 10, that it slows down at the end of
};

} // namespace cm::map::test
