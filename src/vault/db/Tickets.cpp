// SPDX-License-Identifier: MIT
#include "vault/db/Tickets.h"

#include "vault/db/Ids.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <limits>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
using msg::TicketChange;
using msg::TicketResult;
using msg::TicketState;
using store::Error;

namespace
{

constexpr std::string_view columns = "SELECT t.ticket_id, t.character_id, i.name, i.account_id, t.category, t.state, t.map_id, t.pos_x, t.pos_y, t.pos_z, "
                                     "t.body_text, t.created_at, t.updated_at, t.seen_at, t.closed_at, t.assignee_account_id, t.answer, t.notes "
                                     "FROM gm_ticket t JOIN character_identity i ON i.character_id = t.character_id WHERE t.realm_id = ? AND ";

Ticket ticket_in(store::Statement const& row)
{
    Ticket out;
    out.id = row.int64(0);
    out.character = row.int64(1);
    out.author = row.text(2);
    out.account = row.int64(3);
    out.category = static_cast<std::uint8_t>(row.int64(4));
    out.state = static_cast<TicketState>(row.int64(5));
    out.map = row.int64(6);
    out.x = row.real(7);
    out.y = row.real(8);
    out.z = row.real(9);
    out.text = row.text(10);
    out.created_at = row.int64(11);
    out.updated_at = row.int64(12);
    out.seen_at = row.optional_int64(13);
    out.closed_at = row.optional_int64(14);
    out.assignee = row.optional_int64(15).value_or(0);
    out.answer = row.text(16);
    out.notes = row.text(17);
    return out;
}

bool waits(TicketState state)
{
    return state == TicketState::open || state == TicketState::answered;
}

template <class... Values>
cm::expected<std::optional<Ticket>, Error> one(store::Database& db, std::int64_t realm, std::string_view which, Values const&... values)
{
    std::optional<Ticket> out;
    auto const read = store::each_row(db.query(std::string{columns} + std::string{which}, realm, values...),
        [&](store::Statement const& row) { out = ticket_in(row); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// The one that is open, or answered and not read.
cm::expected<std::optional<Ticket>, Error> waiting(store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character)
{
    return one(db, realm, "t.character_id = ? AND i.account_id = ? AND i.deleted_at IS NULL AND t.state IN (0, 3)", character, account);
}
static_assert(static_cast<int>(TicketState::open) == 0 && static_cast<int>(TicketState::answered) == 3);

msg::TicketDone answer(TicketResult result, std::int64_t ticket = 0)
{
    return {.result = result, .ticket = static_cast<std::uint32_t>(ticket)};
}

void tell(News& news, std::int64_t realm, Ticket const& ticket, TicketChange change)
{
    news.tickets.push_back({.realm = static_cast<std::uint8_t>(realm), .ticket = static_cast<std::uint32_t>(ticket.id), .change = change,
        .author = static_cast<std::uint32_t>(ticket.character), .author_name = ticket.author});
}

std::uint32_t seconds(std::int64_t from, std::int64_t to)
{
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(to - from, 0, std::numeric_limits<std::uint32_t>::max()));
}

} // namespace

cm::expected<msg::TicketDone, Error> open_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t account, msg::TicketCreate const& asked, std::int64_t now)
{
    return store::atomically(db, [&]() -> cm::expected<msg::TicketDone, Error> {
        std::optional<std::string> name;
        auto const read = store::each_row(
            db.query("SELECT name FROM character_identity WHERE character_id = ? AND realm_id = ? AND account_id = ? AND deleted_at IS NULL", asked.character,
                realm, account),
            [&](store::Statement const& row) { name = row.text(0); });
        if (!read)
            return cm::unexpected(read.error());
        if (!name)
            return answer(TicketResult::not_found);
        auto const other = waiting(db, realm, account, asked.character);
        if (!other)
            return cm::unexpected(other.error());
        if (*other && (*other)->state == TicketState::open)
            return answer((*other)->text == asked.text ? TicketResult::ok : TicketResult::already_open, (*other)->id);
        if (*other)
            if (auto const closed = db.exec("UPDATE gm_ticket SET state = ?, closed_at = ? WHERE ticket_id = ?", TicketState::closed, now, (*other)->id); !closed)
                return cm::unexpected(closed.error());
        if (auto const gone = db.exec("DELETE FROM gm_ticket WHERE character_id = ? AND state = ?", asked.character, TicketState::abandoned); !gone)
            return cm::unexpected(gone.error());
        auto const id = take_ids(db, IdKind::ticket);
        if (!id)
            return cm::unexpected(id.error());
        if (!*id)
            return answer(TicketResult::unavailable);
        auto const put = db.exec("INSERT INTO gm_ticket (ticket_id, realm_id, character_id, category, state, map_id, pos_x, pos_y, pos_z, body_text, created_at, "
                                 "updated_at, answer, notes) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '', '')",
            **id, realm, asked.character, asked.category, TicketState::open, asked.map, static_cast<double>(asked.x), static_cast<double>(asked.y),
            static_cast<double>(asked.z), asked.text, now, now);
        if (!put)
            return cm::unexpected(put.error());
        Ticket opened;
        opened.id = **id;
        opened.character = asked.character;
        opened.author = *name;
        tell(news, realm, opened, TicketChange::created);
        return answer(TicketResult::ok, **id);
    });
}

cm::expected<msg::TicketDone, Error> edit_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t account, msg::TicketEdit const& asked, std::int64_t now)
{
    return store::atomically(db, [&]() -> cm::expected<msg::TicketDone, Error> {
        auto const found = waiting(db, realm, account, asked.character);
        if (!found)
            return cm::unexpected(found.error());
        bool const of_the_answer = asked.verb == msg::TicketVerb::read;
        if (!*found || (*found)->state != (of_the_answer ? TicketState::answered : TicketState::open))
            return answer(TicketResult::not_found);
        auto const& ticket = **found;
        auto const changed = asked.verb == msg::TicketVerb::text
            ? db.exec("UPDATE gm_ticket SET body_text = ?, category = ?, updated_at = ?, seen_at = NULL WHERE ticket_id = ?", asked.text, asked.category, now, ticket.id)
            : db.exec("UPDATE gm_ticket SET state = ?, closed_at = ? WHERE ticket_id = ?", of_the_answer ? TicketState::closed : TicketState::abandoned, now, ticket.id);
        if (!changed)
            return cm::unexpected(changed.error());
        if (!of_the_answer)
            tell(news, realm, ticket, asked.verb == msg::TicketVerb::text ? TicketChange::updated : TicketChange::abandoned);
        return answer(TicketResult::ok, ticket.id);
    });
}

