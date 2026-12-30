// SPDX-License-Identifier: MIT
#include "vault/db/Calendar.h"

#include "vault/db/Characters.h"
#include "vault/db/Contacts.h"
#include "vault/db/Ids.h"
#include "vault/db/Names.h"

#include <cm/link/msg/SocialStore.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
namespace flag = link::msg::calendar_flag;
using msg::CalendarEntry;
using msg::CalendarError;
using msg::CalendarGuest;
using msg::CalendarNews;
using msg::CalendarNewsKind;
using msg::CalendarVerb;
using msg::GuestRank;
using msg::GuestStatus;
using store::Error;

namespace
{

constexpr unsigned hour_at = 6;
constexpr unsigned weekday_at = 11;
constexpr unsigned day_at = 14;
constexpr unsigned month_at = 20;
constexpr unsigned year_at = 24;
constexpr std::uint32_t months_kept = 3;
constexpr std::uint32_t known_flags = flag::player | flag::locked | flag::approves | flag::of_a_guild;

std::uint32_t part(std::uint32_t time, unsigned at, unsigned bits)
{
    return time >> at & ((1U << bits) - 1);
}

// The first moment of what is still kept.
std::uint32_t kept_from(std::uint32_t now)
{
    auto const months = part(now, year_at, 5) * 12 + part(now, month_at, 4);
    auto const first = months > months_kept ? months - months_kept : 0;
    return (first / 12) << year_at | (first % 12) << month_at;
}

template <class T>
std::uint32_t u32(T value)
{
    return static_cast<std::uint32_t>(value);
}

bool of_a_guild(CalendarEntry const& entry)
{
    return (entry.flags & flag::of_a_guild) != 0;
}

bool is_announcement(CalendarEntry const& entry)
{
    return (entry.flags & flag::announcement) != 0;
}

struct Who
{
    std::uint32_t id = 0;
    std::string name;
    std::uint8_t level = 0;
    std::optional<link::Faction> faction;
    std::uint32_t guild = 0;
    bool arranges = false; // the events of its guild
};

constexpr std::string_view entry_columns = "SELECT e.event_id, e.creator_id, e.title, e.body_text, e.event_type, e.repeat_option, e.dungeon_id, e.starts_at, e.locks_at, "
                                           "e.flags, e.guild_id FROM calendar_event e ";

CalendarEntry entry_in(store::Statement const& row)
{
    return {.id = u32(row.int64(0)), .creator = u32(row.int64(1)), .title = row.text(2), .text = row.text(3), .type = static_cast<std::uint8_t>(row.int64(4)),
        .repeat = static_cast<std::uint8_t>(row.int64(5)), .dungeon = u32(row.int64(6)), .time = u32(row.int64(7)), .lock_time = u32(row.int64(8)),
        .flags = u32(row.int64(9)), .guild = u32(row.optional_int64(10).value_or(0))};
}

constexpr std::string_view guest_columns = "SELECT v.invite_id, v.event_id, v.character_id, p.level, v.status, v.moderation, v.answered_at, m.guild_id FROM "
                                           "calendar_invite v JOIN character_progress p ON p.character_id = v.character_id LEFT JOIN guild_member m ON "
                                           "m.character_id = v.character_id ";

CalendarGuest guest_in(store::Statement const& row, CalendarEntry const& entry)
{
    return {.invite = u32(row.int64(0)), .event = u32(row.int64(1)), .character = u32(row.int64(2)), .level = static_cast<std::uint8_t>(row.int64(3)),
        .status = static_cast<GuestStatus>(row.int64(4)), .rank = static_cast<GuestRank>(row.int64(5)),
        .of_the_guild = of_a_guild(entry) && u32(row.optional_int64(7).value_or(0)) == entry.guild, .answered_at = u32(row.int64(6))};
}

CalendarNews news_of(CalendarNewsKind kind, CalendarEntry const& entry)
{
    CalendarNews out;
    out.kind = kind;
    out.entries.push_back(entry);
    return out;
}

CalendarNews news_of(CalendarNewsKind kind, CalendarEntry const& entry, CalendarGuest const& guest)
{
    auto out = news_of(kind, entry);
    out.guests.push_back(guest);
    return out;
}

// One request.
class Desk
{
public:
    using Done = cm::expected<void, Error>;

