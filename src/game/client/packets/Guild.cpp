// SPDX-License-Identifier: MIT
#include "game/client/packets/Guild.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/World.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <utility>

namespace cm::client
{

namespace
{

constexpr std::size_t bank_tabs = 6;
constexpr std::size_t max_guild_name = 95;
constexpr std::size_t max_rank_name = 63;
constexpr std::size_t max_info = 1999;
constexpr std::size_t max_note = 127;
constexpr std::size_t max_event_strings = 3;
constexpr std::size_t max_log_rows = 100;
constexpr std::size_t max_guild_string = 4096; // of what a client sends

// A string of an event, and the message of the day of a roster.
std::size_t max_line() noexcept
{
    return before(Expansion::tbc) ? 255 : 511;
}

template <class T>
std::optional<T> whole(bytes::Reader const& r, T value)
{
    return r.at_end() ? std::optional{std::move(value)} : std::nullopt;
}

void text(bytes::Writer& w, std::string_view value, std::size_t bytes)
{
    w.cstring(fit(first_string(value), bytes));
}

// Nothing may be taken from the bank: there is none.
void write_no_bank(bytes::Writer& w)
{
    for (std::size_t i = 0; i < 2 * bank_tabs; ++i)
        w.u32(0);
}

bool with_number(GuildNews news) noexcept
{
    return news == GuildNews::signed_on || news == GuildNews::signed_off ||
           (since(Expansion::wotlk) && (news == GuildNews::joined || news == GuildNews::left));
}

} // namespace

// ---- The roster ----

std::vector<std::uint8_t> write_guild_roster(GuildRoster const& roster)
{
    bool const later = since(Expansion::tbc);
    bytes::Writer w{256 + roster.members.size() * 96};
    w.u32(static_cast<std::uint32_t>(roster.members.size()));
    text(w, roster.motd, max_line());
    text(w, roster.info, max_info);
    auto const ranks = std::span{roster.rights}.first(std::min(roster.rights.size(), max_guild_ranks_shown));
    w.u32(static_cast<std::uint32_t>(ranks.size()));
    for (auto const rights : ranks)
    {
        w.u32(rights);
        if (!later)
            continue;
        w.u32(0);
        write_no_bank(w);
    }
    for (auto const& one : roster.members)
    {
        w.u64(one.guid);
        w.u8(one.status);
        text(w, one.name, max_character_name);
        w.u32(one.rank);
        w.u8(one.level);
        w.u8(one.class_id);
        if (later)
            w.u8(one.gender);
        w.u32(one.zone);
        if (one.status == member_status::away)
            w.f32(one.days_away);
        text(w, one.note, max_note);
        text(w, one.officer_note, max_note);
    }
    return std::move(w).take();
}

cm::expected<GuildRoster, std::string> read_guild_roster(std::span<const std::uint8_t> body)
{
    bool const later = since(Expansion::tbc);
    bytes::Reader r{body};
    GuildRoster out;
    auto const members = r.u32();
    out.motd = r.cstring(max_line());
    out.info = r.cstring(max_info);
    auto const ranks = r.u32();
    if (!r.ok() || ranks > max_guild_ranks_shown)
        return cm::unexpected(std::string{"SMSG_GUILD_ROSTER: too short, or too many ranks"});
    for (std::uint32_t i = 0; i < ranks; ++i)
    {
        out.rights.push_back(r.u32());
        if (later)
            r.skip(4 + 8 * bank_tabs);
    }
    for (std::uint32_t i = 0; i < members && r.ok(); ++i)
    {
        auto& one = out.members.emplace_back();
        one.guid = r.u64();
        one.status = r.u8();
        one.name = r.cstring(max_character_name);
        one.rank = r.u32();
        one.level = r.u8();
        one.class_id = r.u8();
        if (later)
            one.gender = r.u8();
        one.zone = r.u32();
        if (one.status == member_status::away)
            one.days_away = r.f32();
        one.note = r.cstring(max_note);
        one.officer_note = r.cstring(max_note);
    }
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_GUILD_ROSTER: not as the client reads it"});
    return out;
}

// ---- What a guild is ----

std::vector<std::uint8_t> write_guild_query_response(std::uint32_t guild, std::string_view name, std::span<const std::string> ranks)
{
    bytes::Writer w{128};
    w.u32(guild);
    text(w, name, max_guild_name);
    for (std::size_t i = 0; i < max_guild_ranks_shown; ++i)
        text(w, i < ranks.size() ? std::string_view{ranks[i]} : std::string_view{}, max_rank_name);
    for (int i = 0; i < 5; ++i)
        w.u32(0xFFFFFFFF); // no emblem was chosen
    if (since(Expansion::wotlk))
        w.u32(static_cast<std::uint32_t>(std::min(ranks.size(), max_guild_ranks_shown)));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_invite(std::string_view inviter, std::string_view guild)
{
    bytes::Writer w{64};
    text(w, inviter, max_character_name);
    text(w, guild, max_guild_name);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_decline(std::string_view name)
{
    bytes::Writer w{32};
    text(w, name, max_character_name);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_info(std::string_view name, std::chrono::system_clock::time_point created, std::uint32_t members, std::uint32_t accounts)
{
    bytes::Writer w{64};
    text(w, name, max_guild_name);
    auto const date = packed_time(created);
    if (since(Expansion::wotlk))
        w.u32(date);
    else
    {
        w.u32((date >> 14U & 0x3FU) + 1);
        w.u32((date >> 20U & 0xFU) + 1);
        w.u32((date >> 24U & 0x1FU) + 2000);
    }
    w.u32(members);
    w.u32(accounts);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_permissions(std::uint32_t rank, std::uint32_t rights)
{
    bytes::Writer w{64};
    w.u32(std::min<std::uint32_t>(rank, max_guild_ranks_shown - 1));
    w.u32(rights);
    w.u32(0);
    w.u8(0);
    write_no_bank(w);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_money_left(std::uint32_t copper)
{
    bytes::Writer w{4};
    w.u32(copper);
    return std::move(w).take();
}

// ---- What happens ----

std::vector<std::uint8_t> write_guild_event(GuildNews news, std::span<const std::string_view> strings, std::uint64_t who)
{
    bytes::Writer w{64};
    w.u8(static_cast<std::uint8_t>(news));
    auto const shown = strings.first(std::min(strings.size(), max_event_strings));
    w.u8(static_cast<std::uint8_t>(shown.size()));
    for (auto const one : shown)
        text(w, one, max_line());
    if (with_number(news))
        w.u64(who);
    return std::move(w).take();
}

cm::expected<GuildEventRead, std::string> read_guild_event(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    GuildEventRead out;
    out.news = static_cast<GuildNews>(r.u8());
    auto const count = r.u8();
    if (!r.ok() || count > max_event_strings)
        return cm::unexpected(std::string{"SMSG_GUILD_EVENT: too short, or too many strings"});
    for (std::uint8_t i = 0; i < count; ++i)
        out.strings.emplace_back(r.cstring(max_line()));
    if (with_number(out.news))
        out.who = r.u64();
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_GUILD_EVENT: not as the client reads it"});
    return out;
}

std::vector<std::uint8_t> write_guild_result(GuildOperation operation, std::string_view name, GuildResult result)
{
    bytes::Writer w{32};
    w.u32(static_cast<std::uint32_t>(operation));
    text(w, name, max_guild_name);
    w.u32(static_cast<std::uint32_t>(result));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_guild_log(std::span<const GuildLogRow> rows)
{
    auto const shown = rows.last(std::min(rows.size(), max_log_rows));
    bytes::Writer w{1 + shown.size() * 22};
    w.u8(static_cast<std::uint8_t>(shown.size()));
    for (auto const& one : shown)
    {
        w.u8(static_cast<std::uint8_t>(one.what));
        w.u64(one.who);
        if (one.what != GuildLogLine::joined && one.what != GuildLogLine::left)
            w.u64(one.to_whom);
        if (one.what == GuildLogLine::promoted || one.what == GuildLogLine::demoted)
            w.u8(one.rank);
        w.u32(one.seconds_ago);
    }
    return std::move(w).take();
}

// ---- What the client asks ----

std::optional<std::uint32_t> read_guild_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guild = r.u32();
    return whole(r, guild);
}

std::optional<std::string_view> read_guild_text(std::span<const std::uint8_t> body)
{
    if (body.empty())
        return std::string_view{};
    bytes::Reader r{body};
    auto const value = r.cstring(max_guild_string);
    return whole(r, value);
}

std::optional<GuildNoteChange> read_guild_note(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    GuildNoteChange out;
    out.name = r.cstring(max_guild_string);
    out.note = r.cstring(max_guild_string);
    return whole(r, out);
}

std::optional<GuildRankChange> read_guild_rank(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    GuildRankChange out;
    out.rank = r.u32();
    out.rights = r.u32();
    out.name = r.cstring(max_guild_string);
    if (since(Expansion::tbc))
        r.skip(4 + 8 * bank_tabs); // what it may take from the bank
    return whole(r, out);
}

} // namespace cm::client
