// SPDX-License-Identifier: MIT
#include "relay/People.h"

#include "game/client/Languages.h"
#include "game/client/Version.h"
#include "game/client/packets/People.h"
#include <cm/link/Text.h>

#include <algorithm>
#include <limits>
#include <string>
#include <string_view>

namespace cm::relay
{

namespace lm = link::msg;
namespace presence = client::friend_presence;
using client::ChatType;
using client::FriendResult;
using client::Opcode;

static_assert(client::max_who_zones <= lm::max_who_zones && client::max_who_words <= lm::max_who_strings);
static_assert(client::contact_lists::friends == lm::contact_flag::friend_ &&
              client::contact_lists::ignored == lm::contact_flag::ignored);

namespace
{

// The client's highest level: as an upper bound, it is none.
constexpr std::uint32_t no_level_bound = 100;

ContactSession::Time now()
{
    return std::chrono::steady_clock::now();
}

ChatPacket notification(std::string_view text)
{
    return {Opcode::SMSG_NOTIFICATION, client::write_notification(text)};
}

// A line of the system. None: this version cannot write it.
std::optional<ChatPacket> system_line(std::string_view text)
{
    client::ChatLine line;
    line.type = ChatType::CHAT_MSG_SYSTEM;
    line.language = client::language_universal;
    line.text = text;
    auto packet = client::write_chat_line(line);
    return packet ? std::optional{std::move(*packet)} : std::nullopt;
}

ChatPacket friend_status(client::FriendStatus const& status)
{
    return {Opcode::SMSG_FRIEND_STATUS, client::write_friend_status(status)};
}

std::uint8_t status_of(lm::Contact const& contact) noexcept
{
    if (!contact.online)
        return presence::offline;
    return contact.dnd ? presence::dnd : contact.afk ? presence::afk : presence::online;
}

client::FriendStatus about(FriendResult result, lm::Contact const& contact)
{
    client::FriendStatus out;
    out.result = result;
    out.guid = contact.guid;
    out.note = contact.note;
    out.status = status_of(contact);
    out.zone = contact.zone;
    out.level = contact.level;
    out.class_id = contact.class_id;
    return out;
}

// the social service's query of a client's /who; none: nobody can match.
std::optional<lm::WhoQuery> who_query(client::WhoRequest const& request, ZonesWith const& zones_with)
{
    constexpr std::uint32_t top = std::numeric_limits<std::uint8_t>::max();
    // 0 on the link is "no bound" and "any": the client's 0 (a level it reads as 0, a race or a class it does not
    // know) matches nobody.
    if (request.level_max == 0 || request.level_min > top || request.races == 0 || request.classes == 0)
        return std::nullopt;
    auto const any = [](std::uint32_t mask) { return mask == 0xFFFFFFFF ? 0 : mask; };
    lm::WhoQuery out;
    out.level_min = static_cast<std::uint8_t>(request.level_min);
    out.level_max = request.level_max >= no_level_bound ? std::uint8_t{0} : static_cast<std::uint8_t>(request.level_max);
    out.name = link::sanitize_text(request.name, lm::max_chat_target);
    out.guild = link::sanitize_text(request.guild, lm::max_chat_target);
    out.races = any(request.races);
    out.classes = any(request.classes);
    out.zones = request.zones;
    for (auto const word : request.words)
    {
        auto& one = out.words.emplace_back(link::sanitize_text(word, lm::max_who_string));
        if (zones_with && !one.text.empty())
            one.zones = zones_with(one.text);
        if (one.zones.size() > lm::max_who_word_zones)
            one.zones.resize(lm::max_who_word_zones);
    }
    return out;
}

PeopleRequest whois(std::span<const std::uint8_t> body, bool game_master)
{
    auto const name = client::read_whois_request(body);
    if (!name)
        return {};
    if (!game_master)
        return notification("You do not have permission to do that.");
    if (name->empty())
        return notification("Whose account? Give a character's name.");
    lm::WhoQuery query;
    query.whois = true;
    query.name = link::sanitize_text(*name, lm::max_chat_target);
    return query;
}

PeopleRequest add(cm::expected<client::ContactAdd, std::string> const& read, lm::ContactVerb verb,
                  ContactSession& session)
{
    if (!read)
        return {};
    session.asked({verb, 0, 0, now()});
    lm::ContactCommand out;
    out.verb = verb;
    out.name = link::sanitize_text(read->name, lm::max_chat_target);
    out.note = link::sanitize_text(read->note, lm::max_contact_note);
    return out;
}

PeopleRequest change(std::span<const std::uint8_t> body, lm::ContactVerb verb, ContactSession& session)
{
    auto const read = client::read_contact_change(body, verb == lm::ContactVerb::set_note);
    if (!read || read->guid < link::limits::min_character || read->guid > link::limits::max_character)
        return {}; // no character's
    lm::ContactCommand out;
    out.verb = verb;
    out.guid = static_cast<std::uint32_t>(read->guid);
    session.asked({verb, out.guid, 0, now()});
    out.note = link::sanitize_text(read->note, lm::max_contact_note);
    return out;
}

std::vector<ChatPacket> render_list(lm::ContactEvent const& event, std::uint32_t lists)
{
    client::ContactList list;
    list.lists = lists;
    list.lines.reserve(event.contacts.size());
    for (auto const& contact : event.contacts)
        list.lines.push_back({contact.guid, contact.flags, contact.note, status_of(contact), contact.zone,
                              contact.level, contact.class_id});
    std::vector<ChatPacket> out;
    if (client::since(link::Expansion::tbc))
        out.push_back({Opcode::SMSG_CONTACT_LIST, client::write_contact_list(list)});
    else
    {
        if ((lists & client::contact_lists::friends) != 0)
            out.push_back({Opcode::SMSG_FRIEND_LIST, client::write_friend_list(list.lines)});
        if ((lists & client::contact_lists::ignored) != 0)
            out.push_back({Opcode::SMSG_IGNORE_LIST, client::write_ignore_list(list.lines)});
    }
    return out;
}

// A result the client shows with the name of the contact, which it finds by its GUID; without it (the social service names only
// the character), the relay's own line.
std::optional<ChatPacket> named(lm::ContactEvent const& event, FriendResult result, std::string_view text)
{
    if (!event.contacts.empty())
        return friend_status(about(result, event.contacts.front()));
    return system_line(event.name + std::string{text});
}

std::optional<ChatPacket> render_result(lm::ContactEvent const& event,
                                        std::optional<ContactSession::Request> const& request)
{
    using R = lm::ContactResult;
    using V = lm::ContactVerb;
    bool const ignoring = request && request->verb == V::add_ignore;
    auto const plain = [](FriendResult result) { return friend_status({result, 0, {}, 0, 0, 0, 0}); };
    auto const contact = event.contacts.empty() ? nullptr : &event.contacts.front();
    // A change made is about a contact, always: without it, nothing the client could apply.
    auto const made = [&](FriendResult result) {
        return contact != nullptr ? std::optional{friend_status(about(result, *contact))} : std::nullopt;
    };
    switch (event.result)
    {
    case R::friend_added:
        return made(contact != nullptr && contact->online ? FriendResult::added_online : FriendResult::added_offline);
    case R::friend_removed: return made(FriendResult::removed);
    case R::ignore_added: return made(FriendResult::ignore_added);
    case R::ignore_removed: return made(FriendResult::ignore_removed);
    case R::note_set: return std::nullopt; // the client kept it as typed
    // The official servers' answer to a name nobody has, GUID 0.
    case R::not_found: return plain(ignoring ? FriendResult::ignore_not_found : FriendResult::not_found);
    case R::self: return plain(ignoring ? FriendResult::ignore_self : FriendResult::self);
    case R::already_friend: return named(event, FriendResult::already, " is already your friend.");
    case R::already_ignored: return named(event, FriendResult::ignore_already, " is already being ignored.");
    // Not in the list any more, but still in its client's: removed there.
    case R::not_friend:
        if (request && request->verb == V::remove_friend)
            return friend_status({FriendResult::removed, request->guid, {}, 0, 0, 0, 0});
        return plain(FriendResult::not_found);
    case R::not_ignored:
        if (request)
            return friend_status({FriendResult::ignore_removed, request->guid, {}, 0, 0, 0, 0});
        return plain(FriendResult::ignore_not_found);
    case R::friends_full: return plain(FriendResult::list_full);
    case R::ignores_full: return plain(FriendResult::ignore_full);
    case R::wrong_faction: return plain(FriendResult::enemy);
    case R::ignoring_you: {
        // The client's own line names the sender by its GUID.
        if (contact == nullptr)
            return system_line(event.name + " is ignoring you.");
        client::ChatLine line;
        line.type = ChatType::CHAT_MSG_IGNORED;
        line.language = client::language_universal;
        line.sender = contact->guid;
        line.text = event.name;
        auto packet = client::write_chat_line(line);
        return packet ? std::optional{std::move(*packet)} : std::nullopt;
    }
    case R::unavailable:
        // A list's: not said, its client waits for nothing.
        return request && request->verb == V::list ? std::nullopt : std::optional{plain(FriendResult::error)};
    }
    return std::nullopt;
}

} // namespace

void ContactSession::asked(Request request)
{
    if (m_requests.size() >= max_contact_requests)
        m_requests.pop_front();
    m_requests.push_back(request);
}

std::optional<ContactSession::Request> ContactSession::answered(lm::ContactEvent const& event)
{
    using R = lm::ContactResult;
    using V = lm::ContactVerb;
    if (event.kind != lm::ContactEventKind::list && event.kind != lm::ContactEventKind::result)
        return std::nullopt;
    auto const fits = [&](Request const& request) {
        auto const verb = request.verb;
        if (event.kind == lm::ContactEventKind::list)
            return verb == V::list;
        switch (event.result)
        {
        case R::friend_added:
        case R::already_friend:
        case R::friends_full:
        case R::wrong_faction: return verb == V::add_friend;
        case R::friend_removed: return verb == V::remove_friend;
        case R::note_set: return verb == V::set_note;
        case R::not_friend: return verb == V::remove_friend || verb == V::set_note;
        case R::ignore_added:
        case R::already_ignored:
        case R::ignores_full: return verb == V::add_ignore;
        case R::ignore_removed:
        case R::not_ignored: return verb == V::remove_ignore;
        case R::not_found:
        case R::self: return verb == V::add_friend || verb == V::add_ignore;
        case R::unavailable: return true;
        case R::ignoring_you: return false; // a whisper's
        }
        return false;
    };
    auto const it = std::ranges::find_if(m_requests, fits);
    if (it == m_requests.end())
        return std::nullopt;
    auto const request = *it;
    m_requests.erase(it);
    return request;
}

void ContactSession::unavailable(Time now)
{
    std::erase_if(m_requests, [&](Request const& request) { return request.at + presence_wait <= now; });
}

void ContactSession::list_asked(Time now)
{
    asked({lm::ContactVerb::list, 0, client::contact_lists::all, now});
    m_list_asked = now;
    m_delay = std::clamp(m_delay * 2, first_ask_again, most_ask_again);
}

bool PeopleLimits::take(Opcode opcode, Clock::time_point now, Clock::duration who_every) noexcept
{
    using namespace std::chrono_literals;
    switch (opcode)
    {
    case Opcode::CMSG_WHO: return m_who.take(now, who_every);
    case Opcode::CMSG_WHOIS: return m_whois.take(now, whois_every);
    case Opcode::CMSG_SET_CONTACT_NOTES: return m_notes.take(now, 1s);
    default: return m_changes.take(now, 1s);
    }
}

std::vector<Opcode> people_opcodes()
{
    std::vector<Opcode> out{Opcode::CMSG_WHO,        Opcode::CMSG_WHOIS,      Opcode::CMSG_ADD_FRIEND,
                            Opcode::CMSG_DEL_FRIEND, Opcode::CMSG_ADD_IGNORE, Opcode::CMSG_DEL_IGNORE};
    if (client::since(link::Expansion::tbc))
    {
        out.push_back(Opcode::CMSG_CONTACT_LIST);
        out.push_back(Opcode::CMSG_SET_CONTACT_NOTES);
    }
    else
        out.push_back(Opcode::CMSG_FRIEND_LIST);
    return out;
}

PeopleRequest people_request(Opcode opcode, std::span<const std::uint8_t> body, ContactSession& session,
                             bool game_master, ZonesWith const& zones_with)
{
    switch (opcode)
    {
    case Opcode::CMSG_WHO: {
        auto const request = client::read_who_request(body);
        if (!request)
            return {};
        if (auto query = who_query(*request, zones_with))
            return std::move(*query);
        return ChatPacket{Opcode::SMSG_WHO, client::write_who({})};
    }
    case Opcode::CMSG_WHOIS: return whois(body, game_master);
    case Opcode::CMSG_CONTACT_LIST:
    case Opcode::CMSG_FRIEND_LIST: {
        auto const lists = client::read_contact_list_request(body);
        if (!lists)
            return {};
        session.asked({lm::ContactVerb::list, 0, *lists & client::contact_lists::all, now()});
        return lm::ContactCommand{}; // its verb: list
    }
    case Opcode::CMSG_ADD_FRIEND: return add(client::read_add_friend(body), lm::ContactVerb::add_friend, session);
    case Opcode::CMSG_ADD_IGNORE: return add(client::read_add_ignore(body), lm::ContactVerb::add_ignore, session);
    case Opcode::CMSG_DEL_FRIEND: return change(body, lm::ContactVerb::remove_friend, session);
    case Opcode::CMSG_DEL_IGNORE: return change(body, lm::ContactVerb::remove_ignore, session);
    case Opcode::CMSG_SET_CONTACT_NOTES: return change(body, lm::ContactVerb::set_note, session);
    default: return {};
    }
}

std::optional<ChatPacket> unanswered(lm::WhoQuery const& query)
{
    if (query.whois)
        return notification("The realm's social service cannot be reached: try again later.");
    return ChatPacket{Opcode::SMSG_WHO, client::write_who({})};
}

std::optional<ChatPacket> unanswered(lm::ContactCommand const& command)
{
    if (command.verb == lm::ContactVerb::list)
        return std::nullopt;
    return friend_status({FriendResult::error, 0, {}, 0, 0, 0, 0});
}

ChatPacket render(lm::WhoResult const& result)
{
    client::WhoList list;
    list.matched = result.total;
    list.lines.reserve(result.rows.size());
    for (auto const& row : result.rows)
        list.lines.push_back({row.name, row.guild, row.level, row.class_id, row.race, row.gender, row.zone});
    return {Opcode::SMSG_WHO, client::write_who(list)};
}

ChatPacket render(lm::WhoisResult const& result)
{
    if (!result.found)
        return notification("No player named '" + result.name + "' is in the world.");
    auto const& p = result.player;
    return {Opcode::SMSG_WHOIS,
            client::write_whois(p.name + ": account " + std::to_string(result.account) + " (level " +
                                std::to_string(result.security) + "), character " + std::to_string(p.guid) +
                                ", level " + std::to_string(p.level) + ", map " + std::to_string(result.map) +
                                ", zone " + std::to_string(p.zone))};
}

std::optional<ChatPacket> render(lm::AnnounceEvent const& event)
{
    if (event.text_id != 0 || event.text.empty())
        return std::nullopt;
    switch (event.kind)
    {
    case lm::AnnounceKind::system: return system_line(event.text);
    case lm::AnnounceKind::gm:
        return system_line(event.from.empty() ? event.text : "[" + event.from + "]: " + event.text);
    case lm::AnnounceKind::server: return ChatPacket{Opcode::SMSG_SERVER_MESSAGE, client::write_server_text(event.text)};
    case lm::AnnounceKind::zone_under_attack:
    case lm::AnnounceKind::local_defense:
    case lm::AnnounceKind::ticket: return std::nullopt;
    }
    return std::nullopt;
}

std::vector<ChatPacket> render(lm::ContactEvent const& event, ContactSession& session)
{
    std::vector<ChatPacket> out;
    switch (event.kind)
    {
    case lm::ContactEventKind::list: {
        // The first of its entry, and one nobody asked for (a contact deleted or renamed): every list, the official
        // servers' 7. Then what its client asks (they answer its friends alone).
        auto const request = session.answered(event);
        auto const lists = request && session.listed() && request->lists != 0 ? request->lists
                                                                              : client::contact_lists::all;
        session.list_given();
        return render_list(event, lists);
    }
    case lm::ContactEventKind::status:
        for (auto const& contact : event.contacts)
            out.push_back(friend_status(about(contact.online ? FriendResult::online : FriendResult::offline, contact)));
        return out;
    case lm::ContactEventKind::moved:
    case lm::ContactEventKind::away:
        if (client::since(link::Expansion::wotlk)) // the others would say that something went wrong
            for (auto const& contact : event.contacts)
                out.push_back(friend_status(about(event.kind == lm::ContactEventKind::moved ? FriendResult::moved : FriendResult::away, contact)));
        return out;
    case lm::ContactEventKind::result:
        if (auto packet = render_result(event, session.answered(event)))
            out.push_back(std::move(*packet));
        return out;
    }
    return out;
}

} // namespace cm::relay