    Desk(store::Database& db, msg::CalendarAsk const& asked)
        : m_db(db), m_asked(asked), m_request(asked.request), m_now(calendar_time(asked.request.now).value_or(asked.request.now))
    {
        m_me.id = asked.character;
    }

    Done run()
    {
        auto me = who("i.character_id = ? AND i.account_id = ?", std::int64_t{m_asked.character}, std::int64_t{m_asked.account});
        if (!me)
            return cm::unexpected(me.error());
        if (!*me)
            return refuse(CalendarError::internal);
        m_me = std::move(**me);
        switch (m_request.verb)
        {
        case CalendarVerb::list: return list();
        case CalendarVerb::pending: return pending();
        case CalendarVerb::members: return members();
        case CalendarVerb::add: return add(m_request.entry, m_request.guests, msg::CalendarMade::added);
        case CalendarVerb::invite:
            if (m_request.event == 0)
                return before_it_is_there();
            break;
        default: break;
        }
        // Of one that is there, and that he sees.
        auto found = entry(m_request.event);
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return refuse(CalendarError::no_such_event);
        m_entry = std::move(**found);
        auto mine = guest("v.event_id = ? AND v.character_id = ?", std::int64_t{m_entry.id}, std::int64_t{m_me.id});
        if (!mine)
            return cm::unexpected(mine.error());
        m_mine = std::move(*mine);
        if (!m_mine && !(of_a_guild(m_entry) && m_entry.guild == m_me.guild))
            return refuse(CalendarError::no_such_event);
        switch (m_request.verb)
        {
        case CalendarVerb::open: return open();
        case CalendarVerb::update: return update();
        case CalendarVerb::remove: return remove();
        case CalendarVerb::copy: return copy();
        case CalendarVerb::invite: return invite();
        case CalendarVerb::answer: return answer();
        case CalendarVerb::sign_up: return sign_up();
        case CalendarVerb::uninvite: return uninvite();
        case CalendarVerb::set_status: return set_status();
        case CalendarVerb::set_rank: return set_rank();
        case CalendarVerb::complain: return complain();
        default: return refuse(CalendarError::internal);
        }
    }

    msg::CalendarDone take() { return std::move(m_out); }

private:
    // --- What is there ---

    template <class... Values>
    cm::expected<std::optional<Who>, Error> who(std::string_view which, Values const&... values)
    {
        std::optional<Who> out;
        auto const read = store::each_row(
            m_db.query(std::string{"SELECT i.character_id, i.name, p.level, i.race, m.guild_id, r.rights, m.rank_index FROM character_identity i JOIN "
                                   "character_progress p ON p.character_id = i.character_id LEFT JOIN guild_member m ON m.character_id = i.character_id LEFT JOIN "
                                   "guild_rank r ON r.guild_id = m.guild_id AND r.rank_index = m.rank_index WHERE i.realm_id = ? AND i.deleted_at IS NULL AND "} +
                    std::string{which},
                m_asked.realm, values...),
            [&](store::Statement const& row) {
                out = Who{.id = u32(row.int64(0)), .name = row.text(1), .level = static_cast<std::uint8_t>(row.int64(2)), .faction = faction_of(row.int64(3)),
                    .guild = u32(row.optional_int64(4).value_or(0)),
                    .arranges = !row.is_null(4) && (row.int64(6) == 0 || (u32(row.optional_int64(5).value_or(0)) & msg::guild_right::edit_info) != 0)};
            });
        if (!read)
            return cm::unexpected(read.error());
        return out;
    }

    cm::expected<std::optional<CalendarEntry>, Error> entry(std::int64_t id)
    {
        std::optional<CalendarEntry> out;
        auto const read = store::each_row(m_db.query(std::string{entry_columns} + "WHERE e.event_id = ? AND e.realm_id = ?", id, m_asked.realm),
            [&](store::Statement const& row) { out = entry_in(row); });
        if (!read)
            return cm::unexpected(read.error());
        return out;
    }

    template <class... Values>
    cm::expected<std::vector<CalendarGuest>, Error> guests(CalendarEntry const& of, std::string_view which, Values const&... values)
    {
        std::vector<CalendarGuest> out;
        auto const read = store::each_row(m_db.query(std::string{guest_columns} + "WHERE " + std::string{which} + " ORDER BY v.invite_id", values...),
            [&](store::Statement const& row) { out.push_back(guest_in(row, of)); });
        if (!read)
            return cm::unexpected(read.error());
        return out;
    }
    template <class... Values>
    cm::expected<std::optional<CalendarGuest>, Error> guest(std::string_view which, Values const&... values)
    {
        return guests(m_entry, which, values...).transform([](auto const& all) { return all.empty() ? std::nullopt : std::optional{all.front()}; });
    }
    cm::expected<std::vector<CalendarGuest>, Error> all_guests() { return guests(m_entry, "v.event_id = ?", std::int64_t{m_entry.id}); }

