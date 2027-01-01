// SPDX-License-Identifier: MIT
// A world without network: what its clients say goes in, what they are told is read back as they read it. In the three versions.
#define BOOST_TEST_MODULE map_world
#include <boost/test/included/unit_test.hpp>

#include <boost/test/data/monomorphic.hpp>
#include <boost/test/data/test_case.hpp>
#include <boost/json/serialize.hpp>

#include "map/tests/Partings.h"
#include "map/Players.h"
#include "map/World.h"

#include "game/client/Languages.h"
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"

#include <cm/test/PageTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::ChatType;
using client::Field;
using client::MovementInfo;
using client::Opcode;
using client::VersionOf;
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
constexpr float home_x = -8949.95F;
constexpr float home_y = -132.493F;
constexpr float home_z = 83.5312F;

struct Told
{
    std::uint64_t session = 0;
    Opcode opcode{};
    Bytes body;
};

// The characters 1, 2... with the sessions 101, 102...; the clock goes when it is told to.
class Play
{
public:
    // Nothing is held but where a test asks for it: what is told is seen at once.
    explicit Play(Expansion given, WorldRules rules = {.margin = 0ms}) : version(given), scope(given)
    {
        auto tables = std::make_shared<Tables>(gamedata::StartStats::parse("* * 1 60 0 400\n* * * 50 120 400").value());
        tables->set_emote(version, 101, {.emote = 3, .lasts = false}); // /wave
        tables->set_emote(version, 34, {.emote = 10, .lasts = true});  // /dance
        tables->set_emote(version, 86, {.emote = 13, .lasts = false}); // /sit
        world = std::make_unique<World>(version, tables, log,
            World::Handlers{.send =
                                [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    for (auto const session : to)
                                        told.push_back({session, opcode, body});
                                },
                .logged_out =
                    [this](Guid guid) {
                        logged_out.push_back(guid);
                        last = world->state(guid, now);
                        world->remove(guid);
                    },
                .flooded = [this](Guid guid, std::string_view) { flooded.push_back(guid); },
                .changed = [this](Guid guid) { changed.push_back(guid); },
                .who_is = [this](Guid guid) { asked.push_back(guid); }},
            rules);
    }

    static Character character(Guid guid, float x = home_x, float y = home_y, std::uint8_t race = 1, std::uint8_t class_id = 1)
    {
        Character out;
        out.identity.guid = guid;
        out.identity.name = "Player" + std::string(1, static_cast<char>('a' + guid % 26));
        out.identity.race = race;
        out.identity.class_id = class_id;
        out.identity.appearance = {1, 2, 3, 4, 5};
        out.place.map_id = 0;
        out.place.zone_id = 12;
        out.place.pos_x = x;
        out.place.pos_y = y;
        out.place.pos_z = home_z;
        out.place.orientation = 1.5;
        out.progress.played_total = 100;
        out.progress.health = 60;
        out.progress.played_level = 40;
        return out;
    }
    void enter(Character who, link::msg::AccountFact account = {})
    {
        auto const guid = who.identity.guid;
        auto const elsewhere = other();
        BOOST_REQUIRE(world->enter(100 + guid, std::move(who), account, now));
    }
    void enter(Guid guid, float x = home_x) { enter(character(guid, x)); }
    // The world is asked by who works for another version, or for none.
    [[nodiscard]] VersionOf other() const { return VersionOf{version == Expansion::tbc ? Expansion::classic : Expansion::tbc}; }
    void say(Guid guid, Opcode opcode, Bytes const& body = {})
    {
        auto const number = client::wire(opcode).value();
        auto const elsewhere = other();
        world->packet(guid, number, body, now);
    }
    [[nodiscard]] std::optional<Character> state(Guid guid) const
    {
        auto const elsewhere = other();
        return world->state(guid, now);
    }
    [[nodiscard]] std::optional<link::msg::GameFacts> facts(Guid guid) const
    {
        auto const elsewhere = other();
        return world->facts(guid);
    }
    void named(client::NameAnswer const& who)
    {
        auto const elsewhere = other();
        world->named(who);
    }
    void remove(Guid guid)
    {
        auto const elsewhere = other();
        world->remove(guid);
    }
    // What the character 1, a game master, is answered; and whom it takes as its target.
    std::string asks(std::string const& what)
    {
        told.clear();
        talk(1, ChatType::CHAT_MSG_SAY, client::language_common, what);
        return lines(1).at(0).text;
    }
    void takes(std::uint64_t guid)
    {
        say(1, Opcode::CMSG_SET_SELECTION, client::write_set_selection(guid));
        turn();
    }
    void wait(std::chrono::milliseconds time)
    {
        for (auto const end = now + time; now < end;)
            turn();
    }
    void turn()
    {
        auto const elsewhere = other();
        world->turn(now += 100ms);
    }

    // It moves; `ms`: its client's clock.
    void move(Guid guid, Opcode opcode, float x, std::uint32_t ms, std::uint32_t flags = 0, float y = home_y)
    {
        MovementInfo info;
        info.flags = flags;
        info.time = ms;
        info.x = x;
        info.y = y;
        info.z = home_z;
        info.orientation = 1.5F;
        say(guid, opcode, client::write_movement(info, guid));
    }
    // Everything it was told of this kind since the last clear().
    [[nodiscard]] std::vector<Bytes> heard(Guid guid, Opcode opcode) const
    {
        std::vector<Bytes> out;
        for (auto const& one : told)
            if (one.session == 100 + guid && one.opcode == opcode)
                out.push_back(one.body);
        return out;
    }
    [[nodiscard]] std::vector<MovementInfo> moves(Guid guid, Opcode opcode) const
    {
        std::vector<MovementInfo> out;
        for (auto const& body : heard(guid, opcode))
            out.push_back(client::read_moved(body).value().movement);
        return out;
    }
    [[nodiscard]] std::vector<client::ChatRead> lines(Guid guid) const
    {
        std::vector<client::ChatRead> out;
        for (auto const& body : heard(guid, Opcode::SMSG_MESSAGECHAT))
            out.push_back(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, body).value());
        return out;
    }
    // The players it knows, as its client would, from everything it was told.
    struct Known
    {
        std::map<std::uint64_t, client::CreatedObject> there;
        std::map<std::uint64_t, std::map<std::size_t, std::uint32_t>> values;
        std::uint32_t value(std::uint64_t guid, Field field) const
        {
            auto const at = client::slot(field).value().position;
            auto const own = values.at(guid).find(at);
            return own == values.at(guid).end() ? 0 : own->second;
        }
    };
    [[nodiscard]] Known known(Guid guid) const
    {
        Known out;
        auto const note = [&](std::uint64_t whom, std::vector<std::uint32_t> const& values, std::vector<bool> const& set) {
            for (std::size_t i = 0; i < values.size(); ++i)
                if (set[i])
                    out.values[whom][i] = values[i];
        };
        for (auto const& [session, opcode, body] : told)
        {
            if (session == 100 + guid && opcode == Opcode::SMSG_DESTROY_OBJECT)
            {
                auto const gone = cm::map::test::destroyed(body);
                BOOST_TEST(out.there.erase(gone) == 1U);
                out.values.erase(gone);
            }
            if (session != 100 + guid || opcode != Opcode::SMSG_UPDATE_OBJECT)
                continue;
            if (auto const changes = client::read_values_update(body))
            {
                BOOST_TEST(out.there.contains(changes->guid)); // a client knows whom it is told of
                note(changes->guid, changes->values, changes->set);
                continue;
            }
            auto const blocks = client::read_update_blocks(body);
            BOOST_REQUIRE_MESSAGE(blocks, (blocks ? "" : blocks.error()));
            for (auto const gone : blocks->out_of_range)
            {
                BOOST_TEST(out.there.erase(gone) == 1U);
                out.values.erase(gone);
            }
            for (auto const& one : blocks->created)
            {
                BOOST_TEST(!out.there.contains(one.guid)); // never twice
                out.there[one.guid] = one;
                note(one.guid, one.values, one.set);
            }
        }
        return out;
    }
    void talk(Guid guid, ChatType type, std::uint32_t language, std::string const& text)
    {
        say(guid, Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = type, .language = language, .target = {}, .text = text}).value());
    }

    Expansion version;
    VersionOf scope;
    cm::log::Log log;
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    std::vector<Told> told;
    std::vector<Guid> logged_out;
    std::vector<Guid> changed;
    std::vector<Guid> asked; // the names nobody knows here
    std::vector<Guid> flooded;
    std::optional<Character> last;
};

// Its place in the list of what it was told; the first one.
std::size_t at(std::vector<Told> const& told, Opcode opcode)
{
    auto const one = std::ranges::find(told, opcode, &Told::opcode);
    BOOST_REQUIRE_MESSAGE(one != told.end(), std::string{client::to_string(opcode)} + " was not told");
    return static_cast<std::size_t>(one - told.begin());
}

} // namespace

