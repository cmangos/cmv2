// SPDX-License-Identifier: MIT
// To send a player elsewhere: on its map, to another one, and all that may happen between the two.
#define BOOST_TEST_MODULE map_travel
#include <boost/test/included/unit_test.hpp>

#include "map/tests/Partings.h"
#include "map/World.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Travel.h"

#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Spells.h"
#include "game/client/packets/Transfer.h"
#include "game/client/packets/Update.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"

#include <boost/test/data/monomorphic.hpp>
#include <boost/test/data/test_case.hpp>

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::ChatType;
using client::Field;
using client::MovementInfo;
using client::Opcode;
using gamedata::Places;
using link::Expansion;
namespace f = client::move_flag;

namespace cm::link
{

static std::ostream& boost_test_print_type(std::ostream& to, Expansion version)
{
    return to << to_string(version);
}

} // namespace cm::link

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
auto const each_version = boost::unit_test::data::make(versions);
constexpr float home_x = -8949.95F;
constexpr float home_y = -132.493F;
constexpr float home_z = 83.5312F;
constexpr std::uint32_t kalimdor = 1;
constexpr std::uint32_t tram = 369;
constexpr std::uint32_t dungeon = 36;

Places places()
{
    using Kind = Places::Kind;
    return Places{{{0, {.kind = Kind::world}}, {kalimdor, {.kind = Kind::world}}, {tram, {.kind = Kind::world, .zone = 2257}}, {dungeon, {.kind = Kind::instance}}},
        {{.name = "Ratchet, The Barrens", .map = kalimdor, .x = -898.25F, .y = -3769.65F, .z = 11.71F, .flight_master = true},
            {.name = "Stormwind, Elwynn", .map = 0, .x = -8840.56F, .y = 489.7F, .z = 109.61F, .flight_master = true},
            {.name = "Booty Bay, Stranglethorn", .map = 0, .x = -14448, .y = 506, .z = 26, .flight_master = true},
            {.name = "Grom'gol, Stranglethorn", .map = 0, .x = -12414, .y = 146, .z = 3, .flight_master = true}}};
}

struct Told
{
    std::uint64_t session = 0;
    Opcode opcode{};
    Bytes body;
};

