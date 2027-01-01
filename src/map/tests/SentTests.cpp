// SPDX-License-Identifier: MIT
// What the clients are sent, byte for byte. Two plays, always the same, in the three versions, compared to what was sent the day they were
// recorded: whatever changes within the world, its clients are told the same thing in the same order.
//
//   the first     a few players come in, walk, see each other and no more, talk, sit, leave. Everything sent is in data/sent_<version>.txt
//   the second    sixteen players do anything for ten minutes. A digest of what each was sent, every five seconds, in the same file
//
// Recorded before the world was made of entities; one thing changed since: who loses sight of a player in the very turn it is found not to say
// it stands (Orders.cpp) is told that it does, whatever their numbers. Four packets of the 95 000 of the second play. Then what a login and a
// logout tell was made that of the official servers, a fine weather is no more told at each zone, and who leaves the map is destroyed.
//
// To record them again, when what is sent is meant to change: CM_RECORD=1, then read the difference.
#define BOOST_TEST_MODULE map_sent
#include <boost/test/included/unit_test.hpp>

#include "map/World.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::ChatType;
using client::MovementInfo;
using client::Opcode;
using link::Expansion;
namespace f = client::move_flag;

namespace
{

constexpr float home_x = -8949.95F;
constexpr float home_y = -132.493F;
constexpr float home_z = 83.5312F;

// The hour of the day is in there: it is not the same twice.
Bytes without_the_hour(Opcode opcode, Bytes body)
{
    std::size_t const hidden = opcode == Opcode::SMSG_QUERY_TIME_RESPONSE ? body.size()
                               : opcode == Opcode::SMSG_LOGIN_SETTIMESPEED || opcode == Opcode::SMSG_ACCOUNT_DATA_TIMES ? 4
                                                                                                                        : 0;
    std::fill_n(body.begin(), static_cast<std::ptrdiff_t>(std::min(hidden, body.size())), std::uint8_t{0});
    return body;
}

// In hexadecimal; (n): n bytes at zero, from four on.
std::string to_text(Bytes const& body)
{
    std::string out;
    for (std::size_t i = 0; i < body.size();)
    {
        std::size_t zeros = 0;
        while (i + zeros < body.size() && body[i + zeros] == 0)
            ++zeros;
        if (zeros >= 4)
        {
            out += std::format("({})", zeros);
            i += zeros;
            continue;
        }
        out += std::format("{:02x}", body[i++]);
    }
    return out;
}

struct Digest // FNV-1a
{
    std::uint64_t value = 0xCBF29CE484222325U;
    void add(std::uint8_t byte) { value = (value ^ byte) * 0x100000001B3U; }
};

class Play
{
public:
    explicit Play(Expansion given) : version(given), scope(given)
    {
        auto tables = std::make_shared<Tables>(gamedata::StartStats::parse("* * 1 60 0 400\n* * * 50 120 400").value());
        tables->set_emote(version, 101, {.emote = 3, .lasts = false}); // /wave
        tables->set_emote(version, 34, {.emote = 10, .lasts = true});  // /dance
        tables->set_emote(version, 86, {.emote = 13, .lasts = false}); // /sit
        world = std::make_unique<World>(version, tables, log,
            World::Handlers{.send = [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) { sent(to, opcode, body); },
                .logged_out = [this](Guid guid) { leave(guid); },
                .flooded = [](Guid, std::string_view) {}},
            WorldRules{.margin = 0ms});
    }

    void sent(std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body)
    {
        auto const number = client::wire(opcode);
        if (!number)
            return; // this version has none: the map sends nothing either
        auto const kept = without_the_hour(opcode, body);
        for (auto const session : to)
        {
            if (in_full)
                lines[session].push_back(std::format("{} {}", client::to_string(opcode), to_text(kept)));
            auto& digest = digests[session];
            digest.add(static_cast<std::uint8_t>(*number));
            digest.add(static_cast<std::uint8_t>(*number >> 8U));
            for (auto const byte : kept)
                digest.add(byte);
        }
    }