BOOST_AUTO_TEST_SUITE(coming_in)

BOOST_DATA_TEST_CASE(its_client_is_told_what_it_waits_for_in_order, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(7);
    auto const& told = play.told;
    auto const made = at(told, Opcode::SMSG_UPDATE_OBJECT);
    // Kept until the player is made: after it, they are not read.
    for (auto const before : {Opcode::SMSG_LOGIN_VERIFY_WORLD, Opcode::SMSG_ACCOUNT_DATA_TIMES, Opcode::SMSG_BINDPOINTUPDATE, Opcode::SMSG_INITIAL_SPELLS,
             Opcode::SMSG_ACTION_BUTTONS, Opcode::SMSG_INITIALIZE_FACTIONS, Opcode::SMSG_LOGIN_SETTIMESPEED})
        BOOST_TEST(at(told, before) < made, client::to_string(before));
    BOOST_TEST(at(told, Opcode::SMSG_INITIAL_SPELLS) < at(told, Opcode::SMSG_ACTION_BUTTONS));
    if (version == Expansion::classic)
    {
        BOOST_TEST(play.heard(7, Opcode::SMSG_FRIEND_LIST).size() == 1U);
        BOOST_TEST(play.heard(7, Opcode::SMSG_TIME_SYNC_REQ).empty());
    }
    else
    {
        BOOST_TEST(at(told, Opcode::SMSG_CONTACT_LIST) < made);
        BOOST_TEST(at(told, Opcode::SMSG_SEND_UNLEARN_SPELLS) < made);
        BOOST_TEST(at(told, Opcode::SMSG_TIME_SYNC_REQ) > made); // dropped before
    }
    if (version == Expansion::wotlk)
    {
        BOOST_TEST(at(told, Opcode::SMSG_TALENT_UPDATE) < made);
        auto const times = play.heard(7, Opcode::SMSG_ACCOUNT_DATA_TIMES); // the account's, then its own
        BOOST_REQUIRE(times.size() == 2U);
        BOOST_TEST(client::read_account_data_slot_times(times[0])->slots == client::account_slots_mask);
        BOOST_TEST(client::read_account_data_slot_times(times[1])->slots == client::character_slots_told);
        BOOST_TEST(at(told, Opcode::SMSG_ALL_ACHIEVEMENT_DATA) < made);
    }
    auto const place = client::read_login_verify_world(play.heard(7, Opcode::SMSG_LOGIN_VERIFY_WORLD).at(0)).value();
    BOOST_TEST(place.map == 0U);
    BOOST_TEST(place.x == home_x);

    auto const self = client::read_create_active_player(told[made].body);
    BOOST_REQUIRE_MESSAGE(self, (self ? "" : self.error()));
    BOOST_TEST(self->guid == 7U);
    BOOST_TEST((self->flags & 1) == 1); // itself
    BOOST_TEST(self->movement.x == home_x);
    BOOST_TEST(self->movement.z == home_z);
    auto const known = play.known(7);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_HEALTH) == 60U);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_MAXHEALTH) == 60U);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_MAXPOWER2) == 1000U); // a warrior
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_LEVEL) == 1U);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_BYTES_0) == 0x01000101U);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_DISPLAYID) == 49U);
    BOOST_TEST(known.value(7, Field::UNIT_FIELD_FACTIONTEMPLATE) == 1U);
    BOOST_TEST(known.value(7, Field::PLAYER_BYTES) == 0x04030201U);
    BOOST_TEST(known.value(7, Field::PLAYER_BYTES_2) == 0x02000005U); // its beard; not rested
    BOOST_TEST(known.value(7, Field::PLAYER_NEXT_LEVEL_XP) == 400U);
    BOOST_TEST(known.value(7, Field::PLAYER_SKILL_INFO_1_1) == 98U); // Common: it reads what the others say
}

// The first time alone. It is rooted until its client says that the film is over: with the root of a logout, it is that one's to free it.
BOOST_DATA_TEST_CASE(the_first_time_it_sees_the_film_of_its_race, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    auto tables = std::make_shared<Tables>();
    tables->set_film(version, 1, 81);
    tables->set_class_film(version, 1, 0); // it has none of its own
    tables->set_class_film(version, 6, 165);
    play.world->set_tables(tables);
    auto who = Play::character(7);
    who.progress.played_total = 0;
    play.enter(who);
    BOOST_REQUIRE(play.heard(7, Opcode::SMSG_TRIGGER_CINEMATIC).size() == 1U);
    BOOST_TEST((play.heard(7, Opcode::SMSG_TRIGGER_CINEMATIC).at(0) == client::write_trigger_cinematic(81)));
    auto const film = at(play.told, Opcode::SMSG_TRIGGER_CINEMATIC);
    auto const states = at(play.told, Opcode::SMSG_INIT_WORLD_STATES);
    BOOST_TEST(film == (version == Expansion::wotlk ? states - 1 : states + 1));
    auto const root = at(play.told, Opcode::SMSG_FORCE_MOVE_ROOT);
    BOOST_TEST(at(play.told, Opcode::SMSG_UPDATE_OBJECT) < root);
    MovementInfo here;
    here.flags = f::root;
    here.time = 5000;
    here.x = home_x;
    here.y = home_y;
    here.z = home_z;
    auto const order = client::read_move_order(play.told[root].body).value();
    play.say(7, Opcode::CMSG_FORCE_MOVE_ROOT_ACK, client::write_move_order_ack({7, order.counter, here}));
    play.say(7, Opcode::CMSG_NEXT_CINEMATIC_CAMERA);
    play.wait(60s);
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_UNROOT).empty());
    play.move(7, Opcode::MSG_MOVE_HEARTBEAT, home_x + 5, 9000, f::forward);
    BOOST_TEST(play.state(7)->place.pos_x == home_x);
    play.say(7, Opcode::CMSG_COMPLETE_CINEMATIC);
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == 1U);
    play.say(7, Opcode::CMSG_COMPLETE_CINEMATIC);
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == 1U);
    play.move(7, Opcode::MSG_MOVE_HEARTBEAT, home_x + 5, 10'000, f::forward);
    BOOST_TEST(play.state(7)->place.pos_x == home_x + 5);

    // As it was saved, it comes back: no film any more.
    auto const saved = play.state(7).value();
    play.remove(7);
    play.told.clear();
    play.enter(saved);
    BOOST_TEST(play.heard(7, Opcode::SMSG_TRIGGER_CINEMATIC).empty());
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_ROOT).empty());

    auto other = Play::character(8, home_x, home_y, 1, 6);
    other.progress.played_total = 0;
    play.enter(other);
    BOOST_TEST((play.heard(8, Opcode::SMSG_TRIGGER_CINEMATIC).at(0) == client::write_trigger_cinematic(165)));
    play.say(8, Opcode::CMSG_LOGOUT_REQUEST);
    play.say(8, Opcode::CMSG_COMPLETE_CINEMATIC);
    BOOST_TEST(play.heard(8, Opcode::SMSG_FORCE_MOVE_UNROOT).empty());
}

// Its client never says that the film is over.
BOOST_DATA_TEST_CASE(a_film_does_not_root_for_ever, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    auto tables = std::make_shared<Tables>();
    tables->set_film(version, 1, 81);
    play.world->set_tables(tables);
    auto who = Play::character(7);
    who.progress.played_total = 0;
    play.enter(who);
    play.wait(290s);
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_UNROOT).empty());
    play.wait(15s);
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_UNROOT).size() == 1U);
}

BOOST_DATA_TEST_CASE(without_the_data_of_the_client_there_is_no_film, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    auto who = Play::character(7);
    who.progress.played_total = 0;
    play.enter(who);
    BOOST_TEST(play.heard(7, Opcode::SMSG_TRIGGER_CINEMATIC).empty());
    BOOST_TEST(play.heard(7, Opcode::SMSG_FORCE_MOVE_ROOT).empty()); // nobody would free it
}