    template <class... Values>
    cm::expected<std::int64_t, Error> count(std::string_view sql, Values const&... values)
    {
        return m_db.scalar_int64(sql, values...).transform([](auto const& found) { return found.value_or(0); });
    }

    [[nodiscard]] bool may_change() const { return m_mine ? m_mine->rank != GuestRank::player : m_entry.creator == m_me.id || (is_announcement(m_entry) && m_me.arranges); }

    // --- Who hears what ---

    void tell(std::vector<std::uint32_t> to, CalendarNews news)
    {
        if (!to.empty())
            m_out.notices.push_back({std::move(to), std::move(news)});
    }
    Done reply(CalendarNews news)
    {
        news.answer = true;
        tell({m_me.id}, std::move(news));
        return {};
    }
    Done refuse(CalendarError why, std::string name = {})
    {
        CalendarNews news;
        news.kind = CalendarNewsKind::error;
        news.error = why;
        news.name = std::move(name);
        return reply(std::move(news));
    }

    // Who sees the event `m_entry`, but who asks.
    cm::expected<std::vector<std::uint32_t>, Error> others()
    {
        std::vector<std::uint32_t> out;
        auto const add_them = [&](store::Statement const& row) { out.push_back(u32(row.int64(0))); };
        auto read = store::each_row(m_db.query("SELECT character_id FROM calendar_invite WHERE event_id = ?", std::int64_t{m_entry.id}), add_them);
        if (read && of_a_guild(m_entry))
            read = store::each_row(m_db.query("SELECT character_id FROM guild_member WHERE guild_id = ?", std::int64_t{m_entry.guild}), add_them);
        if (!read)
            return cm::unexpected(read.error());
        std::ranges::sort(out);
        out.erase(std::ranges::unique(out).begin(), out.end());
        std::erase(out, m_me.id);
        return out;
    }
    // The same news for all who see it, and an answer for who asks.
    Done tell_all(CalendarNews const& news)
    {
        auto to = others();
        if (!to)
            return cm::unexpected(to.error());
        tell(std::move(*to), news);
        return reply(news);
    }

    // --- Its verbs ---

    Done list()
    {
        CalendarNews news;
        news.kind = CalendarNewsKind::list;
        auto const from = std::int64_t{kept_from(m_now)};
        auto const read = store::each_row(
            m_db.query(std::string{entry_columns} + "WHERE e.realm_id = ? AND e.starts_at >= ? AND (e.guild_id = ? OR EXISTS (SELECT 1 FROM calendar_invite v WHERE "
                                                    "v.event_id = e.event_id AND v.character_id = ?)) ORDER BY e.starts_at, e.event_id LIMIT ?",
                m_asked.realm, from, std::int64_t{m_me.guild}, std::int64_t{m_me.id}, static_cast<std::int64_t>(msg::max_calendar_entries)),
            [&](store::Statement const& row) {
                news.entries.push_back(entry_in(row));
                news.entries.back().text.clear();
            });
        if (!read)
            return read;
        auto mine = guests({}, "v.character_id = ?", std::int64_t{m_me.id});
        if (!mine)
            return cm::unexpected(mine.error());
        for (auto& one : *mine)
            if (auto const at = std::ranges::find(news.entries, one.event, &CalendarEntry::id); at != news.entries.end())
            {
                one.of_the_guild = of_a_guild(*at) && at->guild == m_me.guild;
                news.guests.push_back(one);
            }
        return reply(std::move(news));
    }

    Done pending()
    {
        auto const waiting = count("SELECT count(*) FROM calendar_invite v JOIN calendar_event e ON e.event_id = v.event_id WHERE v.character_id = ? AND v.status = ? "
                                   "AND e.starts_at > ? AND (e.flags & 16) = 0",
            std::int64_t{m_me.id}, GuestStatus::invited, std::int64_t{m_now});
        static_assert(flag::locked == 16);
        if (!waiting)
            return cm::unexpected(waiting.error());
        CalendarNews news;
        news.kind = CalendarNewsKind::pending;
        news.count = u32(*waiting);
        return reply(std::move(news));
    }

