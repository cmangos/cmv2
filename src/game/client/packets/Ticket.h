// SPDX-License-Identifier: MIT
// The tickets to the game masters, from the help window. SMSG_GMTICKET_GETTICKET, which shows one: WorldInfo.h.
//
//   CMSG_GMTICKET_CREATE         1.12.1: u8 category, u32 map, f32 x, y, z, cstring text, cstring (nothing yet); then, of the category 2 alone, what
//                                was said around it: u32 n, n of u32 its age in s, u32 size, a zlib stream
//                                2.4.3: u32 map, f32 x, y, z, cstring text, u32 whether it wants an answer, [3.3.5a: u8 it answers an answer,] and what
//                                was said, always
//   CMSG_GMTICKET_UPDATETEXT     [1.12.1: u8 category,] cstring text
//   CMSG_GMTICKET_GETTICKET, _DELETETICKET, _SYSTEMSTATUS, _RESOLVE_RESPONSE (3.3.5a)   nothing
//   SMSG_GMTICKET_CREATE, _UPDATETEXT, _DELETETICKET   u32 TicketAnswer
//   SMSG_GMTICKET_SYSTEMSTATUS   u32 1: they are taken
//   SMSG_GM_TICKET_STATUS_UPDATE u32 TicketNews
//   SMSG_GMTICKET_GET_RESPONSE   3.3.5a: u32 the number of the answer, u32 of the ticket, cstring its text, 4 cstring: the answer
//   SMSG_GMTICKET_RESOLVE_RESPONSE 3.3.5a: u8 whether its player is asked what he thinks of it; _RESPONSE_ERROR: nothing
//
// For who sends them:
//   - After `created` and `updated` the client asks for its ticket again: it is answered at once.
//   - 3.3.5a's client keeps the number of its ticket until it hears `closed`, `deleted`, or enters the world. While it has one it writes no new
//     one, and says nothing of it; that there is no ticket (SMSG_GMTICKET_GETTICKET 10) does not make it forget.
//   - Anything but `deleted` for a CMSG_GMTICKET_DELETETICKET reads as an error, even if there was none.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

enum class TicketAnswer : std::uint32_t
{
    already_open = 1,
    created = 2,
    not_created = 3,
    updated = 4,
    not_updated = 5,
    deleted = 9,
};

enum class TicketNews : std::uint32_t
{
    changed = 1, // the client asks for it again
    closed = 2,
};

struct TicketWritten
{
    std::uint8_t category = 0; // 1.12.1; else 0
    std::uint32_t map = 0;     // as its client says: not to be believed
    float x = 0, y = 0, z = 0;
    std::string text;
};
// What was said around it is not read.
[[nodiscard]] cm::expected<TicketWritten, std::string> read_ticket_create(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<TicketWritten, std::string> read_ticket_update(std::span<const std::uint8_t> body); // the category and the text

[[nodiscard]] std::vector<std::uint8_t> write_ticket_answer(TicketAnswer answer);
[[nodiscard]] std::vector<std::uint8_t> write_ticket_error(); // instead of one: it could not be read
[[nodiscard]] std::vector<std::uint8_t> write_tickets_are_taken();
[[nodiscard]] std::vector<std::uint8_t> write_ticket_news(TicketNews news);
// 3.3.5a. `answer`: 3999 bytes at most, the rest is not shown.
[[nodiscard]] std::vector<std::uint8_t> write_ticket_response(std::uint32_t ticket, std::string_view text, std::string_view answer);
[[nodiscard]] std::vector<std::uint8_t> write_ticket_resolved();

// As the client sends them (the tests), with nothing said around.
[[nodiscard]] std::vector<std::uint8_t> write_ticket_create(TicketWritten const& ticket);
[[nodiscard]] std::vector<std::uint8_t> write_ticket_update(TicketWritten const& ticket);

} // namespace cm::client
