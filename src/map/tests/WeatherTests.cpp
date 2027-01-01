// SPDX-License-Identifier: MIT
// The weather: how it goes, whom it is told to, when, and what a game master makes of it.
#define BOOST_TEST_MODULE map_weather
#include <boost/test/included/unit_test.hpp>

#include "map/World.h"
#include "map/world/Shared.h"
#include "map/world/Weather.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "terrain/TerrainFile.h"

#include <cm/bytes/Writer.h>

#include <cm/paths/Paths.h>

#include <boost/test/data/monomorphic.hpp>
#include <boost/test/data/test_case.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <random>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::map;
using namespace cm::map::world;
using namespace std::chrono_literals;
using client::Opcode;
using client::Weather;
using link::Expansion;
using rules::Climate;
using rules::Season;

namespace cm::link
{

static std::ostream& boost_test_print_type(std::ostream& to, Expansion version)
{
    return to << to_string(version);
}

} // namespace cm::link

namespace
{

auto const each_version = boost::unit_test::data::make(std::array{Expansion::classic, Expansion::tbc, Expansion::wotlk});
constexpr float home_x = -8949.95F;
constexpr float home_y = -132.493F;
constexpr float home_z = 83.5312F;
constexpr std::uint32_t elwynn = 12;
constexpr std::uint32_t goldshire = 87; // in Elwynn
constexpr std::uint32_t westfall = 40;
constexpr std::uint32_t durotar = 14;
constexpr std::uint32_t tram = 369;
constexpr std::uint32_t tram_zone = 2257;
constexpr float to_goldshire = 100; // yards from home

Climate always(std::uint32_t state) { return {.state = state, .chances = {100, 100, 100, 100}}; }
Climate often(std::uint32_t state, double chance) { return {.state = state, .chances = {chance, chance, chance, chance}}; }

// Elwynn, and Goldshire from 60 yards on.
terrain::Terrains two_areas(Expansion version)
{
    terrain::Tile tile;
    tile.areas.fill(elwynn);
    for (float x = 70; x < 170; x += 5)
        tile.areas.at(terrain::chunk_in_tile(terrain::chunk_of(home_x + x, home_y).value())) = goldshire;
    terrain::TerrainFile file{version, 0};
    auto const chunk = terrain::chunk_of(home_x, home_y).value();
    file.tile(terrain::tile_row(chunk), terrain::tile_column(chunk), encode(tile));
    terrain::Terrains out;
    out.add(0, terrain::Terrain::parse(file.bytes({{goldshire, elwynn}}), version, 0).value());
    return out;
}

using Packets = std::vector<std::string>; // in hexadecimal
std::string shown(Bytes const& body)
{
    std::string out;
    for (auto const byte : body)
        out += std::format("{:02x}", byte);
    return out;
}
std::string at_once(Weather const& one) { return shown(client::write_weather(one, true)); }
std::string smoothly(Weather const& one) { return shown(client::write_weather(one, false)); }

struct Told
{
    std::uint64_t session = 0;
    Opcode opcode{};
    Bytes body;
};

class Play
{
public:
    explicit Play(Expansion given, bool with_terrain = false) : version(given), scope(given), game(rules::original_game(given))
    {
        using Places = gamedata::Places;
        auto tables = std::make_shared<Tables>();
        tables->set_places(version, Places{{{0, {.kind = Places::Kind::world}}, {1, {.kind = Places::Kind::world}}, {tram, {.kind = Places::Kind::world, .zone = tram_zone}}}, {}});
        if (with_terrain)
            tables->set_terrain(version, two_areas(version));
        world = std::make_unique<World>(version, tables, log,
            World::Handlers{.send =
                                [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    for (auto const session : to)
                                        told.push_back({session, opcode, body});
                                },
                .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}},
            WorldRules{.margin = 0ms});
        game.climates.clear();
        auto& weathers = shared().weathers;
        weathers.roll = [this] { return dice; };
        weathers.season = [this] { return season; };
    }
    [[nodiscard]] Shared& shared() { return shared_of(*world); }
    void set(std::uint32_t area, Climate const& climate) { game.climates[area] = climate; give(); }
    void set(rules::Rule rule, double value) { BOOST_REQUIRE(game.rules.set(rule, value)); give(); }
    void give() { world->set_game(std::make_shared<rules::Game const>(game)); }

