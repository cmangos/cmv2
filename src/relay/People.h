// SPDX-License-Identifier: MIT
// /who, the friends and the ignored, between a client and the social service: its requests as messages, the answers as its packets.
// Nothing is kept but what a session asked, until it is answered: an answer does not say all of its question.
//
// Answered here: a /who that nobody can match, a /whois of a player who may not, and everything while the social service is away (nobody
// is found; "unknown friend response"). A list is then not answered: its client waits for nothing.
#pragma once

#include "relay/Channels.h"
#include "relay/Chat.h"

#include <cm/link/msg/SocialPeople.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace cm::relay
{


// The most of a session's contact requests remembered until they are answered (past it, the oldest is forgotten).
inline constexpr std::size_t max_contact_requests = 32;

// A session's requests about its contacts, from its entry in the world until they are answered: the social service's results do
// not say all of what they answer (`self` or `not_found`: a friend or an ignore? `unavailable`: a list? `not_friend`:
// which GUID?).
class ContactSession
{
public:
    using Time = std::chrono::steady_clock::time_point;

    struct Request
    {
        link::msg::ContactVerb verb = link::msg::ContactVerb::list;
        std::uint32_t guid = 0;
        std::uint32_t lists = 0; // a list's: those asked (contact_lists bits)
        Time at{};
    };

    void asked(Request request);
    // The request a list or a result answers, the oldest that fits it, taken out; none: nobody asked for it.
    [[nodiscard]] std::optional<Request> answered(link::msg::ContactEvent const& event);
    // None is answered any more: no link to the social service.
    void lost() noexcept { m_requests.clear(); }
    // the social service answered `chat_unavailable`: the requests it may be about (presence_wait) are not answered any more.
    void unavailable(Time now);
    // Its link fell: likewise, and the lists its client has may grow old (a friend that leaves meanwhile is told to
    // nobody): to be given again.
    void unlinked() noexcept { *this = {}; }

    // Its lists were given to its client since it entered, and since the social service was linked.
    [[nodiscard]] bool listed() const noexcept { return m_listed; }
    void list_given() noexcept { m_listed = true; }
    // The relay is to ask them for it: not given, and not asked, or asked long enough ago (first_ask_again, doubled at
    // each ask up to most_ask_again, as the channels: Channels.h).
    [[nodiscard]] bool list_due(Time now) const noexcept { return !m_listed && now - m_list_asked >= m_delay; }
    void list_asked(Time now);
    // Asked by the relay within join_answer_timeout, not given yet: a `chat_unavailable` may be its answer.
    [[nodiscard]] bool list_requested_lately(Time now) const noexcept
    {
        return !m_listed && now - m_list_asked <= join_answer_timeout;
    }

private:
    std::deque<Request> m_requests;
    bool m_listed = false;
    Time m_list_asked{};
    std::chrono::seconds m_delay{0};
};

// How often a session may ask, a game master's too. A /who every 5 s on the official servers (rule chat.who_time), counted from the last one
// that was served; those that come sooner get no answer. A /whois as often, whatever the rule says. The friends: so many changes, and so many notes, a second.
inline constexpr std::chrono::seconds whois_every{5};
inline constexpr std::size_t contact_changes_per_second = 10;
inline constexpr std::size_t contact_notes_per_second = 50;

class PeopleLimits
{
public:
    using Clock = std::chrono::steady_clock;

    // Whether this request may be handled at `now`; it counts then, and only then.
    [[nodiscard]] bool take(client::Opcode opcode, Clock::time_point now, Clock::duration who_every) noexcept;

private:
    // The times of the last N taken: one more when the oldest is a `span` ago (a window that slides).
    template <std::size_t N>
    struct Window
    {
        std::array<Clock::time_point, N> times;
        std::size_t oldest = 0;

        Window() noexcept { times.fill(Clock::time_point::min()); }
        [[nodiscard]] bool take(Clock::time_point now, Clock::duration span) noexcept
        {
            if (times[oldest] > now - span)
                return false;
            times[oldest] = now;
            oldest = (oldest + 1) % N;
            return true;
        }
    };

    Window<1> m_who;
    Window<1> m_whois;
    Window<contact_changes_per_second> m_changes;
    Window<contact_notes_per_second> m_notes;
};

// The client's requests that are read here, in its version.
[[nodiscard]] std::vector<client::Opcode> people_opcodes();

// A request of the client's: for the social service (its session, account and character are the caller's to fill), or answered
// at once (ChatPacket); nothing: not read, or not to be answered. `game_master`: the account's (a player's /whois is
// refused here; the level it needs is the social service's).
// `zones_with`: the zones whose name has this word, as its client names them (ZoneNames.h); none: a word is looked for elsewhere only.
using ZonesWith = std::function<std::vector<std::uint32_t>(std::string_view word)>;
using PeopleRequest = std::variant<std::monostate, link::msg::WhoQuery, link::msg::ContactCommand, ChatPacket>;
[[nodiscard]] PeopleRequest people_request(client::Opcode opcode, std::span<const std::uint8_t> body,
                                           ContactSession& session, bool game_master, ZonesWith const& zones_with = {});

// What the relay answers for the social service when it cannot be reached.
[[nodiscard]] std::optional<ChatPacket> unanswered(link::msg::WhoQuery const& query);
[[nodiscard]] std::optional<ChatPacket> unanswered(link::msg::ContactCommand const& command);

// the social service's events, for a session's client.
[[nodiscard]] ChatPacket render(link::msg::WhoResult const& result);
[[nodiscard]] ChatPacket render(link::msg::WhoisResult const& result);
// None for a kind or a text the relay cannot write yet (a text id: the catalogue is to come; the zones' defense: with
// the creatures; a ticket's alert).
[[nodiscard]] std::optional<ChatPacket> render(link::msg::AnnounceEvent const& event);
// A list is two packets in 1.12.1. Nothing for what the client does not wait for (a note kept).
[[nodiscard]] std::vector<ChatPacket> render(link::msg::ContactEvent const& event, ContactSession& session);

} // namespace cm::relay
