// SPDX-License-Identifier: MIT
// A world where the players die: what their clients ask, what they are told.
#pragma once

#include "SpellsPlay.h"

#include "map/tests/Partings.h"
#include "map/world/Bodies.h"
#include "map/world/Death.h"
#include "map/world/Sight.h"
#include "map/world/Travel.h"

#include "game/client/packets/Death.h"
#include "game/client/packets/MoveOrders.h"

#include <boost/test/data/test_case.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace cm::map::test
{

using world::Life;
namespace f = client::move_flag;
using Texts = std::vector<std::string>;

inline constexpr float yard_x = home_x + 200; // of the graveyard
inline constexpr std::uint32_t kalimdor = 1;

class Deaths : public Play
{
public:
    explicit Deaths(Expansion given, With with = With::everything, bool numbers = true) : Play(given, with)
    {
        shared_tables->set_graveyards(version, gamedata::Graveyards{{{.id = 1, .map = 0, .x = yard_x, .y = home_y, .z = home_z}, {.id = 2, .map = 0, .x = 0, .y = 0, .z = 0}}});
        if (numbers)
            world->give_corpse_numbers(501, 600);
    }
    void again() // the server starts again
    {
        open();
        world->give_corpse_numbers(601, 700);
    }
    static Character of_side(Guid guid, std::uint8_t race, std::vector<std::uint32_t> const& spells = {}, float x = home_x)
    {
        auto who = character(guid, priest, spells, 30, x);
        who.identity.race = race;
        return who;
    }

    [[nodiscard]] Life life(Guid guid) { return world::life_of(map(guid), entity(guid)); }
    [[nodiscard]] std::uint32_t health(Guid guid) { return field(guid, Field::UNIT_FIELD_HEALTH); }
    [[nodiscard]] float x(Guid guid) { return map(guid).place(entity(guid)).x; }
    [[nodiscard]] static std::uint64_t body(std::uint32_t number) { return client::corpse_guid(number); }
    // Its client is where it was sent.
    void land(Guid guid)
    {
        auto const all = heard(guid, Opcode::MSG_MOVE_TELEPORT_ACK);
        if (!all.empty())
            say(guid, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(client::read_teleport(all.back()).value().order, 5000));
    }
    void release(Guid guid)
    {
        say(guid, Opcode::CMSG_REPOP_REQUEST, version == Expansion::classic ? Bytes{} : Bytes{0});
        land(guid);
        turn();
    }
    void die_and_release(Guid guid)
    {
        type(guid, ".die");
        turn();
        release(guid);
        wait(1100ms); // those who saw it do no more
    }
    void go(Guid guid, float to_x) { type(guid, std::format(".go {} {} {}", to_x, home_y, home_z)), land(guid), turn(); }
    void reclaim(Guid guid, std::uint64_t which = 0)
    {
        Bytes guid_bytes;
        for (int shift = 0; shift < 64; shift += 8)
            guid_bytes.push_back(static_cast<std::uint8_t>(which >> shift));
        say(guid, Opcode::CMSG_RECLAIM_CORPSE, guid_bytes);
    }
    void answer(Guid guid, Guid from, bool yes) { say(guid, Opcode::CMSG_RESURRECT_RESPONSE, client::write_resurrect_response({.from = from, .accepted = yes})); }
    void raise(Guid guid, std::uint64_t what, std::uint32_t with = id::resurrection)
    {
        client::CastRequest request;
        request.spell = with;
        request.count = version == Expansion::classic ? std::uint8_t{0} : std::uint8_t{1};
        request.targets.mask = what > 0xFFFFFFFFU ? client::target_flag::friend_corpse : client::target_flag::unit;
        request.targets.object = what;
        say(guid, Opcode::CMSG_CAST_SPELL, client::write_cast_spell(request));
    }
    // Falls from that high, and lands.
    void fall(Guid guid, float height)
    {
        auto const step = [&](float z, std::uint32_t flags, Opcode opcode) {
            client::MovementInfo info;
            info.flags = flags;
            info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
            info.x = x(guid);
            info.y = home_y;
            info.z = z;
            say(guid, opcode, client::write_movement(info, guid));
            turn();
        };
        step(home_z + height - 1, 0, Opcode::MSG_MOVE_HEARTBEAT);
        step(home_z + height - 1, f::falling, Opcode::MSG_MOVE_JUMP);
        step(home_z + height, f::falling, Opcode::MSG_MOVE_HEARTBEAT); // the top of its jump
        step(home_z + 3, f::falling | f::falling_far, Opcode::MSG_MOVE_HEARTBEAT);
        step(home_z, 0, Opcode::MSG_MOVE_FALL_LAND);
    }
    [[nodiscard]] std::vector<std::uint32_t> delays(Guid guid) const
    {
        std::vector<std::uint32_t> out;
        for (auto const& one : heard(guid, Opcode::SMSG_CORPSE_RECLAIM_DELAY))
            out.push_back(std::uint32_t{one.at(0)} | std::uint32_t{one.at(1)} << 8U | std::uint32_t{one.at(2)} << 16U | std::uint32_t{one.at(3)} << 24U);
        return out;
    }
    // +2 -3 +corpse 501: who comes and who goes; x3: it left the map.
    [[nodiscard]] Texts sights(Guid guid) const
    {
        Texts out;
        auto const name = [](std::uint64_t one) { return one > 0xFFFFFFFFU ? "corpse " + std::to_string(one & 0xFFFFFFFFU) : std::to_string(one); };
        for (auto const& [session, opcode, update] : told)
        {
            if (session == 100 + guid && opcode == Opcode::SMSG_DESTROY_OBJECT)
                out.push_back("x" + name(destroyed(update)));
            if (session != 100 + guid || opcode != Opcode::SMSG_UPDATE_OBJECT || client::read_values_update(update))
                continue;
            auto const blocks = client::read_update_blocks(update).value();
            for (auto const gone : blocks.out_of_range)
                out.push_back("-" + name(gone));
            for (auto const& one : blocks.created)
                if (one.guid != guid)
                    out.push_back("+" + name(one.guid));
        }
        std::ranges::sort(out);
        return out;
    }
    [[nodiscard]] bool sees(Guid who, std::uint64_t what) { return world::contains(map(who).registry().get<world::Sight>(entity(who)).seen, what); }
    // What it is told of the fields of one, by the last update that has this one.
    [[nodiscard]] std::optional<client::UpdatedValues> update_with(Guid to, std::uint64_t of, Field field) const
    {
        std::optional<client::UpdatedValues> out;
        for (auto const& update : heard(to, Opcode::SMSG_UPDATE_OBJECT))
            if (auto const read = client::read_values_update(update); read && read->guid == of)
                if (auto const slot = client::slot(field); slot->position < read->set.size() && read->set[slot->position])
                    out = *read;
        return out;
    }
};

inline std::uint32_t value_of(client::UpdatedValues const& update, Field field)
{
    auto const at = client::slot(field)->position;
    return at < update.values.size() ? update.values[at] : 0;
}

inline auto const one_after_the_other = boost::test_tools::per_element();

} // namespace cm::map::test