// In the order of the official servers, each version's own; what is missing beside theirs is what nobody has here yet.
BOOST_DATA_TEST_CASE(a_login_in_the_order_of_the_official_servers, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(7);
    std::vector<std::string> names;
    for (auto const& one : play.told)
        if (client::present(one.opcode))
            names.emplace_back(client::to_string(one.opcode));
    std::vector<std::string> const classic{"SMSG_LOGIN_VERIFY_WORLD", "SMSG_ACCOUNT_DATA_TIMES", "SMSG_FRIEND_LIST", "SMSG_IGNORE_LIST",
        "SMSG_SET_REST_START", "SMSG_BINDPOINTUPDATE", "SMSG_INITIAL_SPELLS", "SMSG_ACTION_BUTTONS", "SMSG_INITIALIZE_FACTIONS",
        "SMSG_INIT_WORLD_STATES", "SMSG_LOGIN_SETTIMESPEED", "SMSG_UPDATE_OBJECT"};
    std::vector<std::string> const tbc{"MSG_SET_DUNGEON_DIFFICULTY", "SMSG_LOGIN_VERIFY_WORLD", "SMSG_ACCOUNT_DATA_TIMES",
        "SMSG_FEATURE_SYSTEM_STATUS", "SMSG_CONTACT_LIST", "SMSG_SET_REST_START", "SMSG_BINDPOINTUPDATE", "SMSG_INITIAL_SPELLS",
        "SMSG_SEND_UNLEARN_SPELLS", "SMSG_ACTION_BUTTONS", "SMSG_INITIALIZE_FACTIONS", "SMSG_INIT_WORLD_STATES", "SMSG_LOGIN_SETTIMESPEED",
        "SMSG_UPDATE_OBJECT", "SMSG_TIME_SYNC_REQ"};
    std::vector<std::string> const wotlk{"SMSG_ACCOUNT_DATA_TIMES", "MSG_SET_DUNGEON_DIFFICULTY", "SMSG_LOGIN_VERIFY_WORLD",
        "SMSG_ACCOUNT_DATA_TIMES", "SMSG_FEATURE_SYSTEM_STATUS", "SMSG_CONTACT_LIST", "SMSG_TALENT_UPDATE", "SMSG_BINDPOINTUPDATE",
        "SMSG_INSTANCE_DIFFICULTY", "SMSG_INITIAL_SPELLS", "SMSG_SEND_UNLEARN_SPELLS", "SMSG_ACTION_BUTTONS", "SMSG_INITIALIZE_FACTIONS",
        "SMSG_INIT_WORLD_STATES", "SMSG_ALL_ACHIEVEMENT_DATA", "SMSG_LOGIN_SETTIMESPEED", "SMSG_UPDATE_OBJECT", "SMSG_TIME_SYNC_REQ",
        "SMSG_AURA_UPDATE_ALL"}; // it has none: told all the same
    BOOST_TEST(names == (version == Expansion::classic ? classic : version == Expansion::tbc ? tbc : wotlk), boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(what_its_client_asks_is_answered, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(7);
    play.wait(5s);
    play.told.clear();
    play.say(7, Opcode::CMSG_PLAYED_TIME, version == Expansion::wotlk ? Bytes{1} : Bytes{});
    auto const played = play.heard(7, Opcode::SMSG_PLAYED_TIME).at(0);
    BOOST_TEST((played.at(0) == 105 && played.at(4) == 45)); // what it had, and 5 s
    play.say(7, Opcode::CMSG_QUERY_TIME);
    BOOST_TEST(play.heard(7, Opcode::SMSG_QUERY_TIME_RESPONSE).size() == 1U);
    play.say(7, Opcode::CMSG_REQUEST_RAID_INFO);
    BOOST_TEST(play.heard(7, Opcode::SMSG_RAID_INSTANCE_INFO).size() == 1U);
    play.say(7, Opcode::CMSG_GMTICKET_GETTICKET);
    BOOST_TEST(play.heard(7, Opcode::SMSG_GMTICKET_GETTICKET).size() == 1U);
    play.say(7, Opcode::CMSG_NAME_QUERY, client::write_player_login(7));
    auto const name = client::read_name_query_response(play.heard(7, Opcode::SMSG_NAME_QUERY_RESPONSE).at(0)).value();
    BOOST_TEST(name.name == "Playerh");
    BOOST_TEST(name.race == 1);
    play.say(7, Opcode::CMSG_NAME_QUERY, client::write_player_login(9));
    BOOST_TEST(play.heard(7, Opcode::SMSG_NAME_QUERY_RESPONSE).size() == 1U); // nobody here knows whether it exists
    play.say(7, Opcode::CMSG_ZONEUPDATE, {40, 0, 0, 0});
    BOOST_TEST(play.state(7)->place.zone_id == 40);
}

// Without the client's data, the races of the game are known; with them, they are the client's.
BOOST_AUTO_TEST_CASE(the_tables_with_and_without_the_clients_data)
{
    auto const without = Tables::read("no-such-folder");
    auto const* const real = std::getenv("CM_REAL_CLIENT_DATA");
    auto const with = real != nullptr ? Tables::read(real) : without;
    for (auto const version : versions)
    {
        BOOST_TEST(without->why_not(version).contains("cm_extract"), without->why_not(version));
        BOOST_TEST(without->emote(version, 101).emote == 0U);
        BOOST_TEST(without->film(version, 3, 1) == 0U);
        for (std::uint8_t race = 1; race <= 11; ++race)
        {
            auto const one = without->race(version, race);
            BOOST_TEST(one.has_value() == (race != 9));
            if (!one || (version == Expansion::classic && race > 9))
                continue;
            auto const same = with->race(version, race).value();
            BOOST_TEST((same.display == one->display));
            BOOST_TEST(same.faction == one->faction);
            BOOST_TEST((same.side == one->side));
        }
        if (real != nullptr)
        {
            BOOST_TEST(with->why_not(version) == "");
            BOOST_TEST(with->emote(version, 101).emote == 3U); // /wave
            BOOST_TEST(with->emote(version, 34).lasts);        // /dance
            BOOST_TEST(with->film(version, 3, 1) == 41U);
            BOOST_TEST(with->film(version, 7, 1) == 101U);
            BOOST_TEST(with->film(version, 7, 6) == (version == Expansion::wotlk ? 165U : 101U)); // a death knight
        }
    }
    // Every character a player may make has its line.
    for (auto const& [race, classes] : std::map<int, std::vector<int>>{{1, {1, 2, 4, 5, 8, 9}}, {2, {1, 3, 4, 7, 9}}, {3, {1, 2, 3, 4, 5}}, {4, {1, 3, 4, 5, 11}},
             {5, {1, 4, 5, 8, 9}}, {6, {1, 3, 7, 11}}, {7, {1, 4, 8, 9}}, {8, {1, 3, 4, 5, 7, 8}}, {10, {2, 3, 4, 5, 8, 9}}, {11, {1, 2, 3, 5, 7, 8}}})
        for (auto const class_id : classes)
        {
            auto const stat = rules::original_game(Expansion::wotlk).stats.of(Expansion::wotlk, static_cast<std::uint8_t>(race), static_cast<std::uint8_t>(class_id));
            BOOST_TEST_REQUIRE(stat.has_value(), "race " << race << ", class " << class_id);
            BOOST_TEST((stat->mana == 0) == (class_id == 1 || class_id == 4));
            BOOST_TEST(rules::original_game(Expansion::wotlk).stats.of(Expansion::wotlk, static_cast<std::uint8_t>(race), 6)->health > 3000U);
        }
}

BOOST_AUTO_TEST_CASE(one_whose_race_is_unknown_does_not_come_in)
{
    Play play{Expansion::wotlk};
    BOOST_TEST(!play.world->enter(107, Play::character(7, home_x, home_y, 9), {}, play.now));
    BOOST_TEST(play.world->size() == 0U);
}

BOOST_AUTO_TEST_CASE(what_it_says_that_makes_no_sense_is_ignored)
{
    for (auto const version : versions)
    {
        Play play{version};
        play.enter(7);
        for (std::uint32_t number = 0; number < 0x600; ++number)
            for (auto const& body : {Bytes{}, Bytes{1}, Bytes(7, 0xFF), Bytes(60, 0x7F)})
                play.world->packet(7, static_cast<std::uint16_t>(number), body, play.now);
        play.turn();
        BOOST_TEST(play.world->size() == 1U);
        BOOST_TEST(play.state(7)->place.pos_x == home_x);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(walking)

BOOST_DATA_TEST_CASE(a_movement_is_kept_and_told_at_once_to_those_who_see_it, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 10);
    play.turn();
    play.told.clear();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    play.now += 500ms;
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 3.5F, 5500, f::forward);
    play.now += 137ms; // it comes late: its own time is what counts
    play.move(1, Opcode::MSG_MOVE_STOP, home_x + 4, 5570);
    auto const start = play.moves(2, Opcode::MSG_MOVE_START_FORWARD);
    auto const beat = play.moves(2, Opcode::MSG_MOVE_HEARTBEAT);
    auto const stop = play.moves(2, Opcode::MSG_MOVE_STOP);
    BOOST_REQUIRE((start.size() == 1 && beat.size() == 1 && stop.size() == 1)); // without waiting for a turn
    BOOST_TEST(start[0].flags == f::forward);
    BOOST_TEST(beat[0].x == home_x + 3.5F);
    BOOST_TEST(beat[0].time - start[0].time == 500U);
    BOOST_TEST(stop[0].time - beat[0].time == 70U);
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_HEARTBEAT).empty()); // never its own
    // Two in one instant: the clients do nothing with the second one, if it is not later.
    play.move(1, Opcode::MSG_MOVE_START_BACKWARD, home_x + 4, 6000, f::backward);
    play.move(1, Opcode::MSG_MOVE_START_TURN_LEFT, home_x + 4, 6000, f::backward | f::turn_left);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_START_TURN_LEFT).at(0).time == play.moves(2, Opcode::MSG_MOVE_START_BACKWARD).at(0).time + 1);
    auto const state = play.state(1).value();
    BOOST_TEST(state.place.pos_x == home_x + 4);
    BOOST_TEST(state.place.orientation == 1.5);
    BOOST_TEST(state.place.zone_id == 12);
    BOOST_TEST(state.progress.health == 60);
}

