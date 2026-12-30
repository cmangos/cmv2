// SPDX-License-Identifier: MIT
#include "vault/db/Guilds.h"

#include "vault/db/Calendar.h"
#include "vault/db/Characters.h"
#include "vault/db/Ids.h"
#include "vault/db/Leases.h"
#include "vault/db/Several.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
namespace right = link::msg::guild_right;
using msg::GuildChange;
using msg::GuildLogKind;
using msg::GuildOp;
using msg::GuildResult;
using store::Error;
using Done = cm::expected<void, Error>;

namespace
{

// The ranks of a new guild: the five that every version of the game begins with.
struct FirstRank
{
    std::string_view name;
    std::uint32_t rights = 0;
};
constexpr std::array<FirstRank, msg::min_guild_ranks> first_ranks{
    {{"Guild Master", right::all}, {"Officer", right::all}, {"Veteran", right::member}, {"Member", right::member}, {"Initiate", right::member}}};

bool fits(std::string_view text, std::uint32_t most)
{
    auto const letters = std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; });
    return letters <= std::ptrdiff_t{most};
}

bool good_name(std::string_view name)
{
    return !name.empty() && fits(name, guild_text::name) && name.front() != ' ' && name.back() != ' ' &&
        std::ranges::none_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20U || c == 0x7F; });
}

std::optional<std::int64_t> or_null(std::uint32_t character)
{
    return character != 0 ? std::optional{std::int64_t{character}} : std::nullopt;
}

// What the roster shows of a member; the columns begin at `first`.
constexpr std::string_view member_columns = "m.character_id, m.rank_index, m.public_note, m.officer_note, i.name, g.level, i.class, i.gender, "
                                            "p.zone_id, g.logout_at FROM guild_member m JOIN character_identity i ON i.character_id = "
                                            "m.character_id JOIN character_place p ON p.character_id = m.character_id JOIN character_progress g "
                                            "ON g.character_id = m.character_id ";
msg::GuildMember member_of(store::Statement const& row, int first)
{
    auto const byte = [&](int column) { return static_cast<std::uint8_t>(row.int64(first + column)); };
    return {.character = static_cast<std::uint32_t>(row.int64(first)), .rank = byte(1), .public_note = row.text(first + 2), .officer_note = row.text(first + 3),
        .name = row.text(first + 4), .level = byte(5), .class_id = byte(6), .gender = byte(7), .zone = static_cast<std::uint32_t>(row.int64(first + 8)),
        .logout_at = row.optional_int64(first + 9).value_or(0)};
}