// The characters 1, 2... with the sessions 101, 102..., all game masters; the clock goes when it is told to.
class Play
{
public:
    explicit Play(Expansion given, bool with_places = true) : version(given), scope(given)
    {
        auto tables = std::make_shared<Tables>();
        if (with_places)
            tables->set_places(version, places());
        world = std::make_unique<World>(version, tables, log,
            World::Handlers{.send =
                                [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    if (client::present(opcode))
                                        for (auto const session : to)
                                            told.push_back({session, opcode, body});
                                },
                .logged_out = [this](Guid guid) { leave(out, guid); }, .flooded = [](Guid, std::string_view) {},
                .changed = [this](Guid guid) { changed.push_back(guid); }, .moved = [this](Guid guid) { moved.push_back(guid); },
                .lost = [this](Guid guid) { leave(lost, guid); }},
            WorldRules{.margin = 0ms});
    }
    void leave(std::vector<Guid>& how, Guid guid)
    {
        how.push_back(guid);
        last = world->state(guid, now);
        world->remove(guid);
    }
    void enter(Guid guid, float x = home_x, std::uint32_t map = 0)
    {
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player" + std::string(1, static_cast<char>('a' + guid % 26));
        who.identity.race = 1;
        who.identity.class_id = 1;
        who.place.map_id = static_cast<std::int32_t>(map);
        who.place.zone_id = 12;
        who.place.pos_x = x;
        who.place.pos_y = home_y;
        who.place.pos_z = home_z;
        who.progress.played_total = 100;
        who.progress.health = 60;
        who.progress.money = 77;
        who.rows.character_sheet.emplace().outfit_given = true;
        BOOST_REQUIRE(world->enter(100 + guid, who, {.account = 40 + guid, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
    }
    void say(Guid guid, Opcode opcode, Bytes const& body = {})
    {
        if (auto const number = client::wire(opcode))
            world->packet(guid, *number, body, now);
    }
    void type(Guid guid, std::string const& line)
    {
        say(guid, Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = ChatType::CHAT_MSG_SAY, .language = 7, .target = {}, .text = line}).value());
    }
    void turn(int count = 1)
    {
        for (; count > 0; --count)
            world->turn(now += 100ms);
    }
    void move(Guid guid, float x, std::uint32_t ms, std::uint32_t flags = 0, Opcode opcode = Opcode::MSG_MOVE_HEARTBEAT)
    {
        MovementInfo info;
        info.flags = flags;
        info.time = ms;
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        say(guid, opcode, client::write_movement(info, guid));
    }
    // To Kalimdor, as far as the loading screen; then all the way.
    void set_out(Guid guid, std::string const& line = ".go 100 200 30 1")
    {
        type(guid, line);
        turn();
        BOOST_REQUIRE(heard(guid, Opcode::SMSG_NEW_WORLD).size() == 1U);
    }
    void go(Guid guid, std::string const& line = ".go 100 200 30 1")
    {
        set_out(guid, line);
        say(guid, Opcode::MSG_MOVE_WORLDPORT_ACK);
    }
    // The answer to the last order to be elsewhere on its map.
    void land(Guid guid)
    {
        auto const order = client::read_teleport(heard(guid, Opcode::MSG_MOVE_TELEPORT_ACK).back()).value().order;
        say(guid, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(order, 5000));
    }

    [[nodiscard]] std::vector<Bytes> heard(Guid guid, Opcode opcode) const
    {
        std::vector<Bytes> out_;
        for (auto const& one : told)
            if (one.session == 100 + guid && one.opcode == opcode)
                out_.push_back(one.body);
        return out_;
    }
    [[nodiscard]] std::vector<std::string> names(Guid guid) const
    {
        std::vector<std::string> out_;
        for (auto const& one : told)
            if (one.session == 100 + guid)
                out_.emplace_back(client::to_string(one.opcode));
        return out_;
    }
    [[nodiscard]] std::vector<std::string> lines(Guid guid) const
    {
        std::vector<std::string> out_;
        for (auto const& body : heard(guid, Opcode::SMSG_MESSAGECHAT))
            out_.emplace_back(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, body).value().text);
        return out_;
    }
    // +2 -3: who comes and who goes, but itself; x3: it left the map.
    [[nodiscard]] std::vector<std::string> sights(Guid guid) const
    {
        std::vector<std::string> out_;
        for (auto const& [session, opcode, body] : told)
        {
            if (session == 100 + guid && opcode == Opcode::SMSG_DESTROY_OBJECT)
                out_.push_back("x" + std::to_string(cm::map::test::destroyed(body)));
            if (session != 100 + guid || opcode != Opcode::SMSG_UPDATE_OBJECT || client::read_values_update(body))
                continue;
            auto const blocks = client::read_update_blocks(body).value();
            for (auto const gone : blocks.out_of_range)
                out_.push_back("-" + std::to_string(gone));
            for (auto const& one : blocks.created)
                if (one.guid != guid)
                    out_.push_back("+" + std::to_string(one.guid));
        }
        return out_;
    }
    [[nodiscard]] std::string where(Guid guid) const
    {
        auto const at = world->state(guid, now).value().place;
        return std::format("{}: {:.0f} {:.0f} {:.0f}", at.map_id, at.pos_x, at.pos_y, at.pos_z);
    }

    Expansion version;
    client::VersionOf scope;
    cm::log::Log log;
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    std::vector<Told> told;
    std::vector<Guid> out;
    std::vector<Guid> lost;
    std::vector<Guid> changed;
    std::vector<Guid> moved;
    std::optional<Character> last;
};

using Texts = std::vector<std::string>;

} // namespace

BOOST_AUTO_TEST_SUITE(on_its_map)

BOOST_DATA_TEST_CASE(it_is_there_at_once_and_without_a_loading_screen, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 5);
    play.enter(3, home_x + 1000);
    play.turn();
    play.move(1, home_x + 1, 1000, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.told.clear();
    play.type(1, std::format(".go {} {} {}", home_x + 1000, home_y, home_z));
    BOOST_TEST(play.where(1) == "0: -7950 -132 84"); // already
    auto const order = client::read_teleport(play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK).at(0)).value();
    BOOST_TEST(order.order.guid == 1U);
    BOOST_TEST(order.order.counter == 0U); // its first order on this map
    BOOST_TEST(order.to.x == home_x + 1000);
    BOOST_TEST(order.to.flags == 0U); // it does not run on
    // Those who saw it are told it jumped, not that it ran there; then that it is out of sight.
    auto const jumped = client::read_moved(play.heard(2, Opcode::MSG_MOVE_TELEPORT).at(0)).value();
    BOOST_TEST(jumped.guid == 1U);
    BOOST_TEST(jumped.movement.x == home_x + 1000);
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_TELEPORT).empty());
    play.turn();
    BOOST_TEST(play.sights(1) == (Texts{"-2", "+3"}), boost::test_tools::per_element());
    BOOST_TEST(play.sights(2) == Texts{"-1"}, boost::test_tools::per_element());
    BOOST_TEST(play.sights(3) == Texts{"+1"}, boost::test_tools::per_element());
    for (auto const none : {Opcode::SMSG_TRANSFER_PENDING, Opcode::SMSG_NEW_WORLD, Opcode::SMSG_INITIAL_SPELLS})
        BOOST_TEST(play.heard(1, none).empty());
}