// The first movement after a stand waits, so that the others' clients have a margin for the whole run: Retention.h.
BOOST_DATA_TEST_CASE(who_sets_off_is_told_a_moment_later_with_its_true_time, boost::unit_test::data::make(versions), version)
{
    Play play{version, WorldRules{}};
    play.enter(1);
    play.enter(2, home_x + 10);
    play.turn();
    play.told.clear();
    auto const began = play.now;
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    BOOST_TEST(play.state(1)->place.pos_x == home_x);
    BOOST_TEST((play.world->next_release() == began + 150ms));
    play.now += 100ms;
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 0.7F, 5100, f::forward);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 0.7F); // itself is there at once
    play.world->release(began + 149ms);
    BOOST_TEST(play.told.empty());
    play.world->release(began + 150ms);
    BOOST_TEST(!play.world->next_release().has_value());
    auto const start = play.moves(2, Opcode::MSG_MOVE_START_FORWARD);
    auto const beat = play.moves(2, Opcode::MSG_MOVE_HEARTBEAT);
    BOOST_TEST_REQUIRE((start.size() == 1U && beat.size() == 1U)); // what followed goes with it, after it
    BOOST_TEST((play.told.front().opcode == Opcode::MSG_MOVE_START_FORWARD));
    BOOST_TEST(beat[0].time - start[0].time == 100U); // no pace is changed
    // On its way nothing waits; a stop neither.
    play.now = began + 300ms;
    play.move(1, Opcode::MSG_MOVE_START_TURN_LEFT, home_x + 2, 5300, f::forward | f::turn_left);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_START_TURN_LEFT).size() == 1U);
    play.move(1, Opcode::MSG_MOVE_STOP, home_x + 2, 5310);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_STOP).size() == 1U);
    // Nor a look around while it stands.
    play.move(1, Opcode::MSG_MOVE_SET_FACING, home_x + 2, 5320);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_SET_FACING).size() == 1U);
}

BOOST_DATA_TEST_CASE(short_steps_are_held_each_and_stay_in_order, boost::unit_test::data::make(versions), version)
{
    Play play{version, WorldRules{}};
    play.enter(1);
    play.enter(2, home_x + 10);
    play.turn();
    play.told.clear();
    auto const began = play.now;
    std::uint32_t time = 5000;
    for (int step = 0; step < 4; ++step) // a step of 30 ms every 60 ms
    {
        play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x + static_cast<float>(step), time, f::forward);
        play.now += 30ms;
        play.move(1, Opcode::MSG_MOVE_STOP, home_x + static_cast<float>(step) + 0.2F, time += 30);
        play.now += 30ms;
        time += 30;
    }
    std::vector<std::size_t> told;
    for (int ms = 150; ms <= 330; ms += 60)
    {
        play.world->release(began + std::chrono::milliseconds{ms});
        told.push_back(play.told.size());
    }
    BOOST_TEST(told == (std::vector<std::size_t>{2, 4, 6, 8}), boost::test_tools::per_element());
    std::vector<Opcode> kinds;
    for (auto const& one : play.told)
        kinds.push_back(one.opcode);
    for (std::size_t i = 0; i < kinds.size(); ++i)
        BOOST_TEST((kinds[i] == (i % 2 == 0 ? Opcode::MSG_MOVE_START_FORWARD : Opcode::MSG_MOVE_STOP)));
    auto const starts = play.moves(2, Opcode::MSG_MOVE_START_FORWARD);
    for (std::size_t i = 1; i < starts.size(); ++i)
        BOOST_TEST(starts[i].time - starts[i - 1].time == 60U); // one clock for steps that follow each other
}

BOOST_DATA_TEST_CASE(what_is_held_goes_to_who_still_sees_it, boost::unit_test::data::make(versions), version)
{
    Play play{version, WorldRules{}};
    play.enter(1);
    play.enter(2, home_x + 10);
    play.enter(3, home_x + 20);
    play.turn();
    play.told.clear();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    play.remove(2);
    play.enter(4, home_x + 5); // its creation says it moves
    play.now += 150ms;
    play.world->release(play.now);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_START_FORWARD).size() == 0U);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_START_FORWARD).size() == 1U);
    BOOST_TEST(play.heard(4, Opcode::MSG_MOVE_START_FORWARD).size() == 0U);
    BOOST_TEST(play.known(4).there.at(1).motion.flags == f::forward);
    // Who leaves takes what it held with it.
    play.move(1, Opcode::MSG_MOVE_STOP, home_x + 1, 5150);
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x + 1, 5200, f::forward);
    play.remove(1);
    play.now += 150ms;
    play.world->release(play.now);
    BOOST_TEST(play.heard(3, Opcode::MSG_MOVE_START_FORWARD).size() == 1U);
    BOOST_TEST(!play.world->next_release().has_value());
}

BOOST_DATA_TEST_CASE(a_movement_that_cannot_be_is_ignored, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 1, 5000);
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 2, 4999); // back in time
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 1);
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, 20000, 5001); // out of the map
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, std::nanf(""), 5002);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 1);
    if (version == Expansion::wotlk)
    {
        play.enter(2);
        MovementInfo info;
        info.time = 6000;
        play.say(1, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, 2)); // another's
        BOOST_TEST(play.state(2)->place.pos_x == home_x);
        BOOST_TEST(play.state(1)->place.pos_x == home_x + 1);
    }
}

BOOST_AUTO_TEST_CASE(a_flood_of_movements_puts_its_player_out)
{
    Play play{Expansion::tbc};
    play.enter(1);
    for (std::uint32_t i = 0; i < 1000; ++i)
        play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 1, 5000 + i);
    BOOST_TEST(play.flooded.size() == 1U); // said once
}

BOOST_DATA_TEST_CASE(in_the_air_it_is_saved_where_it_last_stood, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 1, 5000, f::forward);
    play.move(1, Opcode::MSG_MOVE_JUMP, home_x + 2, 5100, f::forward | f::falling);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 1);
    play.move(1, Opcode::MSG_MOVE_FALL_LAND, home_x + 3, 5900, f::forward);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 3);
}

// Its clock is measured again only when it stands: changed on the way, the others would see it jump.
BOOST_AUTO_TEST_CASE(the_two_clocks)
{
    Play play{Expansion::tbc};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.told.clear();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    // The question of its entry: its client says 5 200 now, a tenth of a second after we asked.
    play.say(1, Opcode::CMSG_TIME_SYNC_RESP, client::write_time_sync_response({0, 5200}));
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 1, 5100, f::forward);
    play.move(1, Opcode::MSG_MOVE_STOP, home_x + 2, 5200);
    auto const start = play.moves(2, Opcode::MSG_MOVE_START_FORWARD).at(0).time;
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_HEARTBEAT).at(0).time - start == 100U);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_STOP).at(0).time - start == 200U);
    play.now += 1s;
    play.told.clear();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x + 2, 6250, f::forward);
    // We asked at -100 ms, it came back at 0: it was 5 200 at -50.
    auto const ours = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(play.now.time_since_epoch()).count());
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_START_FORWARD).at(0).time == ours);
    // One whose clock runs is not believed.
    play.told.clear();
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 3, 9250, f::forward);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_HEARTBEAT).at(0).time <= ours + 1);
}

// Every 49 days, the clock of the clients and ours begin again.
BOOST_AUTO_TEST_CASE(the_clocks_turn_over)
{
    Play play{Expansion::tbc};
    play.now = Clock::time_point{std::chrono::milliseconds{(std::int64_t{1} << 32) - 250}};
    play.enter(1);
    play.enter(2);
    play.turn(); // 150 ms before
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 0xFFFFFFF0, f::forward);
    play.now += 400ms;
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 3, 0xFFFFFFF0U + 400U, f::forward);
    auto const start = play.moves(2, Opcode::MSG_MOVE_START_FORWARD).at(0).time;
    BOOST_TEST(start > 0xFFFFFF00U);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_HEARTBEAT).at(0).time == start + 400U);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 3);
}

