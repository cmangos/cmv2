// SPDX-License-Identifier: MIT
#include "relay/Tickets.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/Ticket.h"
#include "game/client/packets/WorldInfo.h"

#include <cm/link/Idempotent.h>
#include <cm/link/Text.h>

#include <cmath>
#include <utility>

namespace cm::relay
{

namespace msg = link::msg;
using client::Opcode;
using client::TicketAnswer;
using client::TicketNews;
using client::VersionOf;
using msg::TicketResult;
using msg::TicketVerb;

namespace
{

constexpr std::size_t max_line = 255;
constexpr float seconds_in_a_day = 86'400.0F;

float finite(float value)
{
    return std::isfinite(value) ? value : 0.0F;
}

float days(std::uint32_t seconds)
{
    return static_cast<float>(seconds) / seconds_in_a_day;
}

bool is_blank(std::string_view text)
{
    return text.find_first_not_of(" \t\r\n") == std::string_view::npos;
}

} // namespace

std::vector<Opcode> ticket_opcodes()
{
    std::vector out{Opcode::CMSG_GMTICKET_GETTICKET, Opcode::CMSG_GMTICKET_CREATE, Opcode::CMSG_GMTICKET_UPDATETEXT, Opcode::CMSG_GMTICKET_DELETETICKET,
        Opcode::CMSG_GMTICKET_SYSTEMSTATUS};
    if (client::since(link::Expansion::wotlk))
        out.push_back(Opcode::CMSG_GMTICKET_RESOLVE_RESPONSE);
    return out;
}

Tickets::Tickets(
    boost::asio::any_io_executor executor, client::Expansion version, std::uint64_t session, std::uint32_t account, std::uint32_t character, Hooks hooks)
    : m_executor(std::move(executor)), m_version(version), m_session(session), m_account(account), m_character(character), m_hooks(std::move(hooks))
{
}

template <class Request>
void Tickets::ask(Request request, std::function<void(typename Request::Reply const*)> then)
{
    request.session = m_session;
    request.account = m_account;
    request.character = m_character;
    if constexpr (requires { request.key; })
        request.key = m_hooks.next_key();
    link::call_until_final<Request>(
        m_executor, m_hooks.store, std::move(request),
        [weak = weak_from_this(), then = std::move(then)](cm::expected<typename Request::Reply, link::Error> const& answer) {
            auto const self = weak.lock();
            if (!self)
                return; // its client is gone
            VersionOf const scope{self->m_version};
            then(answer ? &*answer : nullptr);
        },
        {.attempt_timeout = m_hooks.attempt, .retry_delay = m_hooks.again, .deadline = m_hooks.give_up});
}

bool Tickets::take(Opcode opcode, std::span<const std::uint8_t> body)
{
    switch (opcode)
    {
    case Opcode::CMSG_GMTICKET_GETTICKET: show(); return true;
    case Opcode::CMSG_GMTICKET_CREATE: create(body); return true;
    case Opcode::CMSG_GMTICKET_UPDATETEXT: update(body); return true;
    case Opcode::CMSG_GMTICKET_DELETETICKET:
        edit(TicketVerb::abandon, [this](TicketResult result) {
            if (result == TicketResult::unavailable)
                return m_hooks.send(Opcode::SMSG_GMTICKET_DELETETICKET, client::write_ticket_error());
            m_has_one = false;
            m_hooks.send(Opcode::SMSG_GMTICKET_DELETETICKET, client::write_ticket_answer(TicketAnswer::deleted)); // even if there was none
        });
        return true;
    case Opcode::CMSG_GMTICKET_SYSTEMSTATUS: m_hooks.send(Opcode::SMSG_GMTICKET_SYSTEMSTATUS, client::write_tickets_are_taken()); return true;
    case Opcode::CMSG_GMTICKET_RESOLVE_RESPONSE:
        edit(TicketVerb::read, [this](TicketResult result) {
            if (result == TicketResult::unavailable)
                return m_hooks.send(Opcode::SMSG_GMTICKET_RESPONSE_ERROR, {});
            m_has_one = false;
            m_hooks.send(Opcode::SMSG_GMTICKET_RESOLVE_RESPONSE, client::write_ticket_resolved());
        });
        return true;
    default: return false;
    }
}

void Tickets::changed(msg::TicketChange change)
{
    switch (change)
    {
    case msg::TicketChange::answered: return show();
    case msg::TicketChange::taken:
        if (m_has_one)
            m_hooks.send(Opcode::SMSG_GM_TICKET_STATUS_UPDATE, client::write_ticket_news(TicketNews::changed));
        return;
    case msg::TicketChange::closed:
        if (std::exchange(m_has_one, false))
            m_hooks.send(Opcode::SMSG_GM_TICKET_STATUS_UPDATE, client::write_ticket_news(TicketNews::closed));
        return;
    case msg::TicketChange::created:
    case msg::TicketChange::updated:
    case msg::TicketChange::abandoned: return; // it did so itself
    }
}

// --- What there is ---

void Tickets::show()
{
    if (m_shows)
    {
        m_shows_again = true; // what is on its way may be older than what is asked now
        return;
    }
    m_shows = true;
    ask(msg::TicketQuery{}, [this](msg::TicketFound const* found) {
        m_shows = false;
        if (std::exchange(m_shows_again, false))
            return show();
        if (found == nullptr)
            return m_hooks.send(Opcode::SMSG_GMTICKET_GETTICKET, client::write_ticket_error());
        shown(*found);
    });
}

void Tickets::no_ticket()
{
    if (std::exchange(m_has_one, false))
        m_hooks.send(Opcode::SMSG_GM_TICKET_STATUS_UPDATE, client::write_ticket_news(TicketNews::closed));
    m_hooks.send(Opcode::SMSG_GMTICKET_GETTICKET, client::write_gm_ticket_none());
}

void Tickets::shown(msg::TicketFound const& found)
{
    if (!found.found)
        return no_ticket();
    auto const& ticket = found.ticket;
    if (ticket.state == msg::TicketState::answered)
    {
        if (client::since(link::Expansion::wotlk))
        {
            m_has_one = true;
            return m_hooks.send(Opcode::SMSG_GMTICKET_GET_RESPONSE, client::write_ticket_response(ticket.ticket, ticket.text, ticket.answer));
        }
        say("A game master has answered your ticket:");
        say(ticket.answer);
        edit(TicketVerb::read, [](TicketResult) {}); // not written, it is read again
        return no_ticket();
    }
    client::TicketShown out;
    out.id = ticket.ticket;
    out.text = ticket.text;
    out.category = ticket.category;
    out.age_days = days(ticket.age_s);
    out.oldest_age_days = days(ticket.oldest_age_s);
    out.updated_days = 0; // the wait of the others is known as it is now
    out.escalated = ticket.assigned;
    out.seen = ticket.seen;
    auto const body = client::write_gm_ticket(out);
    if (!body)
        return no_ticket(); // no text of the store holds a zero
    m_has_one = true;
    m_hooks.send(Opcode::SMSG_GMTICKET_GETTICKET, *body);
}

void Tickets::say(std::string_view text) const
{
    while (!text.empty())
    {
        auto const line = client::fit(text, max_line);
        client::ChatLine out;
        out.type = client::ChatType::CHAT_MSG_SYSTEM;
        out.language = client::language_universal;
        out.text = line;
        if (auto const packet = client::write_chat_line(out))
            m_hooks.send(packet->opcode, packet->body);
        text.remove_prefix(line.size());
    }
}

// --- What it writes ---

bool Tickets::too_soon() const
{
    return m_writes || (m_written != Clock::time_point{} && Clock::now() - m_written < m_hooks.between);
}

void Tickets::create(std::span<const std::uint8_t> body)
{
    auto const answer = [this](TicketAnswer said) { m_hooks.send(Opcode::SMSG_GMTICKET_CREATE, client::write_ticket_answer(said)); };
    auto const written = client::read_ticket_create(body);
    if (!written || is_blank(written->text) || too_soon())
        return answer(TicketAnswer::not_created);
    msg::TicketCreate request;
    request.category = written->category;
    request.map = written->map;
    request.x = finite(written->x);
    request.y = finite(written->y);
    request.z = finite(written->z);
    request.text = link::sanitize_text(written->text, msg::max_ticket_text);
    m_writes = true;
    ask(std::move(request), [this, answer](msg::TicketDone const* done) {
        m_writes = false;
        if (done != nullptr && done->result == TicketResult::ok)
        {
            m_written = Clock::now();
            return answer(TicketAnswer::created);
        }
        answer(done != nullptr && done->result == TicketResult::already_open ? TicketAnswer::already_open : TicketAnswer::not_created);
    });
}

void Tickets::update(std::span<const std::uint8_t> body)
{
    auto const answer = [this](TicketAnswer said) { m_hooks.send(Opcode::SMSG_GMTICKET_UPDATETEXT, client::write_ticket_answer(said)); };
    auto const written = client::read_ticket_update(body);
    if (!written || is_blank(written->text) || too_soon())
        return answer(TicketAnswer::not_updated);
    m_writes = true;
    edit(TicketVerb::text,
        [this, answer](TicketResult result) {
            m_writes = false;
            if (result != TicketResult::ok)
                return answer(TicketAnswer::not_updated);
            m_written = Clock::now();
            answer(TicketAnswer::updated);
        },
        written->category, link::sanitize_text(written->text, msg::max_ticket_text));
}

void Tickets::edit(TicketVerb verb, std::function<void(TicketResult)> then, std::uint8_t category, std::string text)
{
    msg::TicketEdit request;
    request.verb = verb;
    request.category = category;
    request.text = std::move(text);
    ask(std::move(request), [then = std::move(then)](msg::TicketDone const* done) { then(done != nullptr ? done->result : TicketResult::unavailable); });
}

} // namespace cm::relay