// Where a character is: its guild, 0 without one, and its rank there.
struct Seat
{
    std::uint32_t guild = 0;
    std::uint8_t rank = 0;
};
cm::expected<Seat, Error> seat_of(store::Database& db, std::int64_t character)
{
    Seat out;
    auto const read = store::each_row(db.query("SELECT guild_id, rank_index FROM guild_member WHERE character_id = ?", character),
        [&](store::Statement const& row) { out = {static_cast<std::uint32_t>(row.int64(0)), static_cast<std::uint8_t>(row.int64(1))}; });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

struct Rank
{
    std::uint32_t rights = 0;
    std::string name;
};

// A guild while it changes. Without its members: there may be thousands, and a change is about two of them.
class Changing
{
public:
    [[nodiscard]] static cm::expected<std::optional<Changing>, Error> read(store::Database& db, std::uint32_t guild)
    {
        std::optional<Changing> out;
        auto found = store::each_row(db.query("SELECT realm_id, leader_id, row_version FROM guild WHERE guild_id = ?", std::int64_t{guild}),
            [&](store::Statement const& row) {
                out = Changing{db, guild, static_cast<std::uint8_t>(row.int64(0)), static_cast<std::uint32_t>(row.int64(1)), from_db(row.int64(2))};
            });
        if (found && out)
            found = store::each_row(db.query("SELECT rights, rank_name FROM guild_rank WHERE guild_id = ? ORDER BY rank_index", std::int64_t{guild}),
                [&](store::Statement const& row) { out->m_ranks.push_back({static_cast<std::uint32_t>(row.int64(0)), row.text(1)}); });
        if (!found)
            return cm::unexpected(found.error());
        return out;
    }

    void is_new() { m_version = 0; } // nobody heard of it: its first change is the version 1

    [[nodiscard]] std::uint8_t realm() const { return m_realm; }
    [[nodiscard]] std::uint32_t leader() const { return m_leader; }
    [[nodiscard]] std::uint64_t version() const { return m_version; }
    [[nodiscard]] std::vector<Rank> const& ranks() const { return m_ranks; }
    [[nodiscard]] std::uint8_t lowest() const { return static_cast<std::uint8_t>(m_ranks.size() - 1); }
    [[nodiscard]] std::uint32_t rights(std::uint8_t rank) const { return rank == 0 ? right::all : m_ranks[rank].rights; }

    [[nodiscard]] cm::expected<std::int64_t, Error> members() const
    {
        return m_db->scalar_int64("SELECT count(*) FROM guild_member WHERE guild_id = ?", id()).transform([](auto const& n) { return n.value_or(0); });
    }
    [[nodiscard]] cm::expected<bool, Error> somebody_at(std::uint8_t rank) const
    {
        return m_db->scalar_int64("SELECT 1 FROM guild_member WHERE guild_id = ? AND rank_index = ? LIMIT 1", id(), rank).transform([](auto const& one) {
            return one.has_value();
        });
    }

    [[nodiscard]] Done join(std::uint32_t character, std::uint8_t rank, std::uint32_t by, std::int64_t now)
    {
        if (auto const done = m_db->exec("INSERT INTO guild_member (character_id, guild_id, rank_index, joined_at) VALUES (?, ?, ?, ?)", character, id(), rank, now); !done)
            return cm::unexpected(done.error());
        auto& change = add(GuildChange::joined, character, by);
        change.rank = rank;
        return store::each_row(m_db->query(std::string{"SELECT "} + std::string{member_columns} + "WHERE m.character_id = ?", character),
            [&](store::Statement const& row) { change.member = member_of(row, 0); });
    }
    [[nodiscard]] Done leave(std::uint32_t character, std::uint32_t by)
    {
        add(GuildChange::left, character, by);
        return run("DELETE FROM guild_member WHERE character_id = ?", character).and_then([&] { return calendar_left_guild(*m_db, id(), character); });
    }
    [[nodiscard]] Done set_rank(std::uint32_t character, std::uint8_t rank, std::uint32_t by)
    {
        add(GuildChange::member_rank, character, by).rank = rank;
        return run("UPDATE guild_member SET rank_index = ? WHERE character_id = ?", rank, character);
    }
    [[nodiscard]] Done lead(std::uint32_t character, std::uint32_t by)
    {
        m_leader = character;
        add(GuildChange::leader, character, by);
        return run("UPDATE guild SET leader_id = ? WHERE guild_id = ?", character, id());
    }
    [[nodiscard]] Done write_text(GuildChange which, std::string const& text, std::uint32_t by)
    {
        add(which, 0, by).text = text;
        return run(which == GuildChange::motd ? "UPDATE guild SET motd = ? WHERE guild_id = ?" : "UPDATE guild SET info = ? WHERE guild_id = ?", text, id());
    }
    [[nodiscard]] Done write_note(GuildChange which, std::uint32_t character, std::string const& text, std::uint32_t by)
    {
        add(which, character, by).text = text;
        return run(which == GuildChange::public_note ? "UPDATE guild_member SET public_note = ? WHERE character_id = ?"
                                                     : "UPDATE guild_member SET officer_note = ? WHERE character_id = ?",
            text, character);
    }
    [[nodiscard]] Done set_right(std::uint8_t rank, Rank const& wanted, std::uint32_t by)
    {
        auto& change = add(GuildChange::rank_rights, 0, by);
        change.rank = rank;
        change.rights = wanted.rights;
        change.text = wanted.name;
        return m_db->upsert("guild_rank", "guild_id, rank_index", "rank_name, rights", id(), rank, wanted.name, wanted.rights).transform([](int) {});
    }
    [[nodiscard]] Done remove_lowest(std::uint32_t by)
    {
        add(GuildChange::rank_removed, 0, by).rank = lowest();
        return run("DELETE FROM guild_rank WHERE guild_id = ? AND rank_index = ?", id(), lowest());
    }
    void rename(std::uint32_t character, std::string const& name) { add(GuildChange::renamed, character, 0).text = name; }
    [[nodiscard]] Done end(std::uint32_t by)
    {
        add(GuildChange::disbanded, 0, by);
        return run("DELETE FROM guild_event WHERE guild_id = ?", id())
            .and_then([&] { return run("DELETE FROM guild_member WHERE guild_id = ?", id()); })
            .and_then([&] { return run("DELETE FROM guild_rank WHERE guild_id = ?", id()); })
            .and_then([&] { return run("DELETE FROM guild WHERE guild_id = ?", id()); });
    }

    [[nodiscard]] Done note(GuildLogKind kind, std::uint32_t actor, std::uint32_t target, std::uint8_t rank, std::int64_t now) const
    {
        auto const last = m_db->scalar_int64("SELECT MAX(event_id) FROM guild_event WHERE guild_id = ?", id());
        if (!last)
            return cm::unexpected(last.error());
        auto const next = last->value_or(0) + 1;
        return run("INSERT INTO guild_event (guild_id, event_id, event_kind, actor_id, target_id, new_rank, happened_at) VALUES (?, ?, ?, ?, ?, ?, ?)", id(), next,
            kind, or_null(actor), or_null(target), rank, now)
            .and_then([&] { return run("DELETE FROM guild_event WHERE guild_id = ? AND event_id <= ?", id(), next - std::int64_t{msg::max_guild_log}); });
    }

    // The version it has now, on the disk; then what changed may be told.
    [[nodiscard]] Done finish(News& news) &&
    {
        if (!m_changes.empty() && m_changes.back().change != GuildChange::disbanded)
            if (auto const done = run("UPDATE guild SET row_version = ? WHERE guild_id = ?", to_db(m_version), id()); !done)
                return done;
        std::ranges::move(m_changes, std::back_inserter(news.guilds));
        return {};
    }

private:
    Changing(store::Database& db, std::uint32_t guild, std::uint8_t realm, std::uint32_t leader, std::uint64_t version)
        : m_db(&db), m_guild(guild), m_realm(realm), m_leader(leader), m_version(version)
    {
    }
    [[nodiscard]] std::int64_t id() const { return m_guild; }
    template <class... Args>
    [[nodiscard]] Done run(std::string_view sql, Args const&... args) const
    {
        return m_db->exec(sql, args...).transform([](int) {});
    }
    msg::GuildChanged& add(GuildChange what, std::uint32_t character, std::uint32_t by)
    {
        auto& change = m_changes.emplace_back();
        change.realm = m_realm;
        change.guild = m_guild;
        change.version = ++m_version;
        change.change = what;
        change.character = character;
        change.actor = by;
        return change;
    }

    store::Database* m_db;
    std::uint32_t m_guild;
    std::uint8_t m_realm;
    std::uint32_t m_leader;
    std::uint64_t m_version;
    std::vector<Rank> m_ranks;
    std::vector<msg::GuildChanged> m_changes;
};

using Decision = cm::expected<GuildResult, Error>;

Decision ok_if(Done const& done)
{
    if (!done)
        return cm::unexpected(done.error());
    return GuildResult::ok;
}

class Deciding
{
public:
    Deciding(store::Database& db, msg::GuildEdit const& asked, Changing& guild, std::int64_t now) : m_db(db), m_asked(asked), m_guild(guild), m_now(now) {}

    [[nodiscard]] Decision operator()()
    {
        auto const seat = seat_of(m_db, m_asked.actor);
        if (!seat)
            return cm::unexpected(seat.error());
        if (seat->guild != m_asked.guild)
            return GuildResult::not_in_guild;
        m_rank = seat->rank;
        m_leads = m_asked.actor == m_guild.leader();
        switch (m_asked.op)
        {
        case GuildOp::join: return join();
        case GuildOp::leave: return leave();
        case GuildOp::remove: return remove();
        case GuildOp::promote: return promote();
        case GuildOp::demote: return demote();
        case GuildOp::set_leader: return set_leader();
        case GuildOp::motd: return text(right::set_motd, GuildChange::motd, guild_text::motd);
        case GuildOp::info: return text(right::edit_info, GuildChange::info, guild_text::info);
        case GuildOp::public_note: return note(right::edit_public_note, GuildChange::public_note);
        case GuildOp::officer_note: return note(right::edit_officer_note, GuildChange::officer_note);
        case GuildOp::rank_add:
        case GuildOp::rank_edit: return rank();
        case GuildOp::rank_delete: return rank_delete();
        case GuildOp::disband:
            if (!m_leads)
                return GuildResult::no_rights;
            return ok_if(m_guild.end(m_asked.actor));
        case GuildOp::rank_bank: break;
        }
        return m_leads ? GuildResult::invalid : GuildResult::no_rights;
    }

private:
    [[nodiscard]] bool may(std::uint32_t what) const { return (m_guild.rights(m_rank) & what) != 0; }

    [[nodiscard]] Decision join()
    {
        if (!may(right::invite))
            return GuildResult::no_rights;
        auto const there = name_of(m_db, m_asked.realm, m_asked.target);
        if (!there)
            return cm::unexpected(there.error());
        if (!*there)
            return GuildResult::target_not_found;
        auto const seat = seat_of(m_db, m_asked.target);
        if (!seat)
            return cm::unexpected(seat.error());
        if (seat->guild != 0)
            return GuildResult::already_in_guild;
        auto const members = m_guild.members();
        if (!members)
            return cm::unexpected(members.error());
        if (*members >= std::int64_t{msg::max_guild_members})
            return GuildResult::invalid;
        auto const rank = m_guild.lowest();
        return ok_if(m_guild.join(m_asked.target, rank, m_asked.actor, m_now)
                         .and_then([&] { return m_guild.note(GuildLogKind::invited, m_asked.actor, m_asked.target, rank, m_now); })
                         .and_then([&] { return m_guild.note(GuildLogKind::joined, 0, m_asked.target, rank, m_now); }));
    }
    [[nodiscard]] Decision leave()
    {
        if (m_leads)
        {
            auto const members = m_guild.members();
            if (!members)
                return cm::unexpected(members.error());
            return *members > 1 ? Decision{GuildResult::leader_leave} : ok_if(m_guild.end(m_asked.actor));
        }
        return ok_if(m_guild.leave(m_asked.actor, m_asked.actor).and_then([&] {
            return m_guild.note(GuildLogKind::left, 0, m_asked.actor, m_rank, m_now);
        }));
    }
    [[nodiscard]] Decision remove()
    {
        return below(right::remove, 1, [&](std::uint8_t rank) {
            return ok_if(m_guild.leave(m_asked.target, m_asked.actor).and_then([&] {
                return m_guild.note(GuildLogKind::removed, m_asked.actor, m_asked.target, rank, m_now);
            }));
        });
    }
    [[nodiscard]] Decision promote()
    {
        return below(right::promote, 2, [&](std::uint8_t rank) { return move(static_cast<std::uint8_t>(rank - 1), GuildLogKind::promoted); });
    }
    [[nodiscard]] Decision demote()
    {
        return below(right::demote, 1, [&](std::uint8_t rank) {
            return rank >= m_guild.lowest() ? Decision{GuildResult::rank_too_low} : move(static_cast<std::uint8_t>(rank + 1), GuildLogKind::demoted);
        });
    }
    [[nodiscard]] Decision move(std::uint8_t rank, GuildLogKind kind)
    {
        return ok_if(m_guild.set_rank(m_asked.target, rank, m_asked.actor).and_then([&] {
            return m_guild.note(kind, m_asked.actor, m_asked.target, rank, m_now);
        }));
    }
    [[nodiscard]] Decision set_leader()
    {
        if (!m_leads)
            return GuildResult::no_rights;
        return on_member([&](std::uint8_t) -> Decision {
            if (m_asked.target == m_asked.actor)
                return GuildResult::invalid;
            return ok_if(m_guild.lead(m_asked.target, m_asked.actor)
                             .and_then([&] { return m_guild.set_rank(m_asked.target, 0, m_asked.actor); })
                             .and_then([&] { return m_guild.set_rank(m_asked.actor, 1, m_asked.actor); }));
        });
    }
    [[nodiscard]] Decision text(std::uint32_t what, GuildChange which, std::uint32_t most)
    {
        if (!may(what))
            return GuildResult::no_rights;
        if (!fits(m_asked.text, most))
            return GuildResult::invalid;
        return ok_if(m_guild.write_text(which, m_asked.text, m_asked.actor));
    }
    [[nodiscard]] Decision note(std::uint32_t what, GuildChange which)
    {
        if (!may(what))
            return GuildResult::no_rights;
        return on_member([&](std::uint8_t) -> Decision {
            if (!fits(m_asked.text, guild_text::note))
                return GuildResult::invalid;
            return ok_if(m_guild.write_note(which, m_asked.target, m_asked.text, m_asked.actor));
        });
    }
    [[nodiscard]] Decision rank()
    {
        if (!m_leads)
            return GuildResult::no_rights;
        bool const is_new = m_asked.op == GuildOp::rank_add;
        if (is_new && m_guild.ranks().size() >= msg::max_guild_rank_count)
            return GuildResult::ranks_locked;
        if ((!is_new && m_asked.rank >= m_guild.ranks().size()) || m_asked.text.empty() || !fits(m_asked.text, guild_text::rank))
            return GuildResult::invalid;
        auto const rank = is_new ? static_cast<std::uint8_t>(m_guild.ranks().size()) : m_asked.rank;
        auto const rights = is_new ? right::member : rank == 0 ? right::all : m_asked.rights;
        return ok_if(m_guild.set_right(rank, {rights, m_asked.text}, m_asked.actor));
    }
    [[nodiscard]] Decision rank_delete()
    {
        if (!m_leads)
            return GuildResult::no_rights;
        if (m_guild.ranks().size() <= msg::min_guild_ranks)
            return GuildResult::ranks_locked;
        auto const held = m_guild.somebody_at(m_guild.lowest());
        if (!held)
            return cm::unexpected(held.error());
        return *held ? Decision{GuildResult::ranks_locked} : ok_if(m_guild.remove_lowest(m_asked.actor));
    }

    // Who it is about, a member: `work` with his rank.
    template <class F>
    [[nodiscard]] Decision on_member(F const& work)
    {
        auto const seat = seat_of(m_db, m_asked.target);
        if (!seat)
            return cm::unexpected(seat.error());
        if (seat->guild == m_asked.guild)
            return work(seat->rank);
        return name_of(m_db, m_asked.realm, m_asked.target).transform([](std::optional<std::string> const& name) {
            return name ? GuildResult::target_not_in_guild : GuildResult::target_not_found;
        });
    }
    // The same of one who is `by` ranks at least below who asks.
    template <class F>
    [[nodiscard]] Decision below(std::uint32_t what, int by, F const& work)
    {
        if (!may(what))
            return GuildResult::no_rights;
        return on_member([&](std::uint8_t rank) -> Decision { return rank < m_rank + by ? Decision{GuildResult::rank_too_high} : work(rank); });
    }

    store::Database& m_db;
    msg::GuildEdit const& m_asked;
    Changing& m_guild;
    std::int64_t m_now;
    std::uint8_t m_rank = 0;
    bool m_leads = false;
};

} // namespace