    // Without himself: his client puts him there.
    Done members()
    {
        if (m_me.guild == 0)
            return refuse(CalendarError::not_in_guild);
        CalendarNews news;
        news.kind = CalendarNewsKind::members;
        auto const read = store::each_row(
            m_db.query("SELECT m.character_id, p.level FROM guild_member m JOIN character_progress p ON p.character_id = m.character_id WHERE m.guild_id = ? AND "
                       "p.level >= ? AND p.level <= ? AND m.rank_index <= ? AND m.character_id <> ? ORDER BY m.rank_index, m.character_id LIMIT ?",
                std::int64_t{m_me.guild}, std::int64_t{m_request.min_level}, std::int64_t{m_request.max_level}, std::int64_t{m_request.rank_index}, std::int64_t{m_me.id},
                static_cast<std::int64_t>(msg::max_calendar_guests) - 1),
            [&](store::Statement const& row) {
                CalendarGuest one;
                one.character = u32(row.int64(0));
                one.level = static_cast<std::uint8_t>(row.int64(1));
                news.guests.push_back(one);
            });
        if (!read)
            return read;
        return reply(std::move(news));
    }

    Done open() { return show(msg::CalendarMade::opened); }

    Done show(msg::CalendarMade made)
    {
        auto all = all_guests();
        if (!all)
            return cm::unexpected(all.error());
        auto news = news_of(CalendarNewsKind::opened, m_entry);
        news.made = made;
        news.guests = std::move(*all);
        return reply(std::move(news));
    }

    // What its client sends is not what it may be: it is put right, or refused.
    std::optional<CalendarError> wrong_with(CalendarEntry& wanted) const
    {
        if (wanted.title.find_first_not_of(' ') == std::string::npos)
            return CalendarError::needs_title;
        auto const time = calendar_time(wanted.time);
        if (!time)
            return CalendarError::invalid_date;
        if (*time <= m_now)
            return CalendarError::passed;
        wanted.time = *time;
        wanted.lock_time = calendar_time(wanted.lock_time).value_or(0);
        wanted.flags &= known_flags;
        return std::nullopt;
    }

    Done add(CalendarEntry wanted, std::vector<CalendarGuest> const& with, msg::CalendarMade made)
    {
        if (auto const wrong = wrong_with(wanted))
            return refuse(*wrong);
        if (is_announcement(wanted))
            wanted.flags &= ~flag::guild;
        else if (!of_a_guild(wanted))
            wanted.flags |= flag::player;
        bool const guilds = of_a_guild(wanted);
        if (guilds && m_me.guild == 0)
            return refuse(CalendarError::not_in_guild);
        if (guilds && !m_me.arranges)
            return refuse(CalendarError::no_rights);
        auto const already = guilds
            ? count("SELECT count(*) FROM calendar_event WHERE guild_id = ? AND starts_at > ?", std::int64_t{m_me.guild}, std::int64_t{m_now})
            : count("SELECT count(*) FROM calendar_event WHERE creator_id = ? AND guild_id IS NULL AND starts_at > ?", std::int64_t{m_me.id}, std::int64_t{m_now});
        if (!already)
            return cm::unexpected(already.error());
        if (*already >= (guilds ? max_events_of_a_guild : max_events_of_a_player))
            return refuse(guilds ? CalendarError::guild_events_exceeded : CalendarError::events_exceeded);
        if (with.size() > msg::max_calendar_guests)
            return refuse(CalendarError::invites_exceeded);
        // Those of long ago go: whoever makes one pays for it, and nobody looks for them otherwise.
        if (auto const gone = m_db.exec("DELETE FROM calendar_event WHERE realm_id = ? AND starts_at < ?", m_asked.realm, std::int64_t{kept_from(m_now)}); !gone)
            return cm::unexpected(gone.error());
        auto const id = take_ids(m_db, IdKind::calendar_event);
        if (!id)
            return cm::unexpected(id.error());
        if (!*id)
            return refuse(CalendarError::internal);
        wanted.id = u32(**id);
        wanted.creator = m_me.id;
        wanted.guild = guilds ? m_me.guild : 0;
        m_entry = std::move(wanted);
        auto const put = m_db.exec("INSERT INTO calendar_event (event_id, realm_id, creator_id, guild_id, title, body_text, event_type, repeat_option, dungeon_id, starts_at, "
                                   "locks_at, flags) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            **id, m_asked.realm, std::int64_t{m_me.id}, guilds ? std::optional{std::int64_t{m_entry.guild}} : std::nullopt, m_entry.title, m_entry.text, m_entry.type,
            m_entry.repeat, std::int64_t{m_entry.dungeon}, std::int64_t{m_entry.time}, std::int64_t{m_entry.lock_time}, std::int64_t{m_entry.flags});
        if (!put)
            return cm::unexpected(put.error());
        if (auto const told = tell_the_guild(); !told)
            return told;
        if (!is_announcement(m_entry))
        {
            auto const own = put_guest(m_me, GuestStatus::confirmed, GuestRank::creator, 0);
            if (!own)
                return cm::unexpected(own.error());
            if (*own)
                alert({m_me.id}, **own);
            for (auto const& one : with)
                if (auto const done = add_guest(one); !done)
                    return done;
        }
        return show(made);
    }

