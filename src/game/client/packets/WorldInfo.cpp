// SPDX-License-Identifier: MIT
#include "game/client/packets/WorldInfo.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

constexpr std::uint32_t ticket_none = 10;
constexpr std::uint32_t ticket_has_text = 6;
constexpr std::size_t max_ticket_text = 1999;
constexpr float no_mail = -86400.0f;

std::vector<std::uint8_t> u32_only(std::uint32_t value)
{
    bytes::Writer w{4};
    w.u32(value);
    return std::move(w).take();
}

} // namespace

std::vector<std::uint8_t> write_set_dungeon_difficulty(std::uint32_t difficulty, bool in_group)
{
    bytes::Writer w{12};
    w.u32(difficulty);
    w.u32(1);
    w.u32(in_group ? 1 : 0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_feature_system_status()
{
    return {2, 0};
}

std::vector<std::uint8_t> write_set_rest_start()
{
    return u32_only(0);
}

std::vector<std::uint8_t> write_bind_point(float x, float y, float z, std::uint32_t map, std::uint32_t area)
{
    bytes::Writer w{20};
    w.f32(x);
    w.f32(y);
    w.f32(z);
    w.u32(map);
    w.u32(area);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_instance_difficulty(std::uint32_t difficulty)
{
    bytes::Writer w{8};
    w.u32(difficulty);
    if (since(Expansion::wotlk))
        w.u32(0); // it may not change within
    return std::move(w).take();
}

std::vector<std::uint8_t> write_send_unlearn_spells()
{
    return u32_only(0);
}

std::vector<std::uint8_t> write_initialize_factions(std::span<const FactionStanding> factions)
{
    std::size_t const count = since(Expansion::tbc) ? 128 : 64;
    bytes::Writer w{4 + 5 * count};
    w.u32(static_cast<std::uint32_t>(count));
    for (std::size_t i = 0; i < count; ++i)
    {
        auto const f = i < factions.size() ? factions[i] : FactionStanding{};
        w.u8(f.flags);
        w.i32(f.standing);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_faction_standing(std::span<const FactionChange> changes)
{
    bytes::Writer w{9 + 8 * changes.size()};
    if (since(Expansion::tbc))
        w.f32(0.0F);
    if (since(Expansion::wotlk))
        w.u8(1);
    w.u32(static_cast<std::uint32_t>(changes.size()));
    for (auto const& one : changes)
    {
        w.u32(one.index);
        w.i32(one.standing);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_faction_at_war(std::uint32_t index, std::uint8_t flags)
{
    bytes::Writer w{5};
    w.u32(index);
    w.u8(flags);
    return std::move(w).take();
}

cm::expected<FactionChoice, std::string> read_faction_choice(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    FactionChoice choice;
    choice.index = r.u32();
    auto const on = r.u8();
    if (!r.ok() || !r.at_end() || on > 1)
        return cm::unexpected(std::string{"a faction's state: not an index and 0 or 1"});
    choice.on = on != 0;
    return choice;
}

std::vector<std::uint8_t> write_faction_choice(FactionChoice const& choice)
{
    bytes::Writer w{5};
    w.u32(choice.index);
    w.u8(choice.on ? 1 : 0);
    return std::move(w).take();
}

cm::expected<std::uint32_t, std::string> read_set_watched_faction(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const index = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_SET_WATCHED_FACTION: not one u32"});
    return index;
}

std::vector<std::uint8_t> write_weather_fine()
{
    bytes::Writer w{13};
    w.u32(0);
    w.f32(0.0f);
    if (before(Expansion::tbc))
        w.u32(0); // the sound: 1.12.1 only
    w.u8(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_trigger_cinematic(std::uint32_t sequence)
{
    bytes::Writer w{4};
    w.u32(sequence);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_init_world_states(std::uint32_t map, std::uint32_t zone, std::uint32_t area)
{
    bytes::Writer w{14};
    w.u32(map);
    w.u32(zone);
    if (since(Expansion::tbc))
        w.u32(area);
    w.u16(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_time_sync_request(std::uint32_t counter)
{
    return u32_only(counter);
}

cm::expected<TimeSyncResponse, std::string> read_time_sync_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TimeSyncResponse response;
    response.counter = r.u32();
    response.client_ms = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_TIME_SYNC_RESP: not two u32"});
    return response;
}

std::vector<std::uint8_t> write_time_sync_response(TimeSyncResponse const& response)
{
    bytes::Writer w{8};
    w.u32(response.counter);
    w.u32(response.client_ms);
    return std::move(w).take();
}

cm::expected<bool, std::string> read_played_time(std::span<const std::uint8_t> body)
{
    if (before(Expansion::wotlk))
    {
        if (!body.empty())
            return cm::unexpected(std::string{"CMSG_PLAYED_TIME: not empty"});
        return true;
    }
    bytes::Reader r{body};
    auto const show = r.u8();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_PLAYED_TIME: not one u8"});
    return show != 0;
}

std::vector<std::uint8_t> write_played_time(std::uint32_t total_s, std::uint32_t level_s, bool show)
{
    bytes::Writer w{9};
    w.u32(total_s);
    w.u32(level_s);
    if (since(Expansion::wotlk))
        w.u8(show ? 1 : 0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_query_time_response(std::chrono::system_clock::time_point now,
                                                    std::uint32_t until_reset)
{
    auto const unix_s = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    bytes::Writer w{8};
    w.u32(static_cast<std::uint32_t>(unix_s));
    if (since(Expansion::tbc))
        w.u32(until_reset);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_next_mail_time(bool unread)
{
    bytes::Writer w{8};
    w.f32(unread ? 0.0f : no_mail);
    if (since(Expansion::tbc))
        w.u32(0); // no sender listed
    return std::move(w).take();
}

cm::expected<std::uint32_t, std::string> read_zone_update(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const zone = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_ZONEUPDATE: not one u32"});
    return zone;
}

cm::expected<std::uint64_t, std::string> read_set_selection(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_SET_SELECTION: not one GUID"});
    return guid;
}

std::vector<std::uint8_t> write_set_selection(std::uint64_t guid)
{
    std::vector<std::uint8_t> out;
    for (unsigned b = 0; b < 8; ++b)
        out.push_back(static_cast<std::uint8_t>(guid >> (8 * b)));
    return out;
}

cm::expected<std::uint64_t, std::string> read_set_active_mover(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_SET_ACTIVE_MOVER: not one u64"});
    return guid;
}

std::vector<std::uint8_t> write_raid_instance_info_none()
{
    return u32_only(0);
}

std::vector<std::uint8_t> write_gm_ticket_none()
{
    return u32_only(ticket_none);
}

cm::expected<std::vector<std::uint8_t>, std::string> write_gm_ticket(TicketShown const& t)
{
    bool const numbered = since(Expansion::wotlk);
    if (numbered && t.id == 0)
        return cm::unexpected(std::string{"SMSG_GMTICKET_GETTICKET: a ticket without its number"});
    bytes::Writer w{36 + t.text.size()};
    w.u32(ticket_has_text);
    if (numbered)
        w.u32(t.id);
    w.cstring(fit(t.text, max_ticket_text));
    w.u8(t.category);
    w.f32(t.age_days);
    w.f32(t.oldest_age_days);
    w.f32(t.updated_days);
    w.u8(t.escalated ? 1 : 0);
    w.u8(t.seen ? 1 : 0);
    if (!w.ok())
        return cm::unexpected(std::string{"SMSG_GMTICKET_GETTICKET: a text with a NUL"});
    return std::move(w).take();
}

cm::expected<std::uint32_t, std::string> read_realm_split(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const asked = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_REALM_SPLIT: not one u32"});
    return asked;
}

std::vector<std::uint8_t> write_realm_split(std::uint32_t asked)
{
    bytes::Writer w{17};
    w.u32(asked);
    w.u32(0); // normal: no split
    w.cstring("01/01/01");
    return std::move(w).take();
}

} // namespace cm::client
