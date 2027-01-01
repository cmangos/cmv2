// SPDX-License-Identifier: MIT
// Three players in a world, whatever their clients send, in any order: where each is saved is in the world, and no client is told
// twice that somebody comes, or that somebody it never saw is gone. They go from map to map too, die and live again.
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "map/World.h"

#include <cm/bytes/Reader.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <map>
#include <memory>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace std::chrono_literals;
using client::Opcode;

namespace
{

void check(bool good)
{
    if (!good)
        std::abort();
}

struct Input
{
    std::span<std::uint8_t const> left;

    std::uint8_t byte()
    {
        if (left.empty())
            return 0;
        auto const out = left.front();
        left = left.subspan(1);
        return out;
    }
    std::span<std::uint8_t const> some(std::size_t size)
    {
        auto const out = left.first(std::min(size, left.size()));
        left = left.subspan(out.size());
        return out;
    }
};

struct Play
{
    explicit Play(link::Expansion given) : version(given), scope(given)
    {
        world = std::make_unique<World>(version, std::make_shared<Tables>(), log,
            World::Handlers{.send = [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) { told(to, opcode, body); },
                .logged_out = [this](Guid guid) { leave(guid); }, .flooded = [](Guid, std::string_view) {}, .lost = [this](Guid guid) { leave(guid); }});
        world->give_corpse_numbers(1, 1'000'000);
        for (Guid guid = 1; guid <= 3; ++guid)
            enter(guid);
    }