BOOST_DATA_TEST_CASE(its_clock_is_asked_again_and_again, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.wait(26s); // at once, after 5 s, then every 10
    std::vector<Bytes> wanted;
    if (version != Expansion::classic)
        for (std::uint32_t counter = 0; counter < 4; ++counter)
            wanted.push_back(client::write_time_sync_request(counter));
    BOOST_TEST((play.heard(1, Opcode::SMSG_TIME_SYNC_REQ) == wanted));
}

BOOST_DATA_TEST_CASE(a_time_that_was_skipped_is_told_and_no_more_than_went_by, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    play.now += 1s;
    play.say(1, Opcode::CMSG_MOVE_TIME_SKIPPED, client::write_time_skipped({1, 400}));
    play.say(1, Opcode::CMSG_MOVE_TIME_SKIPPED, client::write_time_skipped({1, 100'000}));
    auto const told = play.heard(2, Opcode::MSG_MOVE_TIME_SKIPPED);
    BOOST_REQUIRE(told.size() == 2U);
    BOOST_TEST(client::read_time_skipped_told(told[0])->ms == 400U);
    BOOST_TEST(client::read_time_skipped_told(told[1])->ms <= 1100U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(seeing)

BOOST_DATA_TEST_CASE(two_players_see_each_other_come_and_go, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(Play::character(2, home_x + 300, home_y, 3, 8)); // a dwarf, a mage
    play.turn();
    BOOST_TEST(play.known(1).there.size() == 1U); // itself
    std::uint32_t ms = 1000;
    for (float x = 290; x >= 90; x -= 10)
    {
        play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, ms += 500, f::forward);
        play.turn();
    }
    auto const known = play.known(1);
    BOOST_REQUIRE(known.there.contains(2));
    auto const& it = known.there.at(2);
    BOOST_TEST((it.flags & 1) == 0); // another
    BOOST_TEST(it.motion.flags == f::forward); // as it goes
    BOOST_TEST(std::abs(it.movement.x - (home_x + 100)) < 1);
    BOOST_TEST(known.value(2, Field::UNIT_FIELD_DISPLAYID) == 53U);
    BOOST_TEST(known.value(2, Field::UNIT_FIELD_HEALTH) > 0U);
    BOOST_TEST(known.value(2, Field::PLAYER_FIELD_COINAGE) == 0U);
    BOOST_TEST(!known.values.at(2).contains(client::slot(Field::PLAYER_NEXT_LEVEL_XP)->position)); // not its business
    BOOST_TEST(play.known(2).there.contains(1));
    // Seen until 125 yards.
    for (float x = 100; x <= 120; x += 10)
    {
        play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, ms += 500, f::forward);
        play.turn();
    }
    BOOST_TEST(play.known(1).there.contains(2));
    for (float x = 130; x <= 140; x += 10)
    {
        play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, ms += 500, f::forward);
        play.turn();
    }
    BOOST_TEST(!play.known(1).there.contains(2));
    BOOST_TEST(!play.known(2).there.contains(1));
    play.told.clear();
    play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + 141, ms += 500, f::forward);
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_HEARTBEAT).empty());
}

// Changed while they play, and none of them moves.
BOOST_DATA_TEST_CASE(a_server_where_one_sees_farther, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 200);
    play.turn();
    BOOST_TEST(!play.known(1).there.contains(2));
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::sight_distance, 210));
    BOOST_TEST(other.set(rules::Rule::sight_margin, 0));
    play.world->set_rules(other);
    play.turn();
    BOOST_TEST((play.known(1).there.contains(2) && play.known(2).there.contains(1)));
    play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + 215, 1000, f::forward); // no margin: gone at once
    play.turn();
    BOOST_TEST(!play.known(1).there.contains(2));
    play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + 110, 1500, f::forward);
    play.turn();
    BOOST_TEST(play.known(1).there.contains(2));
    play.world->set_rules({});
    play.turn();
    BOOST_TEST(play.known(1).there.contains(2)); // it was seen: until 125
    BOOST_TEST(other.set(rules::Rule::sight_distance, 50));
    play.world->set_rules(other);
    play.turn();
    BOOST_TEST((!play.known(1).there.contains(2) && !play.known(2).there.contains(1)));
}

// Who walks is looked for where it is now, not where it came in.
BOOST_AUTO_TEST_CASE(a_newcomer_sees_who_came_from_far)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    std::uint32_t ms = 1000;
    for (float x = 10; x <= 1000; x += 10)
        play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, ms += 500, f::forward);
    play.turn(); // it has looked around, and does not look again
    play.enter(2, home_x + 1010);
    play.enter(3);
    play.turn();
    BOOST_TEST(play.known(2).there.contains(1));
    BOOST_TEST(!play.known(3).there.contains(1));
}

BOOST_DATA_TEST_CASE(one_that_leaves_is_seen_no_more_and_may_come_back, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    BOOST_TEST(play.known(1).there.contains(2));
    play.remove(2);
    play.turn();
    BOOST_TEST(!play.known(1).there.contains(2));
    play.enter(2);
    play.remove(2); // before anyone was told
    play.turn();
    BOOST_TEST(!play.known(1).there.contains(2));
    play.enter(2);
    play.turn();
    BOOST_TEST(play.known(1).there.contains(2));
}

// Its creation is on the clock of its movements: later, they would come too late.
BOOST_DATA_TEST_CASE(a_newcomer_learns_how_it_moves_now, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 5000, f::forward);
    play.now += 300ms;
    play.enter(2);
    play.turn();
    auto const seen = play.known(2).there.at(1);
    BOOST_TEST(seen.motion.flags == f::forward);
    play.told.clear();
    play.now += 100ms;
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 3, 5500, f::forward);
    auto const next = play.moves(2, Opcode::MSG_MOVE_HEARTBEAT).at(0);
    BOOST_TEST(next.time - seen.motion.time == 200U); // it was told as it came in, a turn before
}

BOOST_AUTO_TEST_CASE(a_crowd_is_told_in_several_updates)
{
    Play play{Expansion::wotlk};
    for (Guid guid = 2; guid <= 151; ++guid)
        play.enter(guid);
    play.turn();
    play.told.clear();
    play.enter(1);
    play.turn();
    BOOST_TEST(play.known(1).there.size() == 151U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_UPDATE_OBJECT).size() == 3U); // itself and 64, 64, 22
}

BOOST_AUTO_TEST_CASE(two_maps_do_not_see_each_other)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    auto other = Play::character(2);
    other.place.map_id = 1;
    play.enter(other);
    play.turn();
    BOOST_TEST(play.known(1).there.size() == 1U);
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "anybody?");
    BOOST_TEST(play.lines(2).empty());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(talking)

BOOST_DATA_TEST_CASE(a_line_is_heard_around, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 20);
    play.enter(3, home_x + 200);
    play.enter(4, home_x + 400);
    play.turn();
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "Hello, here!");
    BOOST_REQUIRE(play.lines(1).size() == 1U); // its own client waits for it
    BOOST_REQUIRE(play.lines(2).size() == 1U);
    auto const line = play.lines(2)[0];
    BOOST_TEST(line.text == "Hello, here!");
    BOOST_TEST(line.sender == 1U);
    BOOST_TEST(line.language == client::language_common);
    BOOST_TEST((line.type == ChatType::CHAT_MSG_SAY));
    BOOST_TEST(play.lines(3).empty());
    play.talk(1, ChatType::CHAT_MSG_YELL, client::language_common, "Hello, there!");
    BOOST_TEST(play.lines(3).size() == 1U);
    BOOST_TEST(play.lines(4).empty());
}

BOOST_DATA_TEST_CASE(voices_of_another_server, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 20);
    play.enter(3, home_x + 40);
    play.turn();
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::chat_say_distance, 10));
    BOOST_TEST(other.set(rules::Rule::chat_yell_distance, 30));
    BOOST_TEST(other.set(rules::Rule::chat_emote_distance, 50));
    play.world->set_rules(other);
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "Low");
    BOOST_TEST((play.lines(1).size() == 1U && play.lines(2).empty()));
    play.talk(1, ChatType::CHAT_MSG_YELL, client::language_common, "Loud");
    BOOST_TEST((play.lines(2).size() == 1U && play.lines(3).empty()));
    play.say(1, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({101, 0, 0}));
    BOOST_TEST(play.heard(3, Opcode::SMSG_TEXT_EMOTE).size() == 1U);
    play.talk(1, ChatType::CHAT_MSG_EMOTE, client::language_common, "thinks.");
    BOOST_TEST(play.lines(3).size() == 1U);
}