    void enter(Guid guid, float x, float y = home_y, std::uint8_t race = 1, std::uint8_t class_id = 1, std::int32_t map = 0, std::uint8_t security = 0)
    {
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player" + std::string(1, static_cast<char>('a' + guid % 26));
        who.identity.race = race;
        who.identity.class_id = class_id;
        who.identity.gender = static_cast<std::uint8_t>(guid % 2);
        who.identity.appearance = {1, 2, 3, 4, 5};
        who.place.map_id = map;
        who.place.zone_id = 12;
        who.place.pos_x = x;
        who.place.pos_y = y;
        who.place.pos_z = home_z;
        who.place.orientation = 1.5;
        who.progress.level = 1;
        who.progress.played_total = 100;
        who.progress.health = 60;
        who.progress.played_level = 40;
        who.progress.money = 1234;
        BOOST_REQUIRE(world->enter(100 + guid, who, {.account = guid, .security = security, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
        here[guid] = {x, y};
    }
    void leave(Guid guid)
    {
        world->remove(guid);
        here.erase(guid);
    }
    void say(Guid guid, Opcode opcode, Bytes const& body = {})
    {
        if (auto const number = client::wire(opcode))
            world->packet(guid, *number, body, now);
    }
    void move(Guid guid, Opcode opcode, float x, float y, std::uint32_t flags = 0, std::uint32_t late = 0)
    {
        MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count()) - 77'000 * guid - late;
        info.x = x;
        info.y = y;
        info.z = home_z;
        info.orientation = 2.5F;
        here[guid] = {x, y};
        say(guid, opcode, client::write_movement(info, guid));
    }
    void talk(Guid guid, ChatType type, std::uint32_t language, std::string const& text)
    {
        say(guid, Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = type, .language = language, .target = {}, .text = text}).value());
    }
    void turn(int count = 1)
    {
        for (; count > 0; --count)
            world->turn(now += 100ms);
    }
    // What came since the last one, under this title.
    void chapter(std::string const& title)
    {
        out.push_back("# " + title);
        for (auto const& [session, all] : std::exchange(lines, {}))
            for (auto const& line : all)
                out.push_back(std::format("{} {}", session, line));
    }