    void enter(Guid guid, float x = home_x, std::uint32_t zone = elwynn, std::uint8_t security = 2)
    {
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player" + std::string(1, static_cast<char>('a' + guid % 26));
        who.identity.race = 1;
        who.identity.class_id = 1;
        who.place.zone_id = static_cast<std::int32_t>(zone);
        who.place.pos_x = x;
        who.place.pos_y = home_y;
        who.place.pos_z = home_z;
        who.rows.character_sheet.emplace().outfit_given = true;
        BOOST_REQUIRE(world->enter(100 + guid, who, {.account = 40 + guid, .security = security, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
    }
    void say(Guid guid, Opcode opcode, Bytes const& body = {}) { world->packet(guid, client::wire(opcode).value(), body, now); }
    void zone(Guid guid, std::uint32_t which)
    {
        bytes::Writer w{4};
        w.u32(which);
        say(guid, Opcode::CMSG_ZONEUPDATE, std::move(w).take());
    }
    void type(Guid guid, std::string const& line)
    {
        say(guid, Opcode::CMSG_MESSAGECHAT,
            client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = line}).value());
    }
    void walk(Guid guid, float x)
    {
        client::MovementInfo info;
        info.time = ++client_ms;
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        say(guid, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, guid));
    }
    void land(Guid guid)
    {
        auto const order = client::read_teleport(bodies(guid, Opcode::MSG_MOVE_TELEPORT_ACK).back()).value().order;
        say(guid, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(order, 5000));
    }
    void wait(Clock::duration time, Clock::duration step = 100ms)
    {
        for (auto const until = now + time; now < until;)
            world->turn(now += step);
    }

    [[nodiscard]] std::vector<Bytes> bodies(Guid guid, Opcode opcode) const
    {
        std::vector<Bytes> out;
        for (auto const& one : told)
            if (one.session == 100 + guid && one.opcode == opcode)
                out.push_back(one.body);
        return out;
    }
    // What it was told of the weather since the last time this was asked.
    Packets weather(Guid guid)
    {
        Packets out;
        for (auto const& body : bodies(guid, Opcode::SMSG_WEATHER))
            out.push_back(shown(body));
        std::erase_if(told, [&](Told const& one) { return one.session == 100 + guid && one.opcode == Opcode::SMSG_WEATHER; });
        return out;
    }
    // What the first is told when the weather of the place may change, the dice being on that; the second is told the same.
    Packets next(double on)
    {
        dice = on;
        wait(30min, 1s);
        dice = 0.99;
        auto const out = weather(1);
        BOOST_TEST(weather(2) == out, boost::test_tools::per_element());
        return out;
    }
    std::vector<std::string> lines(Guid guid)
    {
        std::vector<std::string> out;
        for (auto const& body : bodies(guid, Opcode::SMSG_MESSAGECHAT))
            out.emplace_back(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, body).value().text);
        std::erase_if(told, [&](Told const& one) { return one.session == 100 + guid && one.opcode == Opcode::SMSG_MESSAGECHAT; });
        return out;
    }

    Expansion version;
    client::VersionOf scope;
    cm::log::Log log;
    rules::Game game;
    double dice = 0.99; // on it: fine stays fine, bad stays as it is
    Season season = Season::spring;
    std::uint32_t client_ms = 1000;
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    std::vector<Told> told;
};

} // namespace

BOOST_AUTO_TEST_SUITE(how_it_goes)