BOOST_DATA_TEST_CASE(a_language_it_does_not_know_is_refused, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(Play::character(2, home_x, home_y, 2)); // an orc
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_orcish, "Lok'tar!");
    play.talk(1, ChatType::CHAT_MSG_SAY, 99, "?");
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_universal, "Do you all understand?");
    BOOST_TEST(play.lines(2).empty());
    BOOST_TEST(play.heard(1, Opcode::SMSG_NOTIFICATION).size() == 3U);
    play.enter(Play::character(4), {.account = 4, .security = 1, .expansion = version, .mute_remaining_s = 0, .flags = 0});
    play.talk(4, ChatType::CHAT_MSG_SAY, client::language_universal, "I do.");
    BOOST_TEST(play.lines(2).size() == 1U);
    play.told.clear();
    play.remove(4);
    play.talk(2, ChatType::CHAT_MSG_SAY, client::language_orcish, "Lok'tar!");
    BOOST_TEST(play.lines(1).size() == 1U); // and its client makes nothing of it
    // What one does: its side reads it, the other sees only that it does something, and its client says so.
    play.enter(Play::character(3, home_x + 200, home_y, 1)); // too far
    play.talk(2, ChatType::CHAT_MSG_EMOTE, client::language_orcish, "growls.");
    BOOST_REQUIRE(play.lines(2).size() == 2U);
    BOOST_TEST(play.lines(2)[1].text == "growls.");
    BOOST_REQUIRE(play.lines(1).size() == 2U);
    auto const strange = play.lines(1)[1];
    BOOST_TEST((strange.type == ChatType::CHAT_MSG_EMOTE));
    BOOST_TEST(strange.sender == 2U);
    BOOST_TEST(strange.text.empty());
    BOOST_TEST(play.lines(3).empty());
}

BOOST_AUTO_TEST_CASE(what_is_not_said_around)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    play.enter(2);
    play.talk(1, ChatType::CHAT_MSG_GUILD, client::language_common, "guild?"); // the social service's
    BOOST_TEST(play.lines(2).empty());
    BOOST_TEST(play.lines(1).empty());
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, std::string(300, 'x'));
    BOOST_TEST(play.lines(2).at(0).text.size() == 255U);
}

// A player's line is said, whatever it begins with; a game master's is a command.
BOOST_DATA_TEST_CASE(commands_are_for_game_masters, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(Play::character(2), {.account = 2, .security = 1, .expansion = version, .mute_remaining_s = 0, .flags = 0});
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "!Help me");
    play.talk(1, ChatType::CHAT_MSG_YELL, client::language_common, ".o");
    BOOST_REQUIRE(play.lines(2).size() == 2U);
    BOOST_TEST(play.lines(2)[0].text == "!Help me");
    BOOST_TEST(play.lines(2)[1].text == ".o");
    BOOST_TEST(play.lines(1).size() == 2U);
    play.told.clear();
    play.talk(2, ChatType::CHAT_MSG_GUILD, client::language_common, ".teleport");
    play.talk(2, ChatType::CHAT_MSG_SAY, client::language_common, ".teleport");
    BOOST_TEST(play.lines(1).empty());
    BOOST_REQUIRE(play.lines(2).size() == 2U); // no such command, twice
    BOOST_TEST((play.lines(2)[0].type == ChatType::CHAT_MSG_SYSTEM));
}

BOOST_DATA_TEST_CASE(how_far_its_target_is, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    link::msg::AccountFact const master{.account = 1, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0};
    play.enter(Play::character(1), master);
    auto other = Play::character(2, home_x + 30, home_y + 40);
    other.place.pos_z = home_z - 120;
    play.enter(other);
    play.enter(3, home_x + 300);
    auto elsewhere = Play::character(4);
    elsewhere.place.map_id = 1;
    play.enter(elsewhere);
    play.turn();
    BOOST_TEST(play.asks(".distance") == "Take a target first, or say a name: .distance Bob");
    play.takes(2);
    BOOST_TEST(play.asks(".dist") == "Playerc: 130.00 yards; 50.00 on the ground, 120.00 lower. You do not see it.");
    BOOST_TEST(play.asks(".dist playerd") == "Playerd: 300.00 yards; 300.00 on the ground, 0.00 higher. You do not see it.");
    BOOST_TEST(play.asks(".dist Playere") == "Playere is not on this map.");
    BOOST_TEST(play.asks(".dist Nobody") == "Nobody of this name is in the world.");
    // Whoever sees it knows its target.
    play.told.clear();
    play.takes(1);
    BOOST_TEST(play.asks(".dist") == "Playerb: 0.00 yards; 0.00 on the ground, 0.00 higher.");
    play.takes(4); // of its group, clicked in its list
    BOOST_TEST(play.asks(".dist") == "Playere is not on this map.");
    play.takes(77); // nobody
    BOOST_TEST(play.asks(".dist") == "Take a target first, or say a name: .distance Bob");
    play.takes(2);
    play.say(1, Opcode::CMSG_SET_SELECTION, {1, 2, 3}); // no GUID: nothing changes
    BOOST_TEST(play.asks(".dist").starts_with("Playerc: 130"));
    play.takes(0);
    BOOST_TEST(play.asks(".dist").starts_with("Take a target"));
}

BOOST_DATA_TEST_CASE(whoever_sees_it_knows_its_target, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2, home_x + 10);
    play.turn();
    play.say(1, Opcode::CMSG_SET_SELECTION, client::write_set_selection(2));
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_FIELD_TARGET) == 2U);
    play.enter(3); // later
    play.turn();
    BOOST_TEST(play.known(3).value(1, Field::UNIT_FIELD_TARGET) == 2U);
    play.say(1, Opcode::CMSG_SET_SELECTION, client::write_set_selection(0));
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_FIELD_TARGET) == 0U);
    BOOST_TEST(play.known(3).value(1, Field::UNIT_FIELD_TARGET) == 0U);
}

BOOST_AUTO_TEST_CASE(one_that_is_muted_says_nothing_until_then)
{
    Play play{Expansion::wotlk};
    play.enter(Play::character(1), {.account = 1, .security = 0, .expansion = Expansion::wotlk, .mute_remaining_s = 60, .flags = 0});
    play.enter(2);
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "hey");
    play.say(1, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({101, 0, 0}));
    BOOST_TEST(play.lines(2).empty());
    BOOST_TEST(play.heard(2, Opcode::SMSG_TEXT_EMOTE).empty());
    BOOST_TEST(play.heard(1, Opcode::SMSG_CHAT_RESTRICTED).size() == 2U);
    play.now += 60s;
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "hey");
    BOOST_TEST(play.lines(2).size() == 1U);
}

// While it plays: both ways, and from when it was said.
BOOST_AUTO_TEST_CASE(one_is_silenced_and_speaks_again_while_it_plays)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    play.enter(2);
    play.now += 1h;
    link::msg::AccountFact account{.account = 1, .security = 0, .expansion = Expansion::wotlk, .mute_remaining_s = 60, .flags = 0};
    play.world->set_account(1, account, play.now);
    play.world->set_account(99, account, play.now); // nobody
    play.now += 59s;
    play.talk(1, ChatType::CHAT_MSG_YELL, client::language_common, "hey");
    BOOST_TEST(play.lines(2).empty());
    account.mute_remaining_s = 0;
    play.world->set_account(1, account, play.now);
    play.talk(1, ChatType::CHAT_MSG_YELL, client::language_common, "hey");
    BOOST_TEST(play.lines(2).size() == 1U);
}

BOOST_DATA_TEST_CASE(an_emote_is_played_and_named, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.say(1, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({101, 0, 2}));
    auto const line = client::read_text_emote_line(play.heard(2, Opcode::SMSG_TEXT_EMOTE).at(0)).value();
    BOOST_TEST(line.target_name == "Playerc");
    BOOST_TEST(line.text_emote == 101U);
    BOOST_TEST(client::read_emote_played(play.heard(2, Opcode::SMSG_EMOTE).at(0))->emote == 3U);
    // A dance lasts, until it goes.
    play.say(1, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({34, 0, 0}));
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_NPC_EMOTESTATE) == 10U);
    play.move(1, Opcode::MSG_MOVE_SET_FACING, home_x, 1000);
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_NPC_EMOTESTATE) == 10U);
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 1100, f::forward);
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_NPC_EMOTESTATE) == 0U);
}

BOOST_DATA_TEST_CASE(it_sits_and_gets_up_when_it_goes, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.say(1, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(1));
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::UNIT_FIELD_BYTES_1) == 1U);
    play.told.clear();
    play.say(1, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(7)); // dead: not for it to say
    BOOST_TEST(play.told.size() == 1U); // refused, aloud
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_UPDATE_OBJECT).empty());
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 1100, f::forward);
    BOOST_TEST((play.state(1).has_value()));
    play.turn();
    auto const update = client::read_values_update(play.heard(2, Opcode::SMSG_UPDATE_OBJECT).at(0)).value();
    BOOST_TEST(update.guid == 1U);
    BOOST_TEST(update.set.at(client::slot(Field::UNIT_FIELD_BYTES_1)->position));
    BOOST_TEST(update.values.at(client::slot(Field::UNIT_FIELD_BYTES_1)->position) == 0U);
}

