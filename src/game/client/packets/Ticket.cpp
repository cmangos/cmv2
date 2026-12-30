// SPDX-License-Identifier: MIT
#include "game/client/packets/Ticket.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

namespace
{

constexpr std::size_t max_sent = 4000;     // a text of the client: 500 characters, 1999 bytes in 1.12.1
constexpr std::size_t max_ticket = 1999;   // what it reads of its own
constexpr std::size_t max_response = 3999; // of each part of an answer
constexpr std::uint32_t wants_an_answer = 0x11;

std::vector<std::uint8_t> number(std::uint32_t value)
{
    bytes::Writer w{4};
    w.u32(value);
    return std::move(w).take();
}

std::string_view whole(std::string_view text, std::size_t most)
{
    return fit(first_string(text), most);
}

} // namespace

cm::expected<TicketWritten, std::string> read_ticket_create(std::span<const std::uint8_t> body)
{
    bool const first = before(Expansion::tbc);
    bytes::Reader r{body};
    TicketWritten out;
    if (first)
        out.category = r.u8();
    out.map = r.u32();
    out.x = r.f32();
    out.y = r.f32();
    out.z = r.f32();
    out.text = r.cstring(max_sent);
    if (first)
        (void)r.cstring(max_sent);
    else
        (void)r.u32();
    if (since(Expansion::wotlk))
        (void)r.u8();
    if (!r.ok())
        return cm::unexpected(std::string{"CMSG_GMTICKET_CREATE: cut short"});
    return out;
}

cm::expected<TicketWritten, std::string> read_ticket_update(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TicketWritten out;
    if (before(Expansion::tbc))
        out.category = r.u8();
    out.text = r.cstring(max_sent);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_GMTICKET_UPDATETEXT: not a text"});
    return out;
}

std::vector<std::uint8_t> write_ticket_answer(TicketAnswer answer)
{
    return number(static_cast<std::uint32_t>(answer));
}

std::vector<std::uint8_t> write_ticket_error()
{
    return number(0);
}

std::vector<std::uint8_t> write_tickets_are_taken()
{
    return number(1);
}

std::vector<std::uint8_t> write_ticket_news(TicketNews news)
{
    return number(static_cast<std::uint32_t>(news));
}

std::vector<std::uint8_t> write_ticket_response(std::uint32_t ticket, std::string_view text, std::string_view answer)
{
    bytes::Writer w{32 + text.size() + answer.size()};
    w.u32(ticket); // the answer has the number of its ticket: there is one for each
    w.u32(ticket);
    w.cstring(whole(text, max_ticket));
    w.cstring(whole(answer, max_response));
    for (int part = 1; part < 4; ++part)
        w.cstring("");
    return std::move(w).take();
}

std::vector<std::uint8_t> write_ticket_resolved()
{
    return {0};
}

std::vector<std::uint8_t> write_ticket_create(TicketWritten const& ticket)
{
    bytes::Writer w{64 + ticket.text.size()};
    if (before(Expansion::tbc))
        w.u8(ticket.category);
    w.u32(ticket.map);
    w.f32(ticket.x);
    w.f32(ticket.y);
    w.f32(ticket.z);
    w.cstring(ticket.text);
    if (before(Expansion::tbc))
    {
        w.cstring("Reserved for future use");
        return std::move(w).take();
    }
    w.u32(wants_an_answer);
    if (since(Expansion::wotlk))
        w.u8(0);
    w.u32(0);
    w.u32(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_ticket_update(TicketWritten const& ticket)
{
    bytes::Writer w{4 + ticket.text.size()};
    if (before(Expansion::tbc))
        w.u8(ticket.category);
    w.cstring(ticket.text);
    return std::move(w).take();
}

} // namespace cm::client