// It is what it is for as much of the time as it should: that share of the time stays the same, whatever it was, from one change to the next.
BOOST_AUTO_TEST_CASE(so_much_of_the_time)
{
    auto const ruled = [](double better, double worse) {
        rules::Rules rules;
        BOOST_TEST((rules.set(rules::Rule::weather_gets_better, better) && rules.set(rules::Rule::weather_gets_worse, worse)));
        return turns_of(rules);
    };
    BOOST_TEST((turns_of({}).better == Turns{}.better && turns_of({}).worse == Turns{}.worse));
    for (auto const& turns : {Turns{}, ruled(10, 5), ruled(5, 40), ruled(50, 0), ruled(80, 100), ruled(100, 100)})
    for (auto const share : {0.01, 0.05, 0.15, 0.5, 0.75, 0.9, 0.99})
        for (std::size_t degrees = 1; degrees <= 4; ++degrees)
        {
            constexpr int parts = 20'000;
            std::vector<double> at(degrees + 1);
            for (int i = 0; i < parts; ++i)
                at.at(any_degree(share, degrees, (i + 0.5) / parts, turns)) += 1.0 / parts;
            BOOST_TEST(std::fabs(1 - at.at(0) - share) < 0.001);
            std::vector<double> after(degrees + 1);
            for (std::size_t from = 0; from <= degrees; ++from)
                for (int i = 0; i < parts; ++i)
                {
                    auto const to = next_degree(from, share, degrees, (i + 0.5) / parts, turns);
                    BOOST_REQUIRE((to <= degrees && (to > from ? to - from : from - to) <= 1)); // one at a time
                    after.at(to) += at.at(from) / parts;
                }
            for (std::size_t i = 0; i <= degrees; ++i)
                BOOST_TEST(std::fabs(after.at(i) - at.at(i)) < 0.001, "share " << share << ", " << degrees << " degrees, degree " << i);
        }
    BOOST_TEST(next_degree(0, 0, 4, 0) == 0U);
    BOOST_TEST(next_degree(1, 0, 4, 0.99) == 0U); // it ends
    BOOST_TEST(next_degree(0, 1, 4, 0.99) == 1U);
    BOOST_TEST(next_degree(1, 1, 4, 0) == 2U); // it never does
    BOOST_TEST(next_degree(1, 1, 1, 0) == 1U);
}

// A thousand days of a place where it is to rain 15 % of the time, looked at every half hour; then of the same one, looked at now and then.
BOOST_AUTO_TEST_CASE(a_thousand_days)
{
    for (auto const every : {30min, 420min})
    {
        Play play{Expansion::wotlk};
        play.set(elwynn, often(2, 15));
        auto& shared = play.shared();
        shared.weathers.roll = [engine = std::mt19937{20'261'231}]() mutable { return static_cast<double>(engine()) / 4294967296.0; };
        int bad = 0;
        int all = 0;
        for (auto time = 0min; time < 1000 * 24h; time += every, ++all)
        {
            shared.now = play.now + time;
            bad += weather_of(shared, {elwynn, elwynn}) == Weather{} ? 0 : 1;
        }
        double const share = static_cast<double>(bad) / all;
        BOOST_TEST((share > 0.14 && share < 0.16), "it rained for " << share);
    }
}

BOOST_AUTO_TEST_CASE(the_seasons)
{
    using namespace std::chrono;
    auto const on = [](unsigned month, unsigned day) { return season_of(sys_days{year{2026} / month / day} + 12h); };
    BOOST_TEST((on(1, 1) == Season::winter && on(3, 18) == Season::winter && on(3, 22) == Season::spring && on(6, 19) == Season::spring));
    BOOST_TEST((on(6, 23) == Season::summer && on(9, 20) == Season::summer && on(9, 24) == Season::autumn && on(12, 19) == Season::autumn));
    BOOST_TEST((on(12, 23) == Season::winter && on(12, 31) == Season::winter && on(10, 5) == Season::autumn));
}