cm::expected<NewGuild, Error> create_guild(
    store::Database& db, News& news, std::int64_t realm, std::string_view name, std::int64_t leader, std::int64_t now)
{
    return store::atomically(db, [&]() -> cm::expected<NewGuild, Error> {
        if (!good_name(name))
            return NewGuild{.result = GuildMade::name_invalid};
        auto const key = name_key(name);
        auto const taken = db.scalar_int64("SELECT 1 FROM guild WHERE realm_id = ? AND name_key = ?", realm, key);
        if (!taken)
            return cm::unexpected(taken.error());
        if (taken->has_value())
            return NewGuild{.result = GuildMade::name_taken};
        auto const there = name_of(db, realm, leader);
        if (!there)
            return cm::unexpected(there.error());
        if (!*there)
            return NewGuild{.result = GuildMade::no_leader};
        auto const seat = seat_of(db, leader);
        if (!seat)
            return cm::unexpected(seat.error());
        if (seat->guild != 0)
            return NewGuild{.result = GuildMade::leader_has_one};
        auto const id = take_ids(db, IdKind::guild);
        if (!id)
            return cm::unexpected(id.error());
        if (!*id)
            return NewGuild{.result = GuildMade::no_number};
        // Its version 1 is that its master joined.
        if (auto const done = db.exec("INSERT INTO guild (guild_id, realm_id, name, name_key, leader_id, created_at, row_version) VALUES (?, ?, ?, ?, ?, ?, 1)",
                **id, realm, name, key, leader, now);
            !done)
            return cm::unexpected(done.error());
        for (std::size_t i = 0; i < first_ranks.size(); ++i)
            if (auto const done = db.exec("INSERT INTO guild_rank (guild_id, rank_index, rank_name, rights) VALUES (?, ?, ?, ?)", **id,
                    static_cast<std::int64_t>(i), first_ranks[i].name, first_ranks[i].rights);
                !done)
                return cm::unexpected(done.error());
        auto guild = Changing::read(db, static_cast<std::uint32_t>(**id));
        if (!guild)
            return cm::unexpected(guild.error());
        (*guild)->is_new();
        if (auto const done = (*guild)->join(static_cast<std::uint32_t>(leader), 0, 0, now).and_then([&] { return std::move(**guild).finish(news); }); !done)
            return cm::unexpected(done.error());
        return NewGuild{.result = GuildMade::made, .guild = static_cast<std::uint32_t>(**id)};
    });
}

