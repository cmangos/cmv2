// SPDX-License-Identifier: MIT
// What a client asks of the time, of its zone, of its mail; and where a game master is.
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "map/world/Aboard.h"
#include "map/world/Afar.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <format>

namespace cm::map::world
{

using client::Opcode;
using namespace std::chrono_literals;

namespace
{

std::uint32_t played(MapCopy const& m, entt::entity who)
{
    auto const here = std::chrono::duration_cast<std::chrono::seconds>(m.now() - m.registry().get<Player>(who).entered).count();
    return static_cast<std::uint32_t>(std::max<std::int64_t>(0, here));
}

void on_played(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const show = client::read_played_time(packet.body);
    auto const here = played(m, who);
    auto const& progress = m.registry().get<Character>(who).progress;
    if (show)
        m.send(who, Opcode::SMSG_PLAYED_TIME,
            client::write_played_time(static_cast<std::uint32_t>(progress.played_total) + here, static_cast<std::uint32_t>(progress.played_level) + here, *show));
}

void on_time(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto const now = std::chrono::system_clock::now();
    auto const day = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()) % 24h;
    m.send(who, Opcode::SMSG_QUERY_TIME_RESPONSE, client::write_query_time_response(now, static_cast<std::uint32_t>((24h - day).count())));
}

void on_mail_time(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    m.send(who, Opcode::MSG_QUERY_NEXT_MAIL_TIME, client::write_next_mail_time(false));
}

void on_zone(MapCopy& m, entt::entity who, Packet const& packet)
{
    constexpr std::uint32_t last_zone = 0xFFFF; // of the client's
    auto& player = m.registry().get<Player>(who);
    auto const zone = client::read_zone_update(packet.body);
    if (!zone || *zone == 0 || *zone > last_zone || *zone == player.zone)
        return;
    player.zone = *zone;
    tell_zone(m.key().map, player.zone, [&](Opcode opcode, Bytes const& told) { m.send(who, opcode, told); });
    look_at_the_sky(m, who);
    changed(m, who);
}

void on_raids(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    m.send(who, Opcode::SMSG_RAID_INSTANCE_INFO, client::write_raid_instance_info_none());
}

void on_meeting_stone(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    m.send(who, Opcode::SMSG_MEETINGSTONE_SETQUEUE, client::write_meeting_stone_none());
}

void on_ticket(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    m.send(who, Opcode::SMSG_GMTICKET_GETTICKET, client::write_gm_ticket_none());
}

void save(MapCopy const& m, entt::entity who, Character& rows)
{
    auto const here = played(m, who);
    auto const* const aboard = m.registry().try_get<Aboard>(who); // it is kept where it boarded
    rows.place.zone_id = static_cast<std::int32_t>(aboard != nullptr ? aboard->zone : m.registry().get<Player>(who).zone);
    rows.progress.played_total += here;
    rows.progress.played_level += here;
}

// .gps: where am I?
void gps(MapCopy& m, entt::entity who, Arguments& /*none*/)
{
    auto const& at = m.place(who);
    system_line(m, who, std::format("Map {}, copy {}, zone {}.", m.key().map, m.key().copy, m.registry().get<Player>(who).zone));
    system_line(m, who, std::format("X {:.3f}, Y {:.3f}, Z {:.3f}, facing {:.3f}.", at.x, at.y, at.z, at.orientation));
}

} // namespace

void questions(Subjects& to)
{
    to.packet(Opcode::CMSG_PLAYED_TIME, &on_played);
    to.packet(Opcode::CMSG_QUERY_TIME, &on_time);
    to.packet(Opcode::MSG_QUERY_NEXT_MAIL_TIME, &on_mail_time);
    to.packet(Opcode::CMSG_ZONEUPDATE, &on_zone);
    to.packet(Opcode::CMSG_REQUEST_RAID_INFO, &on_raids);
    to.packet(Opcode::CMSG_MEETINGSTONE_INFO, &on_meeting_stone);
    to.packet(Opcode::CMSG_GMTICKET_GETTICKET, &on_ticket);
    to.saves(&save);
    to.command({"gps", &gps});
}

} // namespace cm::map::world