// The states of our table are of the clients it is for.
BOOST_DATA_TEST_CASE(its_client_has_all_of_ours, each_version, version)
{
    client::VersionOf const scope{version};
    auto const& climates = rules::original_game(version).climates;
    BOOST_TEST(!climates.empty());
    for (auto const& [area, climate] : climates)
    {
        BOOST_TEST(client::has_weather(climate.state), area);
        for (auto const state : degrees_of(climate.state))
            BOOST_TEST((client::has_weather(state) && client::weather_kind(state) != client::WeatherKind::fine && grade_of(state) > 0 && grade_of(state) <= 1), area);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(who_is_told)

BOOST_DATA_TEST_CASE(who_comes_in_under_the_rain, each_version, version)
{
    Play play{version};
    play.set(elwynn, always(3));
    play.enter(1);
    std::vector<Opcode> all;
    for (auto const& one : play.told)
        if (client::present(one.opcode))
            all.push_back(one.opcode);
    auto const at = std::ranges::find(all, Opcode::SMSG_WEATHER) - all.begin();
    BOOST_TEST_REQUIRE(static_cast<std::size_t>(at) < all.size());
    BOOST_TEST((all.at(static_cast<std::size_t>(at) - 1) == Opcode::SMSG_INIT_WORLD_STATES));
    BOOST_TEST((std::ranges::find(all, Opcode::SMSG_LOGIN_SETTIMESPEED) - all.begin() > at));
    BOOST_TEST(play.weather(1) == Packets{at_once({3, 0.5F})}, boost::test_tools::per_element());
    play.wait(1h, 1s);
    BOOST_TEST(play.weather(1).empty()); // once
}

BOOST_DATA_TEST_CASE(who_comes_in_when_it_is_fine_is_told_nothing, each_version, version)
{
    Play play{version};
    play.set(westfall, always(3));
    play.enter(1);
    play.wait(5s);
    BOOST_TEST(play.weather(1).empty());
}

// By its zone as its client says it, without the terrain.
BOOST_DATA_TEST_CASE(who_changes_zone_is_told_what_differs, each_version, version)
{
    Play play{version};
    play.set(westfall, always(3));
    play.set(elwynn, always(3));
    play.enter(1);
    play.wait(10s);
    play.weather(1);
    play.told.clear();
    play.zone(1, westfall);
    BOOST_TEST(play.bodies(1, Opcode::SMSG_INIT_WORLD_STATES).size() == 1U);
    play.wait(5s);
    BOOST_TEST(play.weather(1).empty()); // the same rain
    play.zone(1, durotar);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    play.zone(1, elwynn);
    BOOST_TEST(play.weather(1) == Packets{smoothly({3, 0.5F})}, boost::test_tools::per_element());
}

// The zone is the same, its client says nothing: the terrain knows.
BOOST_DATA_TEST_CASE(a_part_of_a_zone_has_its_own, each_version, version)
{
    Play play{version, true};
    play.set(elwynn, always(87));
    play.set(goldshire, Climate{}); // fine, in a zone that never is
    play.enter(1);
    play.enter(2);
    BOOST_TEST(play.weather(1) == Packets{at_once({87, 0.3F})}, boost::test_tools::per_element());
    play.weather(2);
    play.wait(10s);
    play.walk(1, home_x + to_goldshire);
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    play.walk(1, home_x);
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({87, 0.3F})}, boost::test_tools::per_element());
    BOOST_TEST(play.weather(2).empty());
    // What its client says of its zone does not matter there.
    play.zone(1, durotar);
    play.wait(1s);
    BOOST_TEST(play.weather(1).empty());
}

// Sent elsewhere on its map: at once, and not before it is there.
BOOST_DATA_TEST_CASE(who_is_sent_elsewhere, each_version, version)
{
    Play play{version, true};
    play.set(goldshire, always(5));
    play.enter(1);
    play.wait(10s);
    play.type(1, std::format(".go {} {} {}", home_x + to_goldshire, home_y, home_z));
    play.wait(3s);
    BOOST_TEST(play.weather(1).empty());
    play.land(1);
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{at_once({5, 1})}, boost::test_tools::per_element());
    play.wait(10s);
    play.walk(1, home_x);
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
}

// To another map: its client is at the fine weather there. Without the terrain, its zone is not known before it says it.
BOOST_DATA_TEST_CASE(who_goes_to_another_map, each_version, version)
{
    Play play{version};
    play.set(elwynn, always(3));
    play.set(durotar, always(4));
    play.set(tram_zone, always(5));
    play.enter(1);
    play.weather(1);
    play.type(1, ".go 100 200 30 1");
    play.wait(5s);
    BOOST_TEST(play.weather(1).empty());
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.wait(1s);
    BOOST_TEST(play.weather(1).empty()); // not that of Elwynn
    play.zone(1, durotar);
    BOOST_TEST(play.weather(1) == Packets{at_once({4, 0.75F})}, boost::test_tools::per_element());
    // A map that is one zone.
    play.type(1, std::format(".go 0 0 0 {}", tram));
    play.wait(1s);
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.weather(1) == Packets{at_once({5, 1})}, boost::test_tools::per_element());
}