    void alert(std::vector<std::uint32_t> to, CalendarGuest const& its)
    {
        auto news = news_of(CalendarNewsKind::alert, m_entry, its);
        news.entries.front().text.clear();
        news.by = m_me.id;
        tell(std::move(to), std::move(news));
    }

    // Its members have an event that they did not have, and no invitation. An announcement: its creator too.
    Done tell_the_guild()
    {
        if (!of_a_guild(m_entry))
            return {};
        auto to = others();
        if (!to)
            return cm::unexpected(to.error());
        if (is_announcement(m_entry))
            to->push_back(m_me.id);
        CalendarGuest none;
        none.event = m_entry.id;
        none.status = GuestStatus::not_signed_up;
        alert(std::move(*to), none);
        return {};
    }

    // Nothing: it has as many as it can.
    cm::expected<std::optional<CalendarGuest>, Error> put_guest(Who const& who, GuestStatus status, GuestRank rank, std::uint32_t answered_at)
    {
        auto const id = take_ids(m_db, IdKind::calendar_invite);
        if (!id)
            return cm::unexpected(id.error());
        if (!*id)
            return std::optional<CalendarGuest>{};
        auto const put = m_db.exec("INSERT INTO calendar_invite (invite_id, event_id, character_id, status, moderation, answered_at) VALUES (?, ?, ?, ?, ?, ?)", **id,
            std::int64_t{m_entry.id}, std::int64_t{who.id}, status, rank, std::int64_t{answered_at});
        if (!put)
            return cm::unexpected(put.error());
        return std::optional{CalendarGuest{.invite = u32(**id), .event = m_entry.id, .character = who.id, .level = who.level, .status = status, .rank = rank,
            .of_the_guild = of_a_guild(m_entry) && who.guild == m_entry.guild, .answered_at = answered_at}};
    }

    cm::expected<bool, Error> has_too_many(std::uint32_t character)
    {
        return count("SELECT count(*) FROM calendar_invite v JOIN calendar_event e ON e.event_id = v.event_id WHERE v.character_id = ? AND e.starts_at > ?",
            std::int64_t{character}, std::int64_t{m_now})
            .transform([](std::int64_t has) { return has >= max_invitations_of_a_player; });
    }

    // One of those invited from the start. His client asked for each of them before: who may not be there is left out.
    Done add_guest(CalendarGuest const& wanted)
    {
        if (wanted.character == m_me.id)
            return {};
        auto const found = who("i.character_id = ?", std::int64_t{wanted.character});
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return {};
        auto const why_not = may_come(**found);
        if (!why_not)
            return cm::unexpected(why_not.error());
        if (*why_not != CalendarError::none)
            return {};
        auto const twice = count("SELECT count(*) FROM calendar_invite WHERE event_id = ? AND character_id = ?", std::int64_t{m_entry.id}, std::int64_t{wanted.character});
        if (!twice)
            return cm::unexpected(twice.error());
        if (*twice != 0)
            return {};
        auto const put = put_guest(**found, GuestStatus::invited, wanted.rank == GuestRank::player ? GuestRank::player : GuestRank::moderator, 0);
        if (!put)
            return cm::unexpected(put.error());
        if (*put)
            alert({wanted.character}, **put);
        return {};
    }