cm::expected<msg::GuildEditResult, Error> edit_guild(store::Database& db, News& news, msg::GuildEdit const& asked, std::int64_t now)
{
    return store::atomically(db, [&]() -> cm::expected<msg::GuildEditResult, Error> {
        auto guild = Changing::read(db, asked.guild);
        if (!guild)
            return cm::unexpected(guild.error());
        if (!*guild || (*guild)->realm() != asked.realm)
            return msg::GuildEditResult{.result = GuildResult::not_found, .version = 0};
        auto const before = (*guild)->version();
        if (asked.version != before)
            return msg::GuildEditResult{.result = GuildResult::version_conflict, .version = before};
        auto const decided = Deciding{db, asked, **guild, now}();
        if (!decided)
            return cm::unexpected(decided.error());
        msg::GuildEditResult const out{.result = *decided, .version = (*guild)->version()};
        if (out.version != before)
            if (auto const done = std::move(**guild).finish(news); !done)
                return cm::unexpected(done.error());
        return out;
    });
}

cm::expected<bool, Error> end_guild(store::Database& db, News& news, std::int64_t realm, std::uint32_t id)
{
    return store::atomically(db, [&]() -> cm::expected<bool, Error> {
        auto guild = Changing::read(db, id);
        if (!guild)
            return cm::unexpected(guild.error());
        if (!*guild || (*guild)->realm() != realm)
            return false;
        if (auto const done = (*guild)->end(0).and_then([&] { return std::move(**guild).finish(news); }); !done)
            return cm::unexpected(done.error());
        return true;
    });
}