// Where it stands: it begins, gets worse, better, ends; each is told to all who are there, and to nobody else.
BOOST_DATA_TEST_CASE(it_changes_where_they_are, each_version, version)
{
    Play play{version};
    play.set(elwynn, often(2, 20));
    play.enter(1);
    play.enter(2, home_x + 2000); // out of sight
    play.enter(3, home_x, durotar);
    BOOST_TEST(play.next(0.99).empty());
    BOOST_TEST(play.next(0) == Packets{smoothly({2, 0.25F})}, boost::test_tools::per_element());
    BOOST_TEST(play.next(0.4) == Packets{smoothly({3, 0.5F})}, boost::test_tools::per_element());
    BOOST_TEST(play.next(0.4) == Packets{smoothly({4, 0.75F})}, boost::test_tools::per_element());
    BOOST_TEST(play.next(0.4) == Packets{smoothly({5, 1})}, boost::test_tools::per_element());
    BOOST_TEST(play.next(0.4).empty()); // no worse than that
    BOOST_TEST(play.next(0) == Packets{smoothly({4, 0.75F})}, boost::test_tools::per_element());
    play.next(0);
    play.next(0);
    BOOST_TEST(play.next(0) == Packets{smoothly({})}, boost::test_tools::per_element());
    BOOST_TEST(play.weather(3).empty());
}