// A client waits for every name of a list before it shows the list, and takes out of it the one that has none.
BOOST_DATA_TEST_CASE(the_name_of_one_that_never_came_in, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    for (Guid const guid : {1U, 2U, 3U})
    {
        play.enter(guid);
        play.say(guid, Opcode::CMSG_NAME_QUERY, client::write_player_login(50));
    }
    play.say(1, Opcode::CMSG_NAME_QUERY, client::write_player_login(51));
    play.say(1, Opcode::CMSG_NAME_QUERY, client::write_player_login(0));
    BOOST_TEST((play.asked == std::vector<Guid>{50, 51})); // once each
    play.wait(60s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_NAME_QUERY_RESPONSE).empty()); // it is not said to be nobody before that is known
    play.remove(3);
    play.named({.guid = 50, .name = "Zoe", .race = 1, .gender = 1, .class_id = 8, .declined_names = {}});
    for (Guid const guid : {1U, 2U})
    {
        auto const told = client::read_name_query_response(play.heard(guid, Opcode::SMSG_NAME_QUERY_RESPONSE).at(0)).value();
        BOOST_TEST(told.guid == 50U);
        BOOST_TEST(told.name == "Zoe");
        BOOST_TEST(told.class_id == 8);
    }
    BOOST_TEST(play.heard(3, Opcode::SMSG_NAME_QUERY_RESPONSE).empty());
    play.named({.guid = 51, .name = {}, .race = 0, .gender = 0, .class_id = 0, .declined_names = {}});
    auto const nobody = play.heard(1, Opcode::SMSG_NAME_QUERY_RESPONSE).at(1);
    BOOST_TEST(client::read_name_query_response(nobody).value().name.empty());
    // As each client reads it: a number, then no name; 3.3.5a: a packed one, then "it failed", and nothing more.
    BOOST_TEST((version == Expansion::wotlk ? nobody == Bytes{1, 51, 1} : nobody.at(0) == 51 && nobody.at(8) == 0));
}

// Renamed at its characters: its old name is nowhere any more. One that plays keeps its own.
BOOST_DATA_TEST_CASE(the_name_of_one_that_was_renamed, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.remove(1);
    play.say(2, Opcode::CMSG_NAME_QUERY, client::write_player_login(1));
    BOOST_TEST(client::read_name_query_response(play.heard(2, Opcode::SMSG_NAME_QUERY_RESPONSE).at(0)).value().name == "Playerb");
    play.world->renamed(1);
    play.world->renamed(2);
    play.say(2, Opcode::CMSG_NAME_QUERY, client::write_player_login(1));
    play.say(2, Opcode::CMSG_NAME_QUERY, client::write_player_login(2));
    BOOST_TEST((play.asked == std::vector<Guid>{1}));
    play.named({.guid = 1, .name = "Zoe", .race = 1, .gender = 1, .class_id = 8, .declined_names = {}});
    auto const told = play.heard(2, Opcode::SMSG_NAME_QUERY_RESPONSE);
    BOOST_REQUIRE(told.size() == 3U);
    BOOST_TEST(client::read_name_query_response(told[1]).value().name == "Playerc");
    BOOST_TEST(client::read_name_query_response(told[2]).value().name == "Zoe");
}

BOOST_DATA_TEST_CASE(what_is_known_of_it_from_afar, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(Play::character(1, home_x, home_y, 2), {.account = 9, .security = 0, .expansion = version, .mute_remaining_s = 0, .flags = 0});
    auto const first = play.facts(1).value();
    BOOST_TEST(first.name == "Playerb");
    BOOST_TEST(first.race == 2);
    BOOST_TEST(first.zone == 12U);
    BOOST_TEST((first.faction == link::Faction::horde));
    BOOST_TEST((first.languages == std::vector<std::uint32_t>{client::language_orcish}));
    BOOST_TEST(!first.afk);
    BOOST_TEST(play.world->account(1) == 9U);
    BOOST_TEST(!play.facts(2).has_value());
    BOOST_TEST(play.changed.empty());

    play.say(1, Opcode::CMSG_ZONEUPDATE, {40, 0, 0, 0});
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "tea");
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "more tea"); // still away
    BOOST_TEST(play.changed.size() == 3U);
    auto now = play.facts(1).value();
    BOOST_TEST(now.zone == 40U);
    BOOST_TEST(now.afk);
    BOOST_TEST(now.away_message == "more tea");
    play.talk(1, ChatType::CHAT_MSG_DND, client::language_common, "a fight");
    now = play.facts(1).value();
    BOOST_TEST(!now.afk);
    BOOST_TEST(now.dnd);
    play.talk(1, ChatType::CHAT_MSG_DND, client::language_common, "");
    now = play.facts(1).value();
    BOOST_TEST(!now.dnd);
    BOOST_TEST(now.away_message.empty());
}

// Above its head for the others, and what its own client looks at before it shows anything of a guild.
BOOST_DATA_TEST_CASE(its_guild_shows, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.world->set_guild(1, 11, 3);
    play.world->set_guild(99, 11, 3); // nobody
    play.turn();
    for (Guid const who : {1U, 2U})
    {
        BOOST_TEST(play.known(who).value(1, Field::PLAYER_GUILDID) == 11U);
        BOOST_TEST(play.known(who).value(1, Field::PLAYER_GUILDRANK) == 3U);
    }
    play.world->set_guild(1, 0, 0);
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::PLAYER_GUILDID) == 0U);
}

BOOST_DATA_TEST_CASE(how_it_is_from_afar, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    auto const first = play.world->afar(1).value();
    BOOST_TEST(first.stats.max_health > 0U);
    BOOST_TEST(first.stats.health == first.stats.max_health);
    BOOST_TEST(first.stats.level == 1);
    BOOST_TEST(first.stats.zone == 12U);
    BOOST_TEST(first.stats.x == std::round(home_x));
    BOOST_TEST((first.stats.mask & link::msg::member_stat::status) != 0U);
    BOOST_TEST(first.stats.status == link::msg::member_status::online);
    BOOST_TEST((first.seen_by == std::vector<Guid>{2}));
    BOOST_TEST(!play.world->afar(3).has_value());
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "tea");
    BOOST_TEST(play.world->afar(1)->stats.status == (link::msg::member_status::online | link::msg::member_status::afk));
    play.talk(1, ChatType::CHAT_MSG_DND, client::language_common, "a fight");
    BOOST_TEST(play.world->afar(1)->stats.status == (link::msg::member_status::online | link::msg::member_status::dnd));
}

// Nothing kills yet, nor fights. The marks of the fight between players are not where they were in 3.3.5a, and the old ones mean nothing.
BOOST_DATA_TEST_CASE(dead_a_ghost_or_fighting, boost::unit_test::data::make(versions), version)
{
    VersionOf const scope{version};
    namespace is = link::msg::member_status;
    bool const wotlk = version == Expansion::wotlk;
    Fields fields;
    fields.set(Field::UNIT_FIELD_HEALTH, 1);
    BOOST_TEST(member_status(fields) == is::online);
    fields.set(Field::UNIT_FIELD_FLAGS, 0x1000);
    fields.set(Field::PLAYER_FLAGS, 0x80);
    BOOST_TEST(member_status(fields) == (wotlk ? is::online : is::online | is::pvp | is::ffa_pvp));
    if (wotlk)
    {
        fields.set(Field::UNIT_FIELD_BYTES_2, 0x0100);
        BOOST_TEST(member_status(fields) == (is::online | is::pvp));
        fields.set(Field::UNIT_FIELD_BYTES_2, 0x0400);
        BOOST_TEST(member_status(fields) == (is::online | is::ffa_pvp));
        fields.set(Field::UNIT_FIELD_BYTES_2, 0);
    }
    fields.set(Field::UNIT_FIELD_FLAGS, 0);
    fields.set(Field::PLAYER_FLAGS, 0);
    fields.set(Field::UNIT_FIELD_HEALTH, 0);
    BOOST_TEST(member_status(fields) == (is::online | is::dead));
    fields.set(Field::PLAYER_FLAGS, 0x10); // it released its body: a ghost, dead no more
    BOOST_TEST(member_status(fields) == (is::online | is::ghost));
}

BOOST_DATA_TEST_CASE(who_leads_its_group_is_marked, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "tea");
    play.world->set_group(1, 1, 0, true);
    play.world->set_group(99, 1, 0, true); // nobody
    play.turn();
    for (Guid const who : {1U, 2U})
        BOOST_TEST(play.known(who).value(1, Field::PLAYER_FLAGS) == 3U);
    play.world->set_group(1, 0, 0, false);
    play.turn();
    BOOST_TEST(play.known(2).value(1, Field::PLAYER_FLAGS) == 2U);
}