    void enter(Guid guid)
    {
        if (auto const at = kept.find(guid); at != kept.end()) // as it was
        {
            check(world->enter(100 + guid, at->second, {.account = guid, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
            return;
        }
        Character who;
        who.identity.guid = guid;
        who.identity.name = "Player";
        who.identity.race = 1;
        who.identity.class_id = 1;
        who.place.pos_x = 10.0 * guid;
        check(world->enter(100 + guid, who, {.account = guid, .security = 2, .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
    }
    void leave(Guid guid)
    {
        if (auto its = world->state(guid, now))
            kept[guid] = std::move(*its);
        world->remove(guid);
        seen[100 + guid].clear();
    }
    void told(std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body)
    {
        if (opcode == Opcode::SMSG_NEW_WORLD) // it forgets everything
            for (auto const session : to)
                seen[session].clear();
        if (opcode == Opcode::SMSG_DESTROY_OBJECT)
            for (auto const session : to)
                check(seen[session].erase(bytes::Reader{body}.u64()) == 1);
        if (opcode != Opcode::SMSG_UPDATE_OBJECT || client::read_values_update(body))
            return;
        auto const blocks = client::read_update_blocks(body);
        if (!blocks)
            return; // its own creation, read otherwise
        for (auto const session : to)
        {
            for (auto const gone : blocks->out_of_range)
                check(seen[session].erase(gone) == 1);
            for (auto const& one : blocks->created)
                check(one.guid + 100 == session || seen[session].insert(one.guid).second);
        }
    }
    void look() const
    {
        for (Guid guid = 1; guid <= 3; ++guid)
            if (auto const now_there = world->state(guid, now))
            {
                auto const& at = now_there->place;
                check(std::isfinite(at.pos_x + at.pos_y + at.pos_z + at.orientation) && std::abs(at.pos_x) < 20000 && std::abs(at.pos_y) < 20000);
                check(at.zone_id >= 0 && now_there->progress.played_total >= 0);
                check(!now_there->rows.character_corpse || now_there->progress.health == 1); // a ghost
            }
    }

    link::Expansion version;
    client::VersionOf scope;
    cm::log::Log log;
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    std::map<std::uint64_t, std::set<std::uint64_t>> seen; // by session
    std::map<Guid, Character> kept;                        // of those who went out
};

constexpr std::array asked{Opcode::CMSG_LOGOUT_REQUEST, Opcode::CMSG_LOGOUT_CANCEL, Opcode::CMSG_NAME_QUERY, Opcode::CMSG_PLAYED_TIME, Opcode::CMSG_QUERY_TIME,
    Opcode::MSG_QUERY_NEXT_MAIL_TIME, Opcode::CMSG_ZONEUPDATE, Opcode::CMSG_REQUEST_RAID_INFO, Opcode::CMSG_GMTICKET_GETTICKET, Opcode::CMSG_MESSAGECHAT,
    Opcode::CMSG_TEXT_EMOTE, Opcode::CMSG_EMOTE, Opcode::CMSG_STANDSTATECHANGE, Opcode::CMSG_TIME_SYNC_RESP, Opcode::CMSG_MOVE_TIME_SKIPPED,
    Opcode::CMSG_FORCE_MOVE_ROOT_ACK, Opcode::CMSG_FORCE_MOVE_UNROOT_ACK, Opcode::MSG_MOVE_HEARTBEAT, Opcode::MSG_MOVE_START_FORWARD, Opcode::MSG_MOVE_STOP,
    Opcode::MSG_MOVE_JUMP, Opcode::MSG_MOVE_TELEPORT_ACK, Opcode::MSG_MOVE_FALL_LAND, Opcode::MSG_MOVE_SET_FACING, Opcode::CMSG_REPOP_REQUEST, Opcode::MSG_CORPSE_QUERY,
    Opcode::CMSG_RECLAIM_CORPSE, Opcode::CMSG_RESURRECT_RESPONSE, Opcode::CMSG_MOVE_WATER_WALK_ACK, Opcode::CMSG_MOVE_FEATHER_FALL_ACK, Opcode::CMSG_MOVE_HOVER_ACK};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(std::uint8_t const* data, std::size_t size)
{
    Input in{{data, size}};
    Play play{static_cast<link::Expansion>(in.byte() % 3)};
    while (!in.left.empty())
    {
        auto const what = in.byte();
        Guid const guid = 1 + (what >> 4U) % 3;
        switch (what & 0x07U)
        {
        case 0: // time goes
            play.now += std::chrono::milliseconds{in.byte() * 100};
            play.world->turn(play.now);
            break;
        case 1:
            play.leave(guid);
            play.enter(guid);
            break;
        case 2: // it goes somewhere: one that is well written
        {
            client::MovementInfo info;
            info.flags = in.byte() % 2 == 0 ? 0 : client::move_flag::forward;
            info.time = in.byte() * 50U;
            info.x = static_cast<float>(in.byte()) * 4;
            info.y = static_cast<float>(in.byte()) * 4;
            play.world->packet(guid, *client::wire(Opcode::MSG_MOVE_HEARTBEAT), client::write_movement(info, guid), play.now);
            break;
        }
        case 3: // any number
        {
            auto const number = static_cast<std::uint16_t>(in.byte() << 8U | in.byte());
            play.world->packet(guid, number, in.some(in.byte()), play.now);
            break;
        }
        case 4: // elsewhere, on its map or on another
        {
            auto const line = std::format(".go {} {} 0 {}", in.byte() * 4, in.byte() * 4, in.byte() % 3);
            if (auto const body = client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = 7, .target = {}, .text = line}))
                play.world->packet(guid, *client::wire(Opcode::CMSG_MESSAGECHAT), *body, play.now);
            break;
        }
        case 5:
            play.world->packet(guid, *client::wire(Opcode::MSG_MOVE_WORLDPORT_ACK), {}, play.now);
            break;
        case 6: // it dies, it is released, it lives again
        {
            constexpr std::array<std::string_view, 2> words{".die", ".revive"};
            if (in.byte() % 3 == 2)
                play.world->packet(guid, *client::wire(Opcode::CMSG_REPOP_REQUEST), {}, play.now);
            else if (auto const body = client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = 7, .target = {}, .text = std::string{words[in.byte() % 2]}}))
                play.world->packet(guid, *client::wire(Opcode::CMSG_MESSAGECHAT), *body, play.now);
            break;
        }
        default:
        {
            auto const opcode = asked[in.byte() % asked.size()];
            if (auto const number = client::wire(opcode))
                play.world->packet(guid, *number, in.some(in.byte()), play.now);
        }
        }
        play.look();
    }
    return 0;
}