cm::expected<msg::TicketFound, Error> own_ticket(store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character, std::int64_t now)
{
    auto const found = waiting(db, realm, account, character);
    if (!found)
        return cm::unexpected(found.error());
    msg::TicketFound out;
    if (!*found)
        return out;
    auto const oldest = db.scalar_int64("SELECT min(created_at) FROM gm_ticket WHERE realm_id = ? AND state = ?", realm, TicketState::open);
    if (!oldest)
        return cm::unexpected(oldest.error());
    auto const& ticket = **found;
    out.found = true;
    out.ticket = {.ticket = static_cast<std::uint32_t>(ticket.id), .category = ticket.category, .state = ticket.state, .text = ticket.text,
        .age_s = seconds(ticket.created_at, now), .oldest_age_s = seconds(oldest->value_or(ticket.created_at), now), .seen = ticket.seen_at.has_value(),
        .assigned = ticket.assignee != 0, .answer = ticket.answer};
    return out;
}

cm::expected<std::optional<Ticket>, Error> find_ticket(store::Database& db, std::int64_t realm, std::int64_t id)
{
    return one(db, realm, "t.ticket_id = ?", id);
}

cm::expected<std::vector<Ticket>, Error> tickets_of(store::Database& db, std::int64_t realm, bool all, std::int64_t limit)
{
    std::vector<Ticket> out;
    auto const read = store::each_row(db.query(std::string{columns} + (all ? "t.state >= ?" : "t.state = ?") + " ORDER BY t.created_at, t.ticket_id LIMIT ?", realm,
                                          TicketState::open, limit),
        [&](store::Statement const& row) { out.push_back(ticket_in(row)); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

namespace
{

// `work`: what is done of one that waits still.
template <class Work>
cm::expected<Handled, Error> handle(store::Database& db, std::int64_t realm, std::int64_t id, Work work)
{
    return store::atomically(db, [&]() -> cm::expected<Handled, Error> {
        auto const found = find_ticket(db, realm, id);
        if (!found)
            return cm::unexpected(found.error());
        if (!*found)
            return Handled::not_found;
        if (!waits((*found)->state))
            return Handled::over;
        return work(**found);
    });
}

} // namespace

cm::expected<Handled, Error> close_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::string const& answer_text, std::int64_t now)
{
    return handle(db, realm, id, [&](Ticket const& ticket) -> cm::expected<Handled, Error> {
        bool const to_read = !answer_text.empty();
        // Closed after all, one that was answered keeps its answer.
        auto const changed = to_read
            ? db.exec("UPDATE gm_ticket SET state = ?, answer = ?, seen_at = coalesce(seen_at, ?) WHERE ticket_id = ?", TicketState::answered, answer_text, now, id)
            : db.exec("UPDATE gm_ticket SET state = ?, closed_at = ?, seen_at = coalesce(seen_at, ?) WHERE ticket_id = ?", TicketState::closed, now, now, id);
        if (!changed)
            return cm::unexpected(changed.error());
        tell(news, realm, ticket, to_read ? TicketChange::answered : TicketChange::closed);
        return Handled::done;
    });
}

cm::expected<Handled, Error> assign_ticket(store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::int64_t account, std::int64_t now)
{
    return handle(db, realm, id, [&](Ticket const& ticket) -> cm::expected<Handled, Error> {
        auto const to = account != 0 ? std::optional{account} : std::nullopt;
        if (auto const changed = db.exec("UPDATE gm_ticket SET assignee_account_id = ?, seen_at = coalesce(seen_at, ?) WHERE ticket_id = ?", to, now, id); !changed)
            return cm::unexpected(changed.error());
        tell(news, realm, ticket, TicketChange::taken);
        return Handled::done;
    });
}

cm::expected<Handled, Error> note_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::string const& line, std::int64_t now)
{
    return handle(db, realm, id, [&](Ticket const& ticket) -> cm::expected<Handled, Error> {
        auto const notes = ticket.notes.empty() ? line : ticket.notes + "\n" + line;
        if (notes.size() > max_ticket_notes)
            return Handled::too_long;
        if (auto const changed = db.exec("UPDATE gm_ticket SET notes = ?, seen_at = coalesce(seen_at, ?) WHERE ticket_id = ?", notes, now, id); !changed)
            return cm::unexpected(changed.error());
        if (!ticket.seen_at)
            tell(news, realm, ticket, TicketChange::taken);
        return Handled::done;
    });
}

} // namespace cm::vault