// Its client shows the box ticked, and the social service knows.
BOOST_AUTO_TEST_CASE(it_lets_itself_be_invited_to_raids_in_3_3_5a)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    BOOST_TEST(!play.facts(1)->low_level_raids);
    play.say(1, Opcode::CMSG_LOW_LEVEL_RAID, {1});
    play.turn();
    BOOST_TEST(play.facts(1)->low_level_raids);
    BOOST_TEST(play.changed.size() == 1U);
    BOOST_TEST(play.known(1).value(1, Field::PLAYER_FLAGS) == 0x10000U);
    play.say(1, Opcode::CMSG_LOW_LEVEL_RAID_USER, {0});
    BOOST_TEST(!play.facts(1)->low_level_raids);
}

BOOST_DATA_TEST_CASE(away_shows_with_its_lines, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "tea");
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "back soon");
    play.turn();
    BOOST_TEST(play.lines(2).at(0).tag == client::chat_tag::afk);
    BOOST_TEST((play.known(2).value(1, Field::PLAYER_FLAGS) & 2) == 2U);
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "");
    play.turn();
    BOOST_TEST((play.known(2).value(1, Field::PLAYER_FLAGS) & 2) == 0U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(leaving)

namespace
{

// As 2 sees it.
std::uint32_t seat_of_1(Play const& play)
{
    return play.known(2).value(1, Field::UNIT_FIELD_BYTES_1) & 0xFFU;
}

} // namespace

BOOST_DATA_TEST_CASE(a_logout_takes_20_seconds_seated, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.told.clear();
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST((play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(0, false)));
    auto const order = client::read_move_order(play.heard(1, Opcode::SMSG_FORCE_MOVE_ROOT).at(0)).value();
    MovementInfo here;
    here.flags = f::root;
    here.time = 5000;
    here.x = home_x;
    here.y = home_y;
    here.z = home_z;
    play.say(1, Opcode::CMSG_FORCE_MOVE_ROOT_ACK, client::write_move_order_ack({1, order.counter, here}));
    BOOST_TEST((play.moves(2, Opcode::MSG_MOVE_ROOT).at(0).flags & f::root) == f::root);
    play.wait(19s);
    BOOST_TEST(play.logged_out.empty());
    BOOST_TEST(play.state(1).has_value());
    // It said it stands: it does not walk any more.
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 5, 9000, f::forward);
    BOOST_TEST(play.state(1)->place.pos_x == home_x);
    play.wait(1s);
    BOOST_REQUIRE(play.logged_out.size() == 1U);
    BOOST_TEST(play.last->place.pos_x == home_x);
    BOOST_TEST(play.last->progress.played_total == 120);
    BOOST_TEST(play.last->progress.played_level == 60);
}

// It stays seated: the official servers free it and no more, in the three versions. Its client asks to get up when its player wants to go.
BOOST_DATA_TEST_CASE(a_logout_is_given_up, boost::unit_test::data::make(versions), version)
{
    Play play{version};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.turn();
    BOOST_TEST(seat_of_1(play) == 1U);
    BOOST_TEST((play.known(2).value(1, Field::UNIT_FIELD_FLAGS) & 0x40000) != 0U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_STANDSTATE_UPDATE).size() == 1U);
    BOOST_TEST(play.known(1).value(1, Field::PLAYER_FIELD_BYTES) == 4U); // its client knows it leaves
    auto const before = play.told.size();
    play.say(1, Opcode::CMSG_LOGOUT_CANCEL);
    BOOST_REQUIRE(play.told.size() == before + 2);
    BOOST_TEST((play.told[before].opcode == Opcode::SMSG_FORCE_MOVE_UNROOT));
    BOOST_TEST((play.told[before + 1].opcode == Opcode::SMSG_LOGOUT_CANCEL_ACK));
    play.wait(25s);
    BOOST_TEST(play.logged_out.empty());
    BOOST_TEST((play.known(2).value(1, Field::UNIT_FIELD_FLAGS) & 0x40000) == 0U);
    BOOST_TEST(play.known(1).value(1, Field::PLAYER_FIELD_BYTES) == 0U);
    BOOST_TEST(seat_of_1(play) == 1U);
    // It asks again: it sits, and is not told to.
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).size() == 2U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_STANDSTATE_UPDATE).size() == 1U);
    play.say(1, Opcode::CMSG_LOGOUT_CANCEL);
    play.say(1, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(0));
    play.turn();
    BOOST_TEST(seat_of_1(play) == 0U);
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 5, 9000, f::forward);
    BOOST_TEST(play.state(1)->place.pos_x == home_x + 5);
}

BOOST_AUTO_TEST_CASE(not_in_the_air_and_at_once_for_a_game_master)
{
    Play play{Expansion::wotlk};
    play.enter(1);
    play.move(1, Opcode::MSG_MOVE_JUMP, home_x, 1000, f::falling);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST((play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(1, false)));
    play.wait(25s);
    BOOST_TEST(play.logged_out.empty());
    play.enter(Play::character(2), {.account = 1, .security = 2, .expansion = Expansion::wotlk, .mute_remaining_s = 0, .flags = 0});
    play.say(2, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST((play.heard(2, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(0, true)));
    play.turn();
    BOOST_TEST(play.logged_out.size() == 1U);
}

// Those who see it would see it run for ever.
BOOST_AUTO_TEST_CASE(a_server_one_leaves_sooner)
{
    Play play{Expansion::wotlk};
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::logout_time, 3));
    play.world->set_rules(other);
    play.enter(1);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.wait(2s);
    BOOST_TEST(play.logged_out.empty());
    play.wait(1s);
    BOOST_TEST(play.logged_out.size() == 1U);
    BOOST_TEST(other.set(rules::Rule::logout_time, 0));
    play.world->set_rules(other);
    play.enter(2);
    play.say(2, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST((play.heard(2, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(0, true)));
    play.turn();
    BOOST_TEST(play.logged_out.size() == 2U);
}

BOOST_AUTO_TEST_CASE(a_client_that_does_not_say_it_stopped_is_stopped)
{
    Play play{Expansion::tbc};
    play.enter(1);
    play.enter(2);
    play.turn();
    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, 1000, f::forward);
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    play.wait(2900ms);
    BOOST_TEST(play.moves(2, Opcode::MSG_MOVE_ROOT).empty());
    play.wait(200ms);
    auto const told = play.moves(2, Opcode::MSG_MOVE_ROOT);
    BOOST_REQUIRE(told.size() == 1U);
    BOOST_TEST((told[0].flags & f::in_motion) == 0U);
}

BOOST_AUTO_TEST_SUITE_END()

namespace
{

// A line for each.
std::string all_in(Play const& play)
{
    std::string out;
    play.world->each([&out](World::Present const& one) { out += boost::json::serialize(to_brief_json(one)) + "\n"; });
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(from_outside)

BOOST_DATA_TEST_CASE(who_is_there_and_where, versions, version)
{
    Play play{version};
    BOOST_TEST(all_in(play).empty());
    auto maria = Play::character(2);
    maria.identity.gender = 1;
    maria.progress.level = 7;
    play.enter(maria);
    play.enter(1);
    BOOST_TEST(all_in(play) == R"({"id":1,"map":0,"zone":12,"x":-8950,"y":-132,"z":84})" "\n" R"({"id":2,"map":0,"zone":12,"x":-8950,"y":-132,"z":84})" "\n");
    // Where it is now, even in the air: not where it would be saved.
    play.move(2, Opcode::MSG_MOVE_JUMP, home_x + 9, 1000, f::falling);
    play.say(1, Opcode::CMSG_ZONEUPDATE, {0xEF, 5, 0, 0});
    BOOST_TEST(all_in(play) == R"({"id":1,"map":0,"zone":1519,"x":-8950,"y":-132,"z":84})" "\n" R"({"id":2,"map":0,"zone":12,"x":-8941,"y":-132,"z":84})" "\n");
    play.world->each([&](World::Present const& one) {
        if (one.character.identity.guid != 2)
            return;
        auto const whole = to_json(one, "BOB", 1700);
        BOOST_TEST(boost::json::serialize(whole) == R"({"id":2,"name":"Playerc","level":7,"race":1,"class":1,"gender":1,"account":"BOB","entered_at":1700,)"
                                                    R"("map":0,"zone":12,"x":-8941,"y":-132,"z":84})");
        // The page knows these, and no others.
        BOOST_TEST(cm::test::keys_of(whole) == cm::test::members_of(CM_PAGE_TYPES, "Player"), boost::test_tools::per_element());
        BOOST_TEST(cm::test::keys_of(to_brief_json(one)) == cm::test::members_of(CM_PAGE_TYPES, "Spot"), boost::test_tools::per_element());
    });
    play.remove(1);
    BOOST_TEST(all_in(play) == R"({"id":2,"map":0,"zone":12,"x":-8941,"y":-132,"z":84})" "\n");
}

BOOST_AUTO_TEST_SUITE_END()