// What was on its way when it was sent elsewhere is of the old place.
BOOST_DATA_TEST_CASE(what_it_says_before_it_is_there_does_not_bring_it_back, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.move(1, home_x, 1000);
    play.type(1, ".go 0 0 50");
    play.move(1, home_x + 1, 1100);
    BOOST_TEST(play.where(1) == "0: 0 0 50");
    play.turn(100); // however long: the client may be reading its disk
    play.move(1, home_x + 1, 11'000);
    BOOST_TEST(play.where(1) == "0: 0 0 50");
    // The answer to an older order says nothing of the last one, nor does another's.
    auto const first = client::read_teleport(play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK).at(0)).value().order;
    play.type(1, ".go 10 0 50");
    play.say(1, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(first, 11'000));
    play.say(1, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack({.guid = 2, .counter = first.counter + 1}, 11'000));
    play.move(1, home_x + 1, 11'100);
    BOOST_TEST(play.where(1) == "0: 10 0 50");
    play.land(1);
    play.move(1, 12, 11'200);
    BOOST_TEST(play.world->state(1, play.now)->place.pos_x == 12.0);
}

// Rooted then sent elsewhere: its answer to the first order has its old place.
BOOST_DATA_TEST_CASE(an_order_it_obeyed_before_does_not_bring_it_back, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.enter(3, 0);
    play.turn();
    play.move(1, home_x, 1000);
    // One that logs out is nailed there: only an administrator may do both.
    play.world->set_account(1, {.account = 41, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.world->set_account(1, {.account = 41, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    play.type(1, ".go 0 -132 50");
    MovementInfo old;
    old.x = home_x;
    old.y = home_y;
    old.z = home_z;
    old.time = 1200;
    old.flags = f::root;
    play.say(1, Opcode::CMSG_FORCE_MOVE_ROOT_ACK, client::write_move_order_ack({.guid = 1, .counter = 0, .movement = old}));
    BOOST_TEST(play.where(1) == "0: 0 -132 50");
}

BOOST_DATA_TEST_CASE(from_the_air_it_is_saved_where_it_was_sent, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.move(1, home_x, 1000);
    play.move(1, home_x + 3, 1100, f::falling, Opcode::MSG_MOVE_JUMP);
    play.type(1, ".go 0 0 50");
    BOOST_TEST(play.where(1) == "0: 0 0 50");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(to_another_map)

// The official servers' order, for each version; what it lacks beside theirs is what nobody has here yet.
BOOST_DATA_TEST_CASE(its_client_is_told_what_the_official_servers_told, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.turn();
    play.told.clear();
    play.type(1, ".go 100 200 30 1");
    BOOST_TEST(play.names(1).empty()); // at the end of the turn
    BOOST_TEST(play.where(1).starts_with("0: -8950"));
    play.turn();
    BOOST_TEST(play.names(1) == (Texts{"SMSG_TRANSFER_PENDING", "SMSG_NEW_WORLD"}), boost::test_tools::per_element());
    BOOST_TEST(client::read_transfer_pending(play.heard(1, Opcode::SMSG_TRANSFER_PENDING).at(0)).value() == kalimdor);
    auto const to = client::read_new_world(play.heard(1, Opcode::SMSG_NEW_WORLD).at(0)).value();
    BOOST_TEST(to.map == kalimdor);
    BOOST_TEST((to.x == 100 && to.y == 200 && to.z == 30));
    play.told.clear();
    play.turn(50);
    BOOST_TEST(play.names(1).empty()); // nothing of the new world, not even its clock
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    Texts const wanted =
        version == Expansion::classic ? Texts{"SMSG_SET_REST_START", "SMSG_BINDPOINTUPDATE", "SMSG_INITIAL_SPELLS", "SMSG_ACTION_BUTTONS",
                                            "SMSG_INITIALIZE_FACTIONS", "SMSG_INIT_WORLD_STATES", "SMSG_LOGIN_SETTIMESPEED", "SMSG_UPDATE_OBJECT"}
        : version == Expansion::tbc ? Texts{"SMSG_SET_REST_START", "SMSG_BINDPOINTUPDATE", "SMSG_INITIAL_SPELLS", "SMSG_SEND_UNLEARN_SPELLS", "SMSG_ACTION_BUTTONS",
                                          "SMSG_INITIALIZE_FACTIONS", "SMSG_INIT_WORLD_STATES", "SMSG_LOGIN_SETTIMESPEED", "SMSG_UPDATE_OBJECT", "SMSG_TIME_SYNC_REQ"}
                                    : Texts{"SMSG_BINDPOINTUPDATE", "SMSG_TALENT_UPDATE", "SMSG_INSTANCE_DIFFICULTY", "SMSG_INITIAL_SPELLS",
                                          "SMSG_SEND_UNLEARN_SPELLS", "SMSG_ACTION_BUTTONS", "SMSG_INITIALIZE_FACTIONS", "SMSG_INIT_WORLD_STATES",
                                          "SMSG_ALL_ACHIEVEMENT_DATA", "SMSG_LOGIN_SETTIMESPEED", "SMSG_UPDATE_OBJECT", "SMSG_TIME_SYNC_REQ", "SMSG_AURA_UPDATE_ALL"};
    BOOST_TEST(play.names(1) == wanted, boost::test_tools::per_element());
    auto const self = client::read_create_active_player(play.heard(1, Opcode::SMSG_UPDATE_OBJECT).at(0));
    BOOST_REQUIRE_MESSAGE(self, (self ? "" : self.error()));
    BOOST_TEST(self->guid == 1U);
    BOOST_TEST((self->movement.x == 100 && self->movement.y == 200 && self->movement.z == 30));
    if (version != Expansion::classic)
        BOOST_TEST((play.heard(1, Opcode::SMSG_TIME_SYNC_REQ).at(0) == client::write_time_sync_request(0))); // the clock starts anew
    BOOST_TEST((play.heard(1, Opcode::SMSG_INIT_WORLD_STATES).at(0) == client::write_init_world_states(kalimdor, 12, 12)));
}

namespace
{

// Those around `whose` that `guid` was told of.
Texts lights(Play const& play, Guid guid, std::uint64_t whose)
{
    Texts out;
    for (auto const& body : play.heard(guid, Opcode::SMSG_SPELL_START))
        if (auto const start = client::read_spell_start(body); start && start->head.spell == 836 && start->head.caster == whose)
            out.emplace_back("start");
    for (auto const& body : play.heard(guid, Opcode::SMSG_SPELL_GO))
        if (auto const go = client::read_spell_go(body); go && go->head.spell == 836 && go->hits == std::vector{whose})
            out.emplace_back("go");
    return out;
}

} // namespace

// A light around who comes into the world, or from another map, and not around who is moved on its own. The others know the player first.
BOOST_DATA_TEST_CASE(its_departures_are_held_there_too, each_version, version)
{
    Play play{version};
    world::shared_of(*play.world).rules.margin = 150ms;
    play.enter(1);
    play.enter(2);
    play.turn();
    for (Guid const guid : {1U, 2U})
    {
        play.type(guid, ".go 100 200 30 1");
        play.turn();
        play.say(guid, Opcode::MSG_MOVE_WORLDPORT_ACK);
        play.turn();
    }
    play.told.clear();
    client::MovementInfo step;
    step.flags = client::move_flag::forward;
    step.time = 5000;
    step.x = 101;
    step.y = 200;
    step.z = 30;
    play.say(1, Opcode::MSG_MOVE_START_FORWARD, client::write_movement(step, 1));
    BOOST_TEST(play.world->next_release().has_value());
    play.turn(2);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_START_FORWARD).size() == 1U);
}

BOOST_DATA_TEST_CASE(a_light_is_around_who_arrives, each_version, version)
{
    Play play{version};
    Texts const both{"start", "go"};
    play.enter(2);
    play.turn();
    play.told.clear();
    play.enter(1);
    BOOST_TEST(lights(play, 2, 1).empty()); // it does not know it yet
    play.turn();
    BOOST_TEST(lights(play, 1, 1) == both, boost::test_tools::per_element());
    BOOST_TEST(play.names(2) == (version == Expansion::wotlk ? Texts{"SMSG_UPDATE_OBJECT", "SMSG_AURA_UPDATE_ALL", "SMSG_SPELL_START", "SMSG_SPELL_GO"}
                                                             : Texts{"SMSG_UPDATE_OBJECT", "SMSG_SPELL_START", "SMSG_SPELL_GO"}),
        boost::test_tools::per_element());
    BOOST_TEST(lights(play, 2, 1) == both, boost::test_tools::per_element());
    play.told.clear();
    play.turn(20);
    BOOST_TEST(lights(play, 1, 1).empty());
    play.type(1, ".go -8940 -132 84");
    play.land(1);
    play.turn(20);
    BOOST_TEST(lights(play, 1, 1).empty());
    play.go(1);
    play.turn();
    BOOST_TEST(lights(play, 1, 1) == both, boost::test_tools::per_element());
    BOOST_TEST(lights(play, 2, 1).empty());
}

BOOST_DATA_TEST_CASE(the_others_see_it_go_and_come, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.enter(3, 100, kalimdor);
    play.world->turn(play.now);
    play.type(3, ".go 100 200 30");
    play.land(3);
    play.turn();
    play.told.clear();
    play.set_out(1);
    BOOST_TEST(play.sights(2) == Texts{"x1"}, boost::test_tools::per_element()); // in this very turn
    play.turn(20);
    BOOST_TEST(play.sights(3).empty()); // it is on the road
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST(play.sights(3) == Texts{"+1"}, boost::test_tools::per_element());
    BOOST_TEST(play.sights(1) == Texts{"+3"}, boost::test_tools::per_element());
    // What it does there is told, and it may come back.
    play.told.clear();
    play.move(1, 101, 500, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_START_FORWARD).size() == 1U);
    play.go(1, std::format(".go {} {} {} 0", home_x, home_y, home_z));
    play.turn();
    BOOST_TEST(play.sights(2) == Texts{"+1"}, boost::test_tools::per_element());
    BOOST_TEST(play.sights(3) == Texts{"-1"}, boost::test_tools::per_element()); // it walked away first
    BOOST_TEST(play.where(1) == "0: -8950 -132 84");
}

static void it_is_the_same_player_all_the_way_in(Expansion version)
{
    Play play{version};
    play.enter(1);
    play.world->set_guild(1, 9, 3);
    play.world->set_group(1, 1, 0, true);
    play.say(1, Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = ChatType::CHAT_MSG_AFK, .language = 0, .target = {}, .text = "tea"}).value());
    play.turn(100);
    auto const check = [&](std::string const& when, std::uint32_t map, int seconds) {
        BOOST_TEST_CONTEXT(when)
        {
            BOOST_TEST(play.world->size() == 1U);
            BOOST_TEST(play.world->account(1) == 41U);
            auto const facts = play.world->facts(1).value();
            BOOST_TEST(facts.map == map);
            BOOST_TEST(facts.zone == 12U); // never none
            BOOST_TEST(facts.name == "Playerb");
            BOOST_TEST(facts.afk);
            BOOST_TEST(facts.away_message == "tea");
            BOOST_TEST(play.world->afar(1).has_value());
            auto const saved = play.world->state(1, play.now).value();
            BOOST_TEST(saved.place.map_id == static_cast<int>(map));
            BOOST_TEST(saved.progress.played_total == 100 + seconds);
            BOOST_TEST(saved.progress.money == 77);
            BOOST_REQUIRE(saved.rows.character_sheet.has_value());
            BOOST_TEST(saved.rows.character_sheet->outfit_given);
            std::size_t present = 0;
            play.world->each([&](World::Present const& one) {
                ++present;
                BOOST_TEST(one.map == map);
                BOOST_TEST((play.now - one.entered == std::chrono::seconds{seconds}));
            });
            BOOST_TEST(present == 1U);
        }
    };
    check("before", 0, 10);
    play.changed.clear();
    play.set_out(1);
    BOOST_TEST(play.changed == std::vector<Guid>{1}, boost::test_tools::per_element()); // its facts: where it is
    BOOST_TEST(play.moved == std::vector<Guid>{1}, boost::test_tools::per_element());
    BOOST_TEST(play.where(1) == "1: 100 200 30");
    play.turn(99);
    check("on the road", 1, 20);
    play.told.clear();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    check("there", 1, 20);
    auto const blocks = client::read_update_blocks(play.heard(1, Opcode::SMSG_UPDATE_OBJECT).at(0)).value();
    auto const value = [&](Field field) { return blocks.created.at(0).values.at(client::slot(field).value().position); };
    BOOST_TEST(value(Field::PLAYER_GUILDID) == 9U);
    BOOST_TEST(value(Field::PLAYER_GUILDRANK) == 3U);
    BOOST_TEST(value(Field::PLAYER_FLAGS) == 0x03U); // leads its group, away
    BOOST_TEST(value(Field::PLAYER_FIELD_COINAGE) == 77U);
}
BOOST_DATA_TEST_CASE(it_is_the_same_player_all_the_way, each_version, version)
{
    it_is_the_same_player_all_the_way_in(version);
}

// The centre goes on speaking of it meanwhile.
BOOST_DATA_TEST_CASE(what_changes_on_the_road_is_there_when_it_arrives, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.set_out(1);
    play.world->set_guild(1, 12, 1);
    play.world->set_account(1, {.account = 41, .security = 0, .expansion = version, .mute_remaining_s = 60, .flags = 0}, play.now);
    play.turn();
    play.told.clear();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    auto const blocks = client::read_update_blocks(play.heard(1, Opcode::SMSG_UPDATE_OBJECT).at(0)).value();
    BOOST_TEST(blocks.created.at(0).values.at(client::slot(Field::PLAYER_GUILDID).value().position) == 12U);
    play.type(1, ".go 0 0 0 0"); // no game master any more, and silent
    play.turn();
    BOOST_TEST(play.where(1) == "1: 100 200 30");
}

BOOST_DATA_TEST_CASE(on_the_road_its_client_moves_nothing, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK); // before it was asked
    BOOST_TEST(play.heard(1, Opcode::SMSG_INITIAL_SPELLS).size() == 1U);
    play.type(1, ".go 100 200 30 1");
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK); // not told yet
    play.turn();
    play.told.clear();
    play.move(1, home_x + 1, 1000);
    play.type(1, ".go 1 2 3");
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.say(1, Opcode::CMSG_ZONEUPDATE, Bytes{14, 0, 0, 0});
    play.turn(10);
    BOOST_TEST(play.names(1).empty());
    BOOST_TEST(play.where(1) == "1: 100 200 30");
    BOOST_TEST(play.world->facts(1)->zone == 12U);
    BOOST_TEST(play.out.empty());
    // It reads its chat: the names in there are answered.
    play.say(1, Opcode::CMSG_NAME_QUERY, Bytes{1, 0, 0, 0, 0, 0, 0, 0});
    BOOST_TEST(play.names(1) == Texts{"SMSG_NAME_QUERY_RESPONSE"}, boost::test_tools::per_element());
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.told.clear();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK); // twice
    BOOST_TEST(play.names(1).empty());
    play.say(1, Opcode::CMSG_ZONEUPDATE, Bytes{14, 0, 0, 0});
    BOOST_TEST(play.world->facts(1)->zone == 14U);
    play.move(1, 105, 100); // its client's clock may be behind what it was: the map is another
    BOOST_TEST(play.where(1) == std::format("1: 105 {:.0f} {:.0f}", home_y, home_z));
}

BOOST_DATA_TEST_CASE(a_client_that_never_comes_is_cut, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.set_out(1);
    play.turn(1199);
    BOOST_TEST(play.lost.empty());
    play.turn();
    BOOST_TEST(play.lost == std::vector<Guid>{1}, boost::test_tools::per_element());
    BOOST_TEST(play.last->place.map_id == 1);
    BOOST_TEST(play.last->place.pos_x == 100);
    BOOST_TEST(play.world->size() == 1U);
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK); // too late
    play.turn();
    BOOST_TEST(play.world->size() == 1U);
}

BOOST_DATA_TEST_CASE(it_may_leave_at_any_moment, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.type(1, ".go 100 200 30 1");
    play.world->remove(1); // before it left
    play.turn();
    BOOST_TEST(play.world->size() == 0U);
    play.enter(1);
    play.turn(); // and what was asked for the other one is not for this one
    BOOST_TEST(play.heard(1, Opcode::SMSG_NEW_WORLD).empty());
    play.set_out(1);
    play.world->remove(1); // on the road
    BOOST_TEST(play.world->size() == 0U);
    BOOST_TEST(!play.world->state(1, play.now).has_value());
    play.turn();
    // Its session comes again, while the first one is still on the road.
    play.told.clear();
    play.enter(1);
    play.set_out(1);
    play.enter(1);
    BOOST_TEST(play.world->size() == 1U);
    BOOST_TEST(play.where(1).starts_with("0: "));
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.where(1).starts_with("0: "));
}

// One that leaves its map alone takes it with it: not while the maps are gone through.
BOOST_DATA_TEST_CASE(several_leave_in_one_turn_and_their_maps_end, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, 100, kalimdor);
    play.enter(3, 100, tram);
    play.type(1, ".go 1 1 1 1");
    play.type(2, ".go 2 2 2 369");
    play.type(3, ".go 3 3 3 0");
    play.turn();
    for (Guid guid = 1; guid <= 3; ++guid)
        play.say(guid, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn(3);
    BOOST_TEST(play.where(1) == "1: 1 1 1");
    BOOST_TEST(play.where(2) == "369: 2 2 2");
    BOOST_TEST(play.where(3) == "0: 3 3 3");
    BOOST_TEST(play.world->facts(2)->zone == 2257U); // the only one there is on that map
    BOOST_TEST(play.world->facts(3)->zone == 12U);
}

BOOST_DATA_TEST_CASE(a_logout_ends_when_it_leaves_for_another_map, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.world->set_account(1, {.account = 41, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.turn();
    play.world->set_account(1, {.account = 41, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    play.go(1);
    auto const blocks = client::read_update_blocks(play.heard(1, Opcode::SMSG_UPDATE_OBJECT).back()).value();
    auto const value = [&](Field field) { return blocks.created.at(0).values.at(client::slot(field).value().position); };
    BOOST_TEST(value(Field::UNIT_FIELD_FLAGS) == 0x08U); // not frozen
    BOOST_TEST(value(Field::UNIT_FIELD_BYTES_1) == 0U);  // it stands
    play.turn(300);
    BOOST_TEST(play.out.empty());
    play.move(1, 101, 1000);
    BOOST_TEST(play.where(1).starts_with("1: 101")); // nothing nails it there
    // Both in the same turn: it leaves the game, and is saved where it was.
    play.told.clear();
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST); // at once, for a game master
    play.type(1, ".go 1 2 3 0");
    play.turn();
    BOOST_TEST(play.out == std::vector<Guid>{1}, boost::test_tools::per_element());
    BOOST_TEST(play.last->place.map_id == 1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_NEW_WORLD).empty());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(where_it_may_not_go)

static void it_is_told_why_and_stays_in(Expansion version)
{
    Play play{version};
    play.enter(1);
    auto const refused = [&](std::string const& line) {
        play.told.clear();
        play.type(1, line);
        play.turn();
        BOOST_TEST(play.heard(1, Opcode::SMSG_TRANSFER_PENDING).empty());
        BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK).empty());
        BOOST_TEST(play.where(1).starts_with("0: -8950"));
        return play.lines(1);
    };
    BOOST_TEST(refused(".go 1 2 3 4000") == Texts{"There is no way to map 4000."}, boost::test_tools::per_element());
    BOOST_TEST(refused(".go 1 2 3 36").empty());
    BOOST_TEST((client::read_transfer_aborted(play.heard(1, Opcode::SMSG_TRANSFER_ABORTED).at(0)).value() == client::TransferAborted::not_found));
    BOOST_TEST(refused(".go 17100 2 3") == Texts{"There is no such place."}, boost::test_tools::per_element());
    BOOST_TEST(refused(".go 1 2 -17100 1") == Texts{"There is no such place."}, boost::test_tools::per_element());
    for (auto const* const line : {".go", ".go 1 2", ".go 1 2 x", ".go 1 2 nan", ".go 1 2 3 x", ".go 1 2 3 -1", ".go 1 2 3 1 5"})
        BOOST_TEST(refused(line) == Texts{".go x y z [map]"}, boost::test_tools::per_element());
    // Already on its way: the first one stands.
    play.told.clear();
    play.type(1, ".go 1 2 3 1");
    play.type(1, ".go 5 6 7 369");
    play.type(1, ".go 5 6 7");
    BOOST_TEST(play.lines(1) == (Texts{"You are already on your way.", "You are already on your way."}), boost::test_tools::per_element());
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.where(1) == "1: 1 2 3");
}
BOOST_DATA_TEST_CASE(it_is_told_why_and_stays, each_version, version)
{
    it_is_told_why_and_stays_in(version);
}

BOOST_DATA_TEST_CASE(a_place_by_its_name, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.type(1, ".tele stormwind");
    BOOST_TEST(play.where(1) == "0: -8841 490 110");
    play.land(1);
    play.told.clear();
    play.type(1, ".tele strangle");
    BOOST_TEST(play.lines(1) == (Texts{"Which one?", "Booty Bay, Stranglethorn", "Grom'gol, Stranglethorn"}), boost::test_tools::per_element());
    play.told.clear();
    play.type(1, ".tele nowhere");
    play.type(1, ".tele");
    BOOST_TEST(play.lines(1) == (Texts{"No flight master, no graveyard has this name.", ".tele name of a flight master or of a graveyard"}),
        boost::test_tools::per_element());
    play.go(1, ".tele RATCHET");
    BOOST_TEST(play.where(1) == "1: -898 -3770 12");
}

BOOST_DATA_TEST_CASE(without_the_data_of_the_client_the_continents_only, each_version, version)
{
    Play play{version, false};
    play.enter(1);
    play.type(1, ".tele stormwind");
    BOOST_TEST(play.lines(1) == Texts{"The names are in the client's data, which are not here: cm extract."}, boost::test_tools::per_element());
    play.go(1);
    BOOST_TEST(play.where(1) == "1: 100 200 30");
}

BOOST_DATA_TEST_CASE(it_is_for_game_masters, each_version, version)
{
    Play play{version};
    play.enter(1);
    play.world->set_account(1, {.account = 41, .security = 1, .expansion = version, .mute_remaining_s = 0, .flags = 0}, play.now);
    play.type(1, ".go 1 2 3");
    play.type(1, ".tele ratchet");
    BOOST_TEST(play.lines(1) == (Texts{"There is no such command.", "There is no such command."}), boost::test_tools::per_element());
    play.turn();
    BOOST_TEST(play.where(1).starts_with("0: -8950"));
}

BOOST_AUTO_TEST_SUITE_END()

// What is said to the subjects, in Subjects.h.
BOOST_AUTO_TEST_SUITE(what_goes_with_it)

namespace
{

using namespace cm::map::world;

std::set<std::string> components(MapCopy& m, entt::entity who)
{
    std::set<std::string> out;
    for (auto&& [id, all] : m.registry().storage())
        if (all.contains(who))
            out.emplace(all.info().name());
    return out;
}

struct Realm
{
    explicit Realm(Expansion version)
        : scope(version), shared{.version = version, .tables = std::make_shared<Tables>(), .log = log,
              .handlers = {.send = [](std::span<const std::uint64_t>, Opcode, Bytes const&) {}, .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}},
              .rules = {}}
    {
        shared.now = Clock::time_point{1000h};
    }
    entt::entity player(Guid guid)
    {
        auto& m = map_of(shared, {.map = 0, .copy = 0});
        auto const who = m.add(guid, {}, {});
        m.registry().emplace<Client>(who);
        m.registry().emplace<Player>(who);
        m.registry().emplace<Character>(who);
        m.registry().emplace<Sight>(who);
        shared.players[guid] = &m;
        for (auto const hook : shared.subjects.entering())
            hook(m, who);
        for (auto const hook : shared.subjects.landing())
            hook(m, who);
        return who;
    }
    MapCopy& map(Guid guid) { return *shared.players.at(guid); }
    entt::entity entity(Guid guid) { return map(guid).find(guid); }
    void ready(Guid guid)
    {
        auto const handler = shared.subjects.find(*client::wire(Opcode::MSG_MOVE_WORLDPORT_ACK), On::the_road_too);
        BOOST_REQUIRE(handler != nullptr);
        handler(map(guid), entity(guid), {});
    }

    client::VersionOf scope;
    cm::log::Log log;
    Shared shared;
};

} // namespace