// The map is made again; its weather is that of the realm.
BOOST_DATA_TEST_CASE(it_stays_when_nobody_is_there, each_version, version)
{
    Play play{version};
    play.set(elwynn, often(2, 20));
    play.dice = 0; // at its first look, not fine
    play.enter(1);
    play.dice = 0.99;
    BOOST_TEST(play.weather(1) == Packets{at_once({2, 0.25F})}, boost::test_tools::per_element());
    play.world->remove(1);
    BOOST_TEST(play.shared().maps.empty());
    play.wait(2h, 1min);
    play.enter(2);
    BOOST_TEST(play.weather(2) == Packets{at_once({2, 0.25F})}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(what_is_wanted_otherwise)

BOOST_DATA_TEST_CASE(by_the_rules, each_version, version)
{
    Play play{version};
    play.set(elwynn, often(6, 50));
    play.set(westfall, always(4));
    play.dice = 0;
    play.enter(1);
    play.enter(2, home_x, westfall);
    play.dice = 0.99;
    BOOST_TEST(play.weather(1) == Packets{at_once({6, 0.5F})}, boost::test_tools::per_element());
    play.weather(2);
    play.wait(10s);
    // None: at once for all, but where it never ends.
    play.set(rules::Rule::weather_rate, 0);
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    BOOST_TEST(play.weather(2).empty());
    play.set(rules::Rule::weather_enabled, 0);
    play.wait(1s);
    BOOST_TEST(play.weather(2) == Packets{smoothly({})}, boost::test_tools::per_element());
    // Twice as much is all of the time: it may be lighter or heavier, never fine.
    play.set(rules::Rule::weather_enabled, 1);
    play.set(rules::Rule::weather_rate, 2);
    play.set(rules::Rule::weather_interval, 60);
    play.wait(2min, 1s);
    play.weather(1);
    play.dice = 0;
    play.wait(1h, 1s);
    auto const an_hour = play.weather(1);
    BOOST_TEST(an_hour.size() > 50U);
    BOOST_TEST(!std::ranges::contains(an_hour, smoothly({})));
    play.dice = 0.99;
    // The seasons.
    play.set(rules::Rule::weather_rate, 1);
    play.set(elwynn, {.state = 2, .chances = {0, 0, 0, 100}});
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    play.season = Season::winter;
    play.wait(1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({2, 0.25F})}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(by_a_game_master, each_version, version)
{
    Play play{version, true};
    play.set(goldshire, always(6));
    play.enter(1);
    play.enter(2, home_x + to_goldshire);
    play.enter(3, home_x + 5, elwynn, 0);
    play.wait(10s);
    play.weather(2);
    // For the whole zone, whatever its parts have; told at once to all of it, and it comes smoothly.
    play.type(1, ".weather rain 1 30");
    for (Guid const who : {1U, 2U, 3U})
        BOOST_TEST(play.weather(who) == Packets{smoothly({5, 1})}, boost::test_tools::per_element());
    play.wait(29min, 1s);
    BOOST_TEST(play.weather(1).empty());
    play.wait(1min + 1s, 1s);
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    BOOST_TEST(play.weather(2) == Packets{smoothly({6, 0.5F})}, boost::test_tools::per_element());
    // An hour, half as strong, unless it is said; the first letters are enough. Then it is as it was.
    play.type(1, ".wea sn");
    BOOST_TEST(play.weather(1) == Packets{smoothly({6, 0.5F})}, boost::test_tools::per_element());
    play.weather(2);
    play.wait(59min, 1s);
    BOOST_TEST(play.weather(1).empty());
    play.type(1, ".weather a");
    BOOST_TEST(play.weather(1) == Packets{smoothly({})}, boost::test_tools::per_element());
    play.type(1, ".weather sand 0.8");
    BOOST_TEST(play.weather(1) == Packets{smoothly({42, 0.8F})}, boost::test_tools::per_element());
    play.weather(2);
    play.type(1, ".weather clear 5");
    BOOST_TEST(play.weather(2) == Packets{smoothly({})}, boost::test_tools::per_element()); // where it always snows
    play.wait(5min + 1s, 1s);
    BOOST_TEST(play.weather(2) == Packets{smoothly({6, 0.5F})}, boost::test_tools::per_element());
    // Without the rule too.
    play.set(rules::Rule::weather_enabled, 0);
    play.type(1, ".weather rain 0.25");
    play.weather(2);
    BOOST_TEST(play.weather(1).back() == smoothly({2, 0.25F}));
}

BOOST_AUTO_TEST_CASE(what_it_says)
{
    using Texts = std::vector<std::string>;
    Play play{Expansion::wotlk};
    play.enter(1);
    play.enter(2, home_x, elwynn, 0);
    play.lines(1);
    play.type(1, ".weather");
    BOOST_TEST(play.lines(1) == (Texts{"Zone 12, area 12: fine.", "By itself, it is always fine here."}), boost::test_tools::per_element());
    play.set(elwynn, often(2, 15));
    play.type(1, ".weather");
    BOOST_TEST(play.lines(1) == (Texts{"Zone 12, area 12: fine.", "By itself, in spring: rain (2, 0.25) for 15 % of the time."}), boost::test_tools::per_element());
    play.type(1, ".weather snow 0.75 90");
    BOOST_TEST(play.lines(1) == (Texts{"Zone 12, area 12: snow (7, 0.75).", "As a game master wants it, 90 minutes more. By itself again: .weather auto"}),
        boost::test_tools::per_element());
    play.weather(1);
    for (auto const* const wrong : {".weather s", ".weather hail", ".weather rain 2", ".weather rain -1", ".weather rain x", ".weather rain 1 0", ".weather rain 1 5 5", ".weather rain 1 99999",
             ".weather clear x", ".weather auto 5"})
    {
        play.type(1, wrong);
        BOOST_TEST(play.lines(1).size() == 4U, wrong);
    }
    BOOST_TEST(play.weather(1).empty());
    play.lines(2);
    play.type(2, ".weather clear");
    BOOST_TEST(play.lines(2) == Texts{".weather clear"}, boost::test_tools::per_element());
    BOOST_TEST(play.weather(1).empty());
}

BOOST_AUTO_TEST_SUITE_END()

// On the ground of the real clients, with the original table: Zangarmarsh has its spores, but for The Dead Mire.
BOOST_AUTO_TEST_CASE(the_dead_mire_of_the_real_clients)
{
    constexpr std::uint32_t outland = 530;
    constexpr std::uint32_t zangarmarsh = 3521;
    constexpr std::uint32_t dead_mire = 3648;
    auto const* const where = std::getenv("CM_REAL_TERRAIN");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_TERRAIN is not set: passed over");
        return;
    }
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        auto const terrains = terrain::Terrains::open(paths::from_utf8(where), version, {&outland, 1});
        BOOST_TEST_REQUIRE(terrains.maps() == 1U);
        Play play{version};
        play.game = rules::original_game(version);
        play.give();
        int spores = 0;
        int fine = 0;
        for (float x = -3000; x < 3000; x += 30)
            for (float y = 3000; y < 10'000; y += 30)
                if (auto const at = terrains.at(outland, x, y, 500); at.zone == zangarmarsh)
                {
                    bool const mire = at.area == dead_mire;
                    ++(mire ? fine : spores);
                    BOOST_TEST_REQUIRE((weather_of(play.shared(), {at.zone, at.area}) == (mire ? Weather{} : Weather{87, 0.3F})));
                }
        BOOST_TEST_MESSAGE(link::to_string(version) << ": " << spores << " points with spores, " << fine << " in The Dead Mire");
        BOOST_TEST(spores > 1000);
        BOOST_TEST(fine > 50);
    }
}