cm::expected<std::map<std::uint32_t, msg::GuildMirror>, Error> guilds_of(
    store::Database& db, std::int64_t realm, std::span<std::uint32_t const> guilds)
{
    std::map<std::uint32_t, msg::GuildMirror> out;
    auto const of = [&](store::Statement const& row) { return out.find(static_cast<std::uint32_t>(row.int64(0))); };
    auto read = of_several(db, "SELECT guild_id, row_version, leader_id, name, motd, info, created_at FROM guild WHERE realm_id = ? AND guild_id IN ", "",
        realm, guilds, [&](store::Statement const& row) {
            auto const id = static_cast<std::uint32_t>(row.int64(0));
            out[id] = {.guild = id, .version = from_db(row.int64(1)), .leader = static_cast<std::uint32_t>(row.int64(2)), .ranks = {}, .members = {},
                .name = row.text(3), .motd = row.text(4), .info = row.text(5), .created_at = row.int64(6)};
        });
    if (read)
        read = of_several(db,
            "SELECT r.guild_id, r.rank_index, r.rights, r.rank_name FROM guild_rank r JOIN guild g ON g.guild_id = r.guild_id WHERE g.realm_id = ? AND "
            "r.guild_id IN ",
            " ORDER BY r.guild_id, r.rank_index", realm, guilds, [&](store::Statement const& row) {
                if (auto const it = of(row); it != out.end())
                    it->second.ranks.push_back({.rank = static_cast<std::uint8_t>(row.int64(1)), .rights = static_cast<std::uint32_t>(row.int64(2)), .name = row.text(3)});
            });
    if (read)
        read = of_several(db, std::string{"SELECT m.guild_id, "} + std::string{member_columns} + "WHERE i.realm_id = ? AND m.guild_id IN ",
            " ORDER BY m.guild_id, m.rank_index, m.joined_at, m.character_id", realm, guilds, [&](store::Statement const& row) {
                if (auto const it = of(row); it != out.end())
                    it->second.members.push_back(member_of(row, 1));
            });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<msg::GuildLog, Error> guild_log(store::Database& db, msg::GuildLogQuery const& asked)
{
    std::int64_t const id = asked.guild;
    auto const there = db.scalar_int64("SELECT 1 FROM guild WHERE guild_id = ? AND realm_id = ?", id, asked.realm);
    if (!there)
        return cm::unexpected(there.error());
    msg::GuildLog out;
    out.found = there->has_value();
    if (!out.found)
        return out;
    auto const read = store::each_row(
        db.query("SELECT event_kind, actor_id, target_id, new_rank, happened_at FROM guild_event WHERE guild_id = ? ORDER BY event_id", id),
        [&](store::Statement const& row) {
            auto const who = [&](int column) { return static_cast<std::uint32_t>(row.optional_int64(column).value_or(0)); };
            out.entries.push_back({static_cast<GuildLogKind>(row.int64(0)), who(1), who(2), static_cast<std::uint8_t>(row.int64(3)), row.int64(4)});
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<std::vector<GuildLine>, Error> guild_list(
    store::Database& db, std::int64_t realm, std::int64_t limit, std::optional<std::string_view> only)
{
    std::vector<GuildLine> out;
    auto const read = store::each_row(
        db.query("SELECT g.guild_id, g.name, i.name, (SELECT count(*) FROM guild_member m WHERE m.guild_id = g.guild_id), g.created_at FROM guild g "
                 "JOIN character_identity i ON i.character_id = g.leader_id WHERE g.realm_id = ? AND (? = 0 OR g.name_key = ?) ORDER BY g.name_key LIMIT ?",
            realm, only.has_value(), name_key(only.value_or("")), limit),
        [&](store::Statement const& row) { out.push_back({static_cast<std::uint32_t>(row.int64(0)), row.text(1), row.text(2), row.int64(3), row.int64(4)}); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

Done guild_member_deleted(store::Database& db, News& news, std::int64_t character, std::int64_t now)
{
    auto const seat = seat_of(db, character);
    if (!seat)
        return cm::unexpected(seat.error());
    if (seat->guild == 0)
        return {};
    auto found = Changing::read(db, seat->guild);
    if (!found)
        return cm::unexpected(found.error());
    auto& guild = *found;
    if (!guild)
        return {};
    auto& it = *guild;
    auto const who = static_cast<std::uint32_t>(character);
    if (it.leader() == who)
    {
        auto const chosen = db.scalar_int64("SELECT character_id FROM guild_member WHERE guild_id = ? AND character_id <> ? ORDER BY rank_index, joined_at, "
                                          "character_id LIMIT 1",
            std::int64_t{seat->guild}, character);
        if (!chosen)
            return cm::unexpected(chosen.error());
        auto const& heir = *chosen;
        if (!heir)
            return it.end(0).and_then([&] { return std::move(it).finish(news); });
        auto const next = static_cast<std::uint32_t>(*heir);
        if (auto const done = it.lead(next, 0).and_then([&] { return it.set_rank(next, 0, 0); }); !done)
            return done;
    }
    return it.leave(who, 0)
        .and_then([&] { return it.note(GuildLogKind::left, 0, who, seat->rank, now); })
        .and_then([&] { return std::move(it).finish(news); });
}

Done guild_member_renamed(store::Database& db, News& news, std::int64_t character, std::string const& name)
{
    auto const seat = seat_of(db, character);
    if (!seat)
        return cm::unexpected(seat.error());
    if (seat->guild == 0)
        return {};
    auto found = Changing::read(db, seat->guild);
    if (!found)
        return cm::unexpected(found.error());
    auto& guild = *found;
    if (!guild)
        return {};
    guild->rename(static_cast<std::uint32_t>(character), name);
    return std::move(*guild).finish(news);
}

} // namespace cm::vault