    // Whether he may invite this one to `m_entry`.
    cm::expected<CalendarError, Error> may_come(Who const& other)
    {
        auto const ignores = count("SELECT count(*) FROM character_contact WHERE character_id = ? AND contact_id = ? AND is_ignored = 1", std::int64_t{other.id},
            std::int64_t{m_me.id});
        if (!ignores)
            return cm::unexpected(ignores.error());
        if (*ignores != 0)
            return CalendarError::ignoring_you;
        if (!m_asked.two_sides && other.faction && m_me.faction && *other.faction != *m_me.faction)
            return CalendarError::not_allied;
        if ((m_entry.flags & flag::guild) != 0 && m_me.guild != 0 && other.guild == m_me.guild)
            return CalendarError::no_guild_invites;
        auto const full = has_too_many(other.id);
        if (!full)
            return cm::unexpected(full.error());
        return *full ? CalendarError::other_invites_exceeded : CalendarError::none;
    }

    // While an event is written: may this one come?
    Done before_it_is_there()
    {
        m_entry.flags = m_request.entry.flags;
        auto const other = named();
        if (!other)
            return cm::unexpected(other.error());
        if (!*other)
            return {}; // he was told why
        auto news = news_of(CalendarNewsKind::invited, {}, {.character = (*other)->id, .level = (*other)->level});
        return reply(std::move(news));
    }

    // Who he names, if that one may come; else he is told why not.
    cm::expected<std::optional<Who>, Error> named()
    {
        auto found = who("i.name_key = ?", name_key(m_request.name));
        if (!found)
            return found;
        if (!*found)
            return refuse(CalendarError::player_not_found).transform([] { return std::optional<Who>{}; });
        auto const why_not = may_come(**found);
        if (!why_not)
            return cm::unexpected(why_not.error());
        if (*why_not == CalendarError::none)
            return found;
        return refuse(*why_not, (*found)->name).transform([] { return std::optional<Who>{}; });
    }

    Done update()
    {
        if (!may_change())
            return refuse(CalendarError::no_rights);
        auto wanted = m_request.entry;
        if (auto const wrong = wrong_with(wanted))
            return refuse(*wrong);
        auto const before = m_entry.time;
        // It stays what it is: a player's, a guild's.
        constexpr auto kind = flag::of_a_guild | flag::player;
        wanted.flags = (wanted.flags & ~kind) | (m_entry.flags & kind);
        wanted.id = m_entry.id;
        wanted.creator = m_entry.creator;
        wanted.guild = m_entry.guild;
        m_entry = std::move(wanted);
        auto const put = m_db.exec("UPDATE calendar_event SET title = ?, body_text = ?, event_type = ?, repeat_option = ?, dungeon_id = ?, starts_at = ?, locks_at = ?, "
                                   "flags = ? WHERE event_id = ?",
            m_entry.title, m_entry.text, m_entry.type, m_entry.repeat, std::int64_t{m_entry.dungeon}, std::int64_t{m_entry.time}, std::int64_t{m_entry.lock_time},
            std::int64_t{m_entry.flags}, std::int64_t{m_entry.id});
        if (!put)
            return cm::unexpected(put.error());
        auto news = news_of(CalendarNewsKind::changed, m_entry);
        news.old_time = before;
        return tell_all(news);
    }

    Done remove()
    {
        if (!may_change())
            return refuse(CalendarError::no_rights);
        auto const told = tell_all(news_of(CalendarNewsKind::removed, m_entry)); // while it is known who sees it
        if (!told)
            return told;
        return m_db.exec("DELETE FROM calendar_event WHERE event_id = ?", std::int64_t{m_entry.id}).transform([](int) {});
    }

    // His own, with those who were invited: they are asked again.
    Done copy()
    {
        if (!may_change())
            return refuse(CalendarError::no_rights);
        auto all = all_guests();
        if (!all)
            return cm::unexpected(all.error());
        std::erase_if(*all, [](CalendarGuest const& one) { return one.of_the_guild; }); // they sign up
        for (auto& one : *all)
            one.rank = one.rank == GuestRank::moderator ? GuestRank::moderator : GuestRank::player;
        auto wanted = m_entry;
        wanted.time = m_request.entry.time;
        wanted.lock_time = 0;
        wanted.flags &= ~flag::locked;
        return add(std::move(wanted), *all, msg::CalendarMade::copied);
    }

