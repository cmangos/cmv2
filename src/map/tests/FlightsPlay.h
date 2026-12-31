// SPDX-License-Identifier: MIT
// Where taxis fly: four masters invented here, the last on another map.
#pragma once

#include "map/tests/SpellsPlay.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Objects.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/Taxi.h"
#include "gamedata/Flights.h"
#include "map/world/Flights.h"
#include "map/world/FlightMasters.h"

namespace cm::map::test
{

inline constexpr std::uint32_t stormwind = 2; // where the players of the tests stand; each next one 600 yards farther
inline constexpr std::uint32_t westfall = 4;
inline constexpr std::uint32_t darkshire = 12;
inline constexpr std::uint32_t ashenvale = 28; // on the map 1
inline constexpr std::uint32_t of_the_horde = 23;
inline constexpr std::uint32_t alone = 5; // no path goes there

namespace id
{
inline constexpr std::uint32_t ends_on_a_mount = 61'200; // more strength, until then
inline constexpr std::uint32_t frightens = 61'201;
} // namespace id

inline Magic with_an_end(Expansion version)
{
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    all.push_back(*std::ranges::find(all, id::fortitude, &gamedata::Spell::id));
    all.back().id = id::ends_on_a_mount;
    all.back().aura_interrupt_flags = 0x20000;
    auto& fear = all.emplace_back(*std::ranges::find(all, id::fortitude, &gamedata::Spell::id));
    fear.id = id::frightens;
    fear.effect_aura = {7, 0, 0};
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

inline gamedata::Flights small_flights()
{
    constexpr std::uint32_t gryphon = 541;
    constexpr std::uint32_t wind_rider = 2224;
    auto const at = [](float x, float y, float z) { return movement::Point{home_x + x, home_y + y, home_z + z}; };
    auto const there = [&](float x, float y, float z) { return gamedata::FlightPoint{0, at(x, y, z)}; };
    std::vector<gamedata::FlightNode> const nodes{{stormwind, 0, at(0, 0, 0), 0, gryphon}, {westfall, 0, at(600, 0, 0), 0, gryphon}, {darkshire, 0, at(1200, 0, 0), wind_rider, gryphon},
        {ashenvale, 1, {100, 200, 30}, 0, gryphon}, {of_the_horde, 0, at(20, 0, 0), wind_rider, 0}, {alone, 0, at(0, 3000, 0), 0, gryphon}};
    auto const path = [](std::uint32_t id, std::uint32_t from, std::uint32_t to, std::uint32_t price, std::vector<gamedata::FlightPoint> points) {
        return gamedata::FlightPath{.id = id, .from = from, .to = to, .price = price, .points = std::move(points)};
    };
    return gamedata::Flights{nodes, {
        path(20'001, stormwind, westfall, 110, {there(0, 0, 5), there(10, 0, 15), there(100, 0, 60), there(300, 0, 60), there(500, 0, 60), there(590, 0, 20), there(600, 0, 1)}),
        path(20'002, westfall, darkshire, 630, {there(600, 0, 1), there(610, 0, 15), there(700, 0, 60), there(900, 50, 60), there(1100, 0, 60), there(1190, 0, 20), there(1200, 0, 1)}),
        path(20'003, darkshire, ashenvale, 23, {there(1200, 0, 1), there(1200, 30, 20), there(1200, 300, 80), {1, {300, 200, 90}}, {1, {200, 200, 60}}, {1, {100, 200, 31}}}),
        path(20'004, westfall, stormwind, 50, {there(600, 0, 1), there(300, 0, 60), there(0, 0, 1)}),
    }};
}

class Flying : public Play
{
public:
    explicit Flying(Expansion given) : Play(given)
    {
        using gamedata::Places;
        std::vector<Places::Named> named;
        auto const flights = small_flights();
        for (auto const& [id, name] : {std::pair{stormwind, "Stormwind, Elwynn"}, std::pair{westfall, "Sentinel Hill, Westfall"}, std::pair{darkshire, "Darkshire, Duskwood"},
                 std::pair{ashenvale, "Astranaar, Ashenvale"}, std::pair{of_the_horde, "Sun Rock, Elwynn"}, std::pair{alone, "Stormreach, Highlands"}})
        {
            auto const& node = *flights.node(id);
            named.push_back({.name = name, .map = node.map, .x = node.at.x, .y = node.at.y, .z = node.at.z, .flight_master = true});
        }
        named.push_back({.name = "Raven Hill, Duskwood", .map = 0, .x = home_x, .y = home_y, .z = home_z, .flight_master = false});
        shared_tables->set_places(version, Places{{{0, {.kind = Places::Kind::world}}, {1, {.kind = Places::Kind::world}}}, std::move(named)});
        shared_tables->set_flights(version, flights);
        shared_tables->set_magic(version, with_an_end(version));
        keep_flights();
    }
    // As if the store had tables for what a flight leaves.
    void keep_flights() { world::shared_of(*world).rules.flights_kept = true; }
    void arrive(Guid guid, float x = home_x, std::int64_t money = 10'000, std::vector<std::uint32_t> const& spells = {})
    {
        auto who = character(guid, priest, spells, 10, x);
        who.progress.money = money;
        who.progress.played_total = 100; // the film of its race is over
        who.progress.health = 100;
        who.rows.character_sheet->outfit_given = true;
        enter(std::move(who));
    }
    // As a player: nothing a game master may do besides.
    void demote(Guid guid) { world->set_account(guid, {.account = 40 + guid, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now); }
    [[nodiscard]] world::Place place(Guid guid) { return map(guid).place(entity(guid)); }
    [[nodiscard]] float gone(Guid guid) { return place(guid).x - home_x; }
    [[nodiscard]] bool flies(Guid guid) { return world::is_flying(map(guid), entity(guid)); }
    [[nodiscard]] std::int64_t money(Guid guid) { return state(guid).progress.money; }
    [[nodiscard]] std::vector<client::UnitMove> ways(Guid seen_by) const
    {
        std::vector<client::UnitMove> out;
        for (auto const& body : heard(seen_by, Opcode::SMSG_MONSTER_MOVE))
            out.push_back(client::read_unit_move(body).value());
        return out;
    }
    [[nodiscard]] std::vector<int> control(Guid guid) const
    {
        std::vector<int> out;
        for (auto const& body : heard(guid, Opcode::SMSG_CLIENT_CONTROL_UPDATE))
            out.push_back(client::read_client_control(body).value().allowed ? 1 : 0);
        return out;
    }
    void land(Guid guid)
    {
        auto const order = client::read_teleport(heard(guid, Opcode::MSG_MOVE_TELEPORT_ACK).back()).value().order;
        say(guid, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(order, 5000));
    }
    // "1:4 2:12", the steps and the nodes that are kept.
    [[nodiscard]] static std::string path(Character const& who)
    {
        std::string out;
        for (auto const& row : who.rows.character_taxi_path)
            out += std::format("{}{}:{}", out.empty() ? "" : " ", row.step, row.node_id);
        return out;
    }
    // What `viewer` was told as `whose` came into its sight.
    [[nodiscard]] std::optional<client::CreatedObject> created(Guid viewer, std::uint64_t whose) const
    {
        std::optional<client::CreatedObject> out;
        for (auto const& body : heard(viewer, Opcode::SMSG_UPDATE_OBJECT))
            if (!client::read_values_update(body))
                if (auto all = client::read_create_objects(body))
                    for (auto& one : *all)
                        if (one.guid == whose)
                            out = std::move(one);
        return out;
    }
};

// Goes back to where it was: another process, with what was kept of it.
inline void come_back(Flying& play, Guid guid)
{
    auto who = play.state(guid);
    play.world->remove(guid);
    play.turn(30);
    play.told.clear();
    play.enter(std::move(who));
}

} // namespace cm::map::test