// A subject that adds a component at the entry and says nothing of what becomes of it fails here: carries(), or lands().
static void all_that_a_player_is_made_of_is_there_after_in(Expansion version)
{
    Realm realm{version};
    auto const who = realm.player(1);
    auto const before = components(realm.map(1), who);
    BOOST_TEST(before.size() >= 10U);
    BOOST_TEST((send_to(realm.map(1), who, {.map = 1, .place = {5, 6, 7, 0}}) == Sent::yes));
    depart_all(realm.shared);
    auto const compare = [&](std::string const& when) {
        auto const after = components(realm.map(1), realm.entity(1));
        for (auto const& one : before)
            BOOST_TEST(after.contains(one), when + ": it lost " + one);
    };
    compare("on the road");
    realm.ready(1);
    compare("there");
}
BOOST_DATA_TEST_CASE(all_that_a_player_is_made_of_is_there_after, each_version, version)
{
    all_that_a_player_is_made_of_is_there_after_in(version);
}

BOOST_AUTO_TEST_CASE(the_road_and_its_length)
{
    Realm realm{Expansion::wotlk};
    auto const who = realm.player(1);
    auto const road = [&] { return time_on_the_road(realm.map(1), realm.entity(1)); };
    BOOST_TEST(!is_on_the_road(realm.map(1), who));
    BOOST_TEST((road() == 0s));
    BOOST_TEST((send_to(realm.map(1), who, {.map = 1, .place = {5, 6, 7, -1}}) == Sent::yes));
    BOOST_TEST(realm.map(1).place(who).x == 0); // still here
    BOOST_TEST((send_to(realm.map(1), who, {.map = 0, .place = {}}) == Sent::on_its_way));
    depart_all(realm.shared);
    BOOST_TEST(realm.shared.maps.empty()); // nobody was left there
    BOOST_TEST(is_on_the_road(realm.map(1), realm.entity(1)));
    BOOST_TEST((send_to(realm.map(1), realm.entity(1), {.map = 1, .place = {}}) == Sent::on_its_way));
    realm.shared.now += 7s;
    BOOST_TEST((road() == 7s));
    BOOST_TEST(lost_on_the_road(realm.shared).empty());
    // Due on the map it left, or on the road: nothing of that comes.
    static int due = 0;
    due = 0;
    realm.map(1).later(realm.shared.now, realm.entity(1), [](MapCopy&, entt::entity, Deadline const&) { ++due; });
    realm.ready(1);
    realm.shared.now += 1min;
    realm.map(1).run_deadlines();
    BOOST_TEST(due == 0);
    BOOST_TEST(!is_on_the_road(realm.map(1), realm.entity(1)));
    BOOST_TEST((road() == 7s)); // it counts no more
    BOOST_TEST(realm.shared.road.empty());
    BOOST_TEST(realm.shared.maps.size() == 1U);
    BOOST_TEST(realm.map(1).key().map == 1U);
    BOOST_TEST(realm.map(1).place(realm.entity(1)).x == 5);
    BOOST_TEST(realm.map(1).place(realm.entity(1)).orientation == 5.2831855F); // as a client says its own
}

BOOST_AUTO_TEST_SUITE_END()
