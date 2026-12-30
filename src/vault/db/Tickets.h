// SPDX-License-Identifier: MIT
// The tickets to the game masters (link/msg/StoreTicket.h). A row for each:
//
//      open ---(answered by a game master)---> answered ---(read by its author)---> closed
//        +-----(closed without an answer)-------------------------------------------> closed
//        +-----(its author does not want it any more)------> abandoned
//
// A character has one that is open or answered at most, and one that is abandoned at most: the next one takes its place, so that nobody fills
// the database. They go with the character when it is erased.
#pragma once

#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::vault
{

inline constexpr std::size_t max_ticket_notes = 16'000; // bytes, all its lines

// --- Its author's: `account` is his ---

[[nodiscard]] cm::expected<link::msg::TicketDone, store::Error> open_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t account, link::msg::TicketCreate const& asked, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::TicketDone, store::Error> edit_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t account, link::msg::TicketEdit const& asked, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::TicketFound, store::Error> own_ticket(
    store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t character, std::int64_t now);

// --- The game masters' ---

struct Ticket
{
    std::int64_t id = 0;
    std::int64_t character = 0;
    std::string author;
    std::int64_t account = 0;
    std::uint8_t category = 0;
    link::msg::TicketState state = link::msg::TicketState::open;
    std::int64_t map = 0;
    double x = 0, y = 0, z = 0;
    std::string text;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0; // his last text
    std::optional<std::int64_t> seen_at; // since then
    std::optional<std::int64_t> closed_at;
    std::int64_t assignee = 0; // an account; 0: nobody
    std::string answer;
    std::string notes;
};

[[nodiscard]] cm::expected<std::optional<Ticket>, store::Error> find_ticket(store::Database& db, std::int64_t realm, std::int64_t id);
// The oldest first. `all`: not only the open ones.
[[nodiscard]] cm::expected<std::vector<Ticket>, store::Error> tickets_of(store::Database& db, std::int64_t realm, bool all, std::int64_t limit);

enum class Handled : std::uint8_t
{
    done,
    not_found,
    over,     // closed or abandoned
    too_long, // a note, with the others
};
// Without an answer, it is closed at once.
[[nodiscard]] cm::expected<Handled, store::Error> close_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::string const& answer, std::int64_t now);
// To an account; 0: to nobody. It was seen, then.
[[nodiscard]] cm::expected<Handled, store::Error> assign_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::int64_t account, std::int64_t now);
// For the game masters alone: a line behind the others.
[[nodiscard]] cm::expected<Handled, store::Error> note_ticket(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::string const& line, std::int64_t now);

} // namespace cm::vault