    Done invite()
    {
        if (is_announcement(m_entry))
            return refuse(CalendarError::no_such_event);
        if (!may_change())
            return refuse(CalendarError::no_rights);
        auto const other = named();
        if (!other)
            return cm::unexpected(other.error());
        if (!*other)
            return {};
        auto const all = all_guests();
        if (!all)
            return cm::unexpected(all.error());
        if (std::ranges::contains(*all, (*other)->id, &CalendarGuest::character))
            return refuse(CalendarError::already_invited, (*other)->name);
        if (all->size() >= msg::max_calendar_guests)
            return refuse(CalendarError::invites_exceeded);
        auto to = others(); // but the new one: he hears of the whole event
        if (!to)
            return cm::unexpected(to.error());
        auto const put = put_guest(**other, GuestStatus::invited, GuestRank::player, 0);
        if (!put)
            return cm::unexpected(put.error());
        if (!*put)
            return refuse(CalendarError::internal);
        alert({(*other)->id}, **put);
        auto const news = news_of(CalendarNewsKind::invited, m_entry, **put);
        tell(std::move(*to), news);
        return reply(news);
    }

    // Whether anyone still answers.
    [[nodiscard]] CalendarError over() const
    {
        return (m_entry.flags & flag::locked) != 0 ? CalendarError::locked : m_entry.time <= m_now ? CalendarError::passed : CalendarError::none;
    }

    Done change_status(CalendarGuest guest, GuestStatus status, std::uint32_t answered_at)
    {
        guest.status = status;
        guest.answered_at = answered_at;
        auto const put = m_db.exec("UPDATE calendar_invite SET status = ?, answered_at = ? WHERE invite_id = ?", status, std::int64_t{answered_at}, std::int64_t{guest.invite});
        if (!put)
            return cm::unexpected(put.error());
        return tell_all(news_of(CalendarNewsKind::status, m_entry, guest));
    }

    Done answer()
    {
        auto const status = m_request.status;
        if (!m_mine)
            return refuse(CalendarError::not_invited);
        if (auto const why_not = over(); why_not != CalendarError::none)
            return refuse(why_not);
        if (m_mine->rank == GuestRank::creator || (status != GuestStatus::accepted && status != GuestStatus::declined && status != GuestStatus::tentative))
            return refuse(CalendarError::no_rights);
        bool const approved = status == GuestStatus::accepted && (m_entry.flags & flag::approves) != 0;
        return change_status(*m_mine, approved ? GuestStatus::confirmed : status, m_now);
    }

    Done sign_up()
    {
        if ((m_entry.flags & flag::guild) == 0 || m_entry.guild != m_me.guild)
            return refuse(CalendarError::invalid_sign_up);
        if (auto const why_not = over(); why_not != CalendarError::none)
            return refuse(why_not);
        if (m_mine)
            return refuse(CalendarError::already_invited, m_me.name);
        auto const all = all_guests();
        if (!all)
            return cm::unexpected(all.error());
        if (all->size() >= msg::max_calendar_guests)
            return refuse(CalendarError::invites_exceeded);
        auto const status = m_request.status == GuestStatus::tentative ? GuestStatus::tentative
            : (m_entry.flags & flag::approves) != 0                    ? GuestStatus::confirmed
                                                                       : GuestStatus::signed_up;
        auto const put = put_guest(m_me, status, GuestRank::player, m_now);
        if (!put)
            return cm::unexpected(put.error());
        if (!*put)
            return refuse(CalendarError::internal);
        return tell_all(news_of(CalendarNewsKind::invited, m_entry, **put));
    }

    // The invitation he names.
    cm::expected<std::optional<CalendarGuest>, Error> chosen() { return guest("v.event_id = ? AND v.invite_id = ?", std::int64_t{m_entry.id}, std::int64_t{m_request.invite}); }

    Done uninvite()
    {
        auto const found = chosen();
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return refuse(CalendarError::no_such_invite);
        auto const& guest = **found;
        if (guest.character != m_me.id && !may_change())
            return refuse(CalendarError::no_rights);
        if (guest.rank == GuestRank::creator)
            return refuse(CalendarError::creator_stays);
        return take_out(guest, news_of(CalendarNewsKind::uninvited, m_entry, guest));
    }

    // `news`: for who asks.
    Done take_out(CalendarGuest const& guest, CalendarNews answer)
    {
        auto to = others();
        if (!to)
            return cm::unexpected(to.error());
        if (auto const gone = m_db.exec("DELETE FROM calendar_invite WHERE invite_id = ?", std::int64_t{guest.invite}); !gone)
            return cm::unexpected(gone.error());
        // He hears it as his own business; if it is of his guild he sees the event still.
        std::erase(*to, guest.character);
        tell({guest.character}, news_of(CalendarNewsKind::put_out, m_entry));
        tell(std::move(*to), news_of(CalendarNewsKind::uninvited, m_entry, guest));
        return reply(std::move(answer));
    }