    Expansion version;
    client::VersionOf scope;
    cm::log::Log log;
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    bool in_full = true;
    std::map<std::uint64_t, std::vector<std::string>> lines; // by session
    std::map<std::uint64_t, Digest> digests;
    std::map<Guid, std::pair<float, float>> here;
    std::vector<std::string> out;
};

std::vector<std::string> a_play(Expansion version)
{
    Play play{version};
    play.enter(1, home_x);
    play.enter(2, home_x + 300, home_y, 3, 8); // a dwarf, a mage
    play.turn();
    play.enter(3, home_x + 20, home_y, 2, 1); // an orc
    play.enter(4, home_x, home_y, 1, 5, 1);   // on another map
    play.turn();
    play.chapter("they come in");

    play.move(1, Opcode::MSG_MOVE_START_FORWARD, home_x, home_y, f::forward);
    play.now += 40ms;
    play.move(1, Opcode::MSG_MOVE_HEARTBEAT, home_x + 1, home_y, f::forward, 7);
    play.move(1, Opcode::MSG_MOVE_JUMP, home_x + 2, home_y, f::forward | f::falling);
    play.turn(3);
    play.move(1, Opcode::MSG_MOVE_FALL_LAND, home_x + 3, home_y, f::forward);
    play.move(1, Opcode::MSG_MOVE_STOP, home_x + 4, home_y);
    play.say(1, Opcode::CMSG_MOVE_TIME_SKIPPED, client::write_time_skipped({1, 50}));
    play.say(3, Opcode::CMSG_TIME_SYNC_RESP, client::write_time_sync_response({0, 5200}));
    play.move(3, Opcode::MSG_MOVE_START_FORWARD, home_x + 20, home_y, f::forward);
    play.turn();
    play.chapter("they walk");

    for (float x = 290; x >= 80; x -= 15)
    {
        play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, home_y, f::forward);
        play.turn(5);
    }
    play.chapter("one comes near");

    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "Hello, here!");
    play.talk(2, ChatType::CHAT_MSG_YELL, client::language_common, "Hello, there!");
    play.talk(3, ChatType::CHAT_MSG_EMOTE, client::language_orcish, "growls.");
    play.talk(3, ChatType::CHAT_MSG_SAY, client::language_common, "?");
    play.talk(1, ChatType::CHAT_MSG_AFK, client::language_common, "tea");
    play.talk(1, ChatType::CHAT_MSG_SAY, client::language_common, "back soon");
    play.say(1, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({101, 0, 2}));
    play.say(2, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({34, 0, 0}));
    play.say(3, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(1));
    play.say(3, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(7));
    play.world->set_guild(1, 11, 3);
    play.world->set_group(2, 1, 0, true);
    play.turn(2);
    play.say(1, Opcode::CMSG_NAME_QUERY, client::write_player_login(2));
    play.say(1, Opcode::CMSG_NAME_QUERY, client::write_player_login(77));
    play.world->named({.guid = 77, .name = "Zoe", .race = 1, .gender = 1, .class_id = 8, .declined_names = {}});
    play.say(1, Opcode::CMSG_PLAYED_TIME, version == Expansion::wotlk ? Bytes{1} : Bytes{});
    play.say(1, Opcode::CMSG_QUERY_TIME);
    play.say(1, Opcode::CMSG_ZONEUPDATE, {40, 0, 0, 0});
    play.say(1, Opcode::CMSG_REQUEST_RAID_INFO);
    play.say(1, Opcode::CMSG_GMTICKET_GETTICKET);
    play.say(1, Opcode::MSG_QUERY_NEXT_MAIL_TIME);
    play.say(1, Opcode::CMSG_LOW_LEVEL_RAID, {1});
    play.turn(100);
    play.chapter("they talk");

    for (float x = 95; x <= 215; x += 15)
    {
        play.move(2, Opcode::MSG_MOVE_HEARTBEAT, home_x + x, home_y, f::forward);
        play.turn(5);
    }
    play.chapter("one goes away");

    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    MovementInfo stands;
    stands.flags = f::root;
    stands.time = 500'000'000;
    stands.x = home_x + 4;
    stands.y = home_y;
    stands.z = home_z;
    play.say(1, Opcode::CMSG_FORCE_MOVE_ROOT_ACK, client::write_move_order_ack({1, 0, stands}));
    play.turn(10);
    play.say(1, Opcode::CMSG_LOGOUT_CANCEL);
    stands.flags = 0;
    stands.time += 1000;
    play.say(1, Opcode::CMSG_FORCE_MOVE_UNROOT_ACK, client::write_move_order_ack({1, 1, stands}));
    play.turn();
    play.chapter("a logout, given up");

    play.say(3, Opcode::CMSG_LOGOUT_REQUEST); // its client does not say it stands
    play.turn(210);
    play.leave(4);
    play.enter(4, home_x + 5, home_y, 1, 5, 0, 2); // a game master
    play.turn();
    play.talk(4, ChatType::CHAT_MSG_SAY, client::language_common, ".nothing of the kind");
    play.say(4, Opcode::CMSG_LOGOUT_REQUEST);
    play.turn(2);
    play.leave(1);
    play.leave(2);
    play.turn();
    play.chapter("they leave");
    return play.out;
}