    Done set_status()
    {
        auto const found = chosen();
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return refuse(CalendarError::no_such_invite);
        auto const& guest = **found;
        bool const signs_up = guest.of_the_guild && (m_entry.flags & flag::guild) != 0;
        bool const possible = m_request.status == GuestStatus::confirmed || m_request.status == GuestStatus::out || m_request.status == GuestStatus::standby ||
            m_request.status == GuestStatus::tentative || (!signs_up && (m_request.status == GuestStatus::accepted || m_request.status == GuestStatus::declined));
        if (!may_change() || !possible)
            return refuse(CalendarError::no_rights);
        return change_status(guest, m_request.status, guest.answered_at);
    }

    Done set_rank()
    {
        auto const found = chosen();
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return refuse(CalendarError::no_such_invite);
        auto guest = **found;
        if (!may_change() || guest.rank == GuestRank::creator || m_request.rank == GuestRank::creator)
            return refuse(CalendarError::no_rights);
        guest.rank = m_request.rank;
        if (auto const put = m_db.exec("UPDATE calendar_invite SET moderation = ? WHERE invite_id = ?", guest.rank, std::int64_t{guest.invite}); !put)
            return cm::unexpected(put.error());
        return tell_all(news_of(CalendarNewsKind::rank, m_entry, guest));
    }

    // What he complains of is seen by no game master yet: the invitation goes, as his client believes.
    Done complain()
    {
        if (!m_mine)
            return refuse(CalendarError::not_invited);
        if (m_mine->rank == GuestRank::creator)
            return refuse(CalendarError::creator_stays);
        CalendarNews news;
        news.kind = CalendarNewsKind::complained;
        return take_out(*m_mine, std::move(news));
    }

    store::Database& m_db;
    msg::CalendarAsk const& m_asked;
    msg::CalendarRequest const& m_request;
    std::uint32_t m_now;
    Who m_me;
    CalendarEntry m_entry;
    std::optional<CalendarGuest> m_mine; // his invitation to it
    msg::CalendarDone m_out;
};

} // namespace

std::optional<std::uint32_t> calendar_time(std::uint32_t time)
{
    namespace chrono = std::chrono;
    auto const minute = part(time, 0, 6);
    auto const hour = part(time, hour_at, 5);
    auto const month = part(time, month_at, 4);
    auto const year = part(time, year_at, 5);
    if (minute >= 60 || hour >= 24 || month >= 12)
        return std::nullopt;
    chrono::year_month_day const date{chrono::year{static_cast<int>(year) + 2000}, chrono::month{month + 1}, chrono::day{part(time, day_at, 6) + 1}};
    if (!date.ok())
        return std::nullopt;
    chrono::weekday const weekday{chrono::sys_days{date}};
    return minute | hour << hour_at | weekday.c_encoding() << weekday_at | part(time, day_at, 6) << day_at | month << month_at | year << year_at;
}

cm::expected<msg::CalendarDone, Error> ask_calendar(store::Database& db, msg::CalendarAsk const& asked)
{
    return store::atomically(db, [&]() -> cm::expected<msg::CalendarDone, Error> {
        Desk desk{db, asked};
        if (auto const done = desk.run(); !done)
            return cm::unexpected(done.error());
        return desk.take();
    });
}

cm::expected<void, Error> calendar_deleted(store::Database& db, std::int64_t character)
{
    if (auto const gone = db.exec("DELETE FROM calendar_event WHERE creator_id = ?", character); !gone)
        return cm::unexpected(gone.error());
    return db.exec("DELETE FROM calendar_invite WHERE character_id = ?", character).transform([](int) {});
}

cm::expected<void, Error> calendar_left_guild(store::Database& db, std::int64_t guild, std::int64_t character)
{
    if (auto const gone = db.exec("DELETE FROM calendar_event WHERE creator_id = ? AND guild_id = ?", character, guild); !gone)
        return cm::unexpected(gone.error());
    return db.exec("DELETE FROM calendar_invite WHERE character_id = ? AND event_id IN (SELECT event_id FROM calendar_event WHERE guild_id = ?)", character, guild)
        .transform([](int) {});
}

} // namespace cm::vault