std::vector<std::string> a_long_play(Expansion version)
{
    Play play{version};
    play.in_full = false;
    // The same numbers with every compiler: no std::..._distribution, and never two throws in one call, whose order is free.
    std::mt19937 dice{20261230};
    auto const some = [&dice](std::uint32_t below) { return static_cast<std::uint32_t>(dice()) % below; };
    std::vector<std::string> out;
    for (int i = 0; i < 6000; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            Guid const guid = 1 + some(16);
            auto const what = some(64);
            auto const a = some(41);
            auto const b = some(41);
            auto const c = some(400);
            auto const at = play.here.find(guid);
            if (at == play.here.end())
            {
                play.enter(guid, home_x + static_cast<float>(c), home_y, static_cast<std::uint8_t>(1 + a % 8), 1, what % 8 == 0 ? 1 : 0, b % 8 == 0 ? 2 : 0);
                continue;
            }
            auto const x = std::clamp(at->second.first + static_cast<float>(a) - 20, home_x - 50, home_x + 450);
            auto const y = std::clamp(at->second.second + static_cast<float>(b) - 20, home_y - 100, home_y + 100);
            if (what < 40)
                play.move(guid, what < 30 ? Opcode::MSG_MOVE_HEARTBEAT : Opcode::MSG_MOVE_START_FORWARD, x, y, what % 8 == 0 ? f::forward | f::falling : f::forward, c % 60);
            else if (what < 48)
                play.move(guid, Opcode::MSG_MOVE_STOP, x, y);
            else if (what < 51)
                play.talk(guid, a % 3 == 0 ? ChatType::CHAT_MSG_YELL : ChatType::CHAT_MSG_SAY, b % 2 == 0 ? client::language_common : client::language_orcish, "well");
            else if (what < 53)
                play.talk(guid, a % 2 == 0 ? ChatType::CHAT_MSG_AFK : ChatType::CHAT_MSG_DND, client::language_common, b % 2 == 0 ? "tea" : "");
            else if (what < 55)
                play.say(guid, Opcode::CMSG_TEXT_EMOTE, client::write_text_emote_request({a % 2 == 0 ? 34U : 101U, 0, 1 + b % 16}));
            else if (what < 57)
                play.say(guid, Opcode::CMSG_STANDSTATECHANGE, client::write_stand_state_request(a % 10));
            else if (what < 59)
                play.say(guid, Opcode::CMSG_LOGOUT_REQUEST);
            else if (what < 61)
                play.say(guid, Opcode::CMSG_LOGOUT_CANCEL);
            else if (what == 61)
                play.say(guid, Opcode::CMSG_TIME_SYNC_RESP, client::write_time_sync_response({a % 8, c * 1000}));
            else if (what == 62)
                play.world->set_guild(guid, a % 3, static_cast<std::uint8_t>(b % 3));
            else
                play.leave(guid);
        }
        play.turn();
        if (i % 50 == 49)
        {
            std::string line = std::format("{:4}", i + 1);
            for (auto const& [session, digest] : std::exchange(play.digests, {}))
                line += std::format(" {}:{:016x}", session, digest.value);
            out.push_back(std::move(line));
        }
    }
    return out;
}

void compare(Expansion version)
{
    auto now = a_play(version);
    now.emplace_back("# anything, for ten minutes");
    std::ranges::move(a_long_play(version), std::back_inserter(now));
    auto const* const name = version == Expansion::classic ? "sent_1.12.1.txt" : version == Expansion::tbc ? "sent_2.4.3.txt" : "sent_3.3.5a.txt";
    auto const path = std::filesystem::path{CM_SENT} / name;
    if (std::getenv("CM_RECORD") != nullptr)
    {
        std::ofstream file{path, std::ios::binary};
        for (auto const& line : now)
            file << line << '\n';
        return;
    }
    std::ifstream file{path, std::ios::binary};
    BOOST_REQUIRE_MESSAGE(file, path.string() + " cannot be read");
    std::vector<std::string> before;
    for (std::string line; std::getline(file, line);)
    {
        if (line.ends_with('\r'))
            line.pop_back();
        before.push_back(line);
    }
    std::string chapter;
    for (std::size_t i = 0; i < std::min(now.size(), before.size()); ++i)
    {
        if (before[i].starts_with('#'))
            chapter = before[i];
        BOOST_REQUIRE_MESSAGE(now[i] == before[i], name << ", line " << i + 1 << " (" << chapter << ")\n  was " << before[i] << "\n  is  " << now[i]);
    }
    BOOST_TEST(now.size() == before.size());
}

} // namespace

BOOST_AUTO_TEST_CASE(what_1_12_1_is_sent) { compare(Expansion::classic); }
BOOST_AUTO_TEST_CASE(what_2_4_3_is_sent) { compare(Expansion::tbc); }
BOOST_AUTO_TEST_CASE(what_3_3_5a_is_sent) { compare(Expansion::wotlk); }
