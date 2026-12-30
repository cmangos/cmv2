// SPDX-License-Identifier: MIT
#include "social/core/People.h"

#include "social/core/Names.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;
using msg::ContactResult;

namespace
{

bool contains(std::string const& haystack, std::string const& needle)
{
    return needle.empty() || haystack.find(needle) != std::string::npos;
}

msg::WhoRow row_of(Player const& player, std::string guild)
{
    msg::WhoRow out;
    out.guid = player.guid;
    out.name = player.facts.name;
    out.guild = std::move(guild);
    out.level = player.facts.level;
    out.class_id = player.facts.class_id;
    out.race = player.facts.race;
    out.gender = player.facts.gender;
    out.zone = player.facts.zone;
    return out;
}

bool in_instance(msg::MapType type)
{
    return type != msg::MapType::continent;
}

} // namespace

People::People(RealmId realm, Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules,
    PeopleLimits limits)
    : m_realm(realm), m_distributor(distributor), m_accounts(accounts), m_presence(presence), m_rules(rules), m_limits(limits),
      m_contacts(realm, limits.contacts)
{
}

// --- Contacts ------------------------------------------------------------------------------------------------------

bool People::contacts_ready(Guid guid) const
{
    if (!m_store || !m_contacts.link_up())
        return true; // nothing to wait for: answered `unavailable`
    auto const* list = m_contacts.list(guid);
    return list == nullptr || list->loaded;
}

bool People::ignores(Guid receiver, Player const& sender) const
{
    return m_accounts.get(sender.account).security == 0 && m_contacts.ignores(receiver, sender.guid);
}

void People::whisper_ignored(Player const& sender, Player const& receiver)
{
    ++m_counters.ignored;
    // Its GUID and its name, for the sender's client to name it; nothing else (it ignores the sender).
    msg::Contact who;
    who.guid = receiver.guid;
    who.name = receiver.facts.name;
    // As a whisper: behind its own line, whatever waits.
    result(sender, ContactResult::ignoring_you, receiver.facts.name, std::move(who), Level::whisper);
}

msg::Contact People::view(Player const& holder, msg::StoredContact const& row) const
{
    msg::Contact out;
    out.guid = row.guid;
    out.name = row.name;
    out.flags = row.flags;
    out.note = row.note;
    if ((row.flags & msg::contact_flag::friend_) == 0)
        return out;
    auto const* player = m_presence.find(row.guid);
    if (player == nullptr || !shown(holder, player->guid, seen(*player), Together::friends))
        return out;
    out.name = player->facts.name;
    out.online = true;
    out.afk = player->facts.afk;
    out.dnd = player->facts.dnd;
    out.zone = player->facts.zone;
    out.level = player->facts.level;
    out.class_id = player->facts.class_id;
    return out;
}

msg::StoredContact const* People::row_named(Contacts::List const& list, Guid guid, std::string const& name) const
{
    if (guid != 0)
    {
        auto const it = list.rows.find(guid);
        return it == list.rows.end() ? nullptr : &it->second;
    }
    auto const key = name_key(name);
    for (auto const& [id, row] : list.rows)
    {
        if (name_key(row.name) == key)
            return &row;
    }
    return nullptr;
}

void People::result(Player const& to, ContactResult outcome, std::string_view name, std::optional<msg::Contact> contact, Level level)
{
    msg::ContactEvent out;
    out.kind = msg::ContactEventKind::result;
    out.result = outcome;
    out.name = link::sanitize_text(name, msg::max_chat_target);
    if (contact)
        out.contacts.push_back(std::move(*contact));
    m_distributor.deliver(level, Event{std::move(out)}, to.route);
}

void People::send_list(Guid holder)
{
    auto const* player = m_presence.find(holder);
    auto const* list = m_contacts.list(holder);
    if (player == nullptr || list == nullptr)
        return;
    msg::ContactEvent out;
    out.kind = msg::ContactEventKind::list;
    out.contacts.reserve(list->rows.size());
    for (auto const& [guid, row] : list->rows)
        out.contacts.push_back(view(*player, row));
    m_distributor.deliver(Level::system, Event{std::move(out)}, player->route);
}

void People::contact(Player const& sender, msg::ContactCommand const& command)
{
    ++m_counters.contact_commands;
    auto const* list = m_contacts.list(sender.guid);
    auto const refuse = [&](ContactResult outcome, std::string const& name = {}, std::optional<msg::Contact> contact = {}) {
        ++m_counters.contact_refused;
        result(sender, outcome, name, std::move(contact));
    };
    if (list == nullptr || !list->loaded || !m_store || !m_contacts.link_up())
        return refuse(ContactResult::unavailable);
    if (command.verb == msg::ContactVerb::list)
        return send_list(sender.guid);

    auto const shown = normalise_name(command.name);
    msg::ContactWrite request;
    request.realm = m_realm;
    request.character = sender.guid;
    request.contact = command.guid;
    request.name = command.name;
    auto const* row = row_named(*list, command.guid, command.name);
    auto const is_friend = row != nullptr && (row->flags & msg::contact_flag::friend_) != 0;
    auto const is_ignored = row != nullptr && (row->flags & msg::contact_flag::ignored) != 0;
    // A player of the realm in the world, by name: its GUID (checks before any write).
    auto const* target = command.guid == 0 ? m_presence.find_name(command.name) : nullptr;
    if (row != nullptr)
        request.contact = row->guid;
    else if (target != nullptr)
        request.contact = target->guid;
    if (request.contact == sender.guid)
        return refuse(ContactResult::self, shown);

    switch (command.verb)
    {
    case msg::ContactVerb::add_friend:
    {
        if (command.guid == 0 && command.name.empty())
            return refuse(ContactResult::not_found, shown);
        if (is_friend)
            return refuse(ContactResult::already_friend, row->name, view(sender, *row));
        if (list->friends >= m_rules.contacts().friends)
            return refuse(ContactResult::friends_full);
        auto const players = m_accounts.get(sender.account).security == 0;
        request.same_faction = players && !m_rules.share(Together::friends);
        if (target != nullptr && request.same_faction && m_accounts.get(target->account).security == 0 &&
            target->facts.faction != sender.facts.faction)
            return refuse(ContactResult::wrong_faction, target->facts.name);
        request.verb = msg::ContactWriteVerb::set_friend;
        request.note = link::sanitize_text(command.note, msg::max_contact_note);
        return write(sender, request, ContactResult::friend_added);
    }
    case msg::ContactVerb::remove_friend:
        if (!is_friend)
            return refuse(ContactResult::not_friend, shown);
        request.verb = msg::ContactWriteVerb::clear_friend;
        return write(sender, request, ContactResult::friend_removed);
    case msg::ContactVerb::set_note:
        if (!is_friend)
            return refuse(ContactResult::not_friend, shown);
        request.verb = msg::ContactWriteVerb::set_note;
        request.note = link::sanitize_text(command.note, msg::max_contact_note);
        return write(sender, request, ContactResult::note_set);
    case msg::ContactVerb::add_ignore:
        if (command.guid == 0 && command.name.empty())
            return refuse(ContactResult::not_found, shown);
        if (is_ignored)
            return refuse(ContactResult::already_ignored, row->name, view(sender, *row));
        if (list->ignores >= m_rules.contacts().ignores)
            return refuse(ContactResult::ignores_full);
        request.verb = msg::ContactWriteVerb::set_ignore;
        return write(sender, request, ContactResult::ignore_added);
    case msg::ContactVerb::remove_ignore:
        if (!is_ignored)
            return refuse(ContactResult::not_ignored, shown);
        request.verb = msg::ContactWriteVerb::clear_ignore;
        return write(sender, request, ContactResult::ignore_removed);
    case msg::ContactVerb::list: break;
    }
}

void People::write(Player const& sender, msg::ContactWrite const& request, ContactResult success)
{
    auto const holder = sender.guid;
    auto const shown = normalise_name(request.name);
    auto done = [this, holder, success, shown](std::optional<msg::ContactWritten> written) {
            auto const* player = m_presence.find(holder);
        if (!written)
        {
            if (player != nullptr)
                result(*player, ContactResult::unavailable);
            return;
        }
        switch (written->status)
        {
        case msg::ContactWriteStatus::done:
        {
            m_contacts.written(holder, written->contact);
            if (player == nullptr)
                return;
            auto const* list = m_contacts.list(holder);
            if (list == nullptr)
                return;
            auto shown_row = view(*player, written->contact);
            if (written->contact.flags == 0)
                shown_row.flags = 0;
            return result(*player, success, written->contact.name, shown_row);
        }
        case msg::ContactWriteStatus::not_found:
            if (player != nullptr)
                result(*player, ContactResult::not_found, shown);
            return;
        case msg::ContactWriteStatus::self:
            if (player != nullptr)
                result(*player, ContactResult::self, shown);
            return;
        case msg::ContactWriteStatus::wrong_faction:
            if (player != nullptr)
                result(*player, ContactResult::wrong_faction, shown);
            return;
        case msg::ContactWriteStatus::unavailable:
            if (player != nullptr)
                result(*player, ContactResult::unavailable);
            return;
        }
    };
    ++m_counters.contact_writes;
    if (!m_store(request, std::move(done)))
    {
        --m_counters.contact_writes;
        ++m_counters.contact_refused;
        result(sender, ContactResult::unavailable);
    }
}

void People::entered(Guid guid, bool login)
{
    m_contacts.entered(guid);
    if (login)
        m_seen.erase(guid);
    if (auto const* const player = m_presence.find(guid); login && player != nullptr)
    {
        auto const now = seen(*player);
        m_seen[guid] = now;
        tell_friends(guid, msg::ContactEventKind::status, true, who_see(guid, now));
    }
    else
        changed(guid);
}

void People::changed(Guid guid)
{
    auto const* const player = m_presence.find(guid);
    if (player == nullptr)
        return;
    auto const now = seen(*player);
    auto const [at, is_new] = m_seen.try_emplace(guid, now);
    if (is_new) // it played already, before we did
        return;
    auto const before = std::exchange(at->second, now);
    if (before == now)
        return;
    auto const saw = who_see(guid, before);
    auto const see = who_see(guid, now);
    if (m_rules.tells_where_friends_are())
    {
        std::vector<Guid> still;
        std::ranges::set_intersection(see, saw, std::back_inserter(still));
        if (before.zone != now.zone)
            tell_friends(guid, msg::ContactEventKind::moved, true, still);
        if (before.afk != now.afk || before.dnd != now.dnd)
            tell_friends(guid, msg::ContactEventKind::away, true, still);
    }
    std::vector<Guid> come;
    std::ranges::set_difference(see, saw, std::back_inserter(come));
    std::vector<Guid> gone;
    std::ranges::set_difference(saw, see, std::back_inserter(gone));
    tell_friends(guid, msg::ContactEventKind::status, true, come);
    tell_friends(guid, msg::ContactEventKind::status, false, gone);
}

void People::offline(Guid guid)
{
    if (auto const last = m_seen.extract(guid); !last.empty())
        tell_friends(guid, msg::ContactEventKind::status, false, who_see(guid, last.mapped()));
    m_contacts.offline(guid);
}

void People::gone(msg::ContactGone const& gone)
{
    for (auto const holder : m_contacts.gone(gone))
        send_list(holder);
}

People::Seen People::seen(Player const& player)
{
    auto const& facts = player.facts;
    return {.account = player.account, .faction = facts.faction, .gm_visible = facts.gm_visible, .zone = facts.zone, .afk = facts.afk, .dnd = facts.dnd};
}

std::vector<Guid> People::who_see(Guid guid, Seen const& it) const
{
    auto out = m_contacts.friend_of(guid);
    std::erase_if(out, [&](Guid holder) {
        auto const* const player = m_presence.find(holder);
        return player == nullptr || !shown(*player, guid, it, Together::friends);
    });
    return out;
}

void People::tell_friends(Guid guid, msg::ContactEventKind what, bool online, std::vector<Guid> const& holders)
{
    if (holders.empty())
        return;
    msg::Contact about;
    about.guid = guid;
    about.flags = msg::contact_flag::friend_;
    if (auto const* player = m_presence.find(guid); online && player != nullptr)
    {
        about.name = player->facts.name;
        about.online = true;
        about.afk = player->facts.afk;
        about.dnd = player->facts.dnd;
        about.zone = player->facts.zone;
        about.level = player->facts.level;
        about.class_id = player->facts.class_id;
    }
    std::vector<msg::Route> to;
    for (auto const holder : holders)
    {
        auto const* list = m_contacts.list(holder);
        auto const* player = m_presence.find(holder);
        if (list == nullptr || player == nullptr)
            continue;
        if (about.name.empty())
            if (auto const row = list->rows.find(guid); row != list->rows.end())
                about.name = row->second.name;
        to.push_back(player->route);
    }
    if (to.empty())
        return;
    m_counters.statuses += to.size();
    msg::ContactEvent out;
    out.kind = what;
    out.contacts.push_back(std::move(about));
    m_distributor.deliver(Level::system, Event{std::move(out)}, to);
}

// --- /who and /whois -----------------------------------------------------------------------------------------------

bool People::shown(Player const& viewer, Guid guid, Seen const& it, Together what) const
{
    if (viewer.guid == guid)
        return true;
    auto const its = m_accounts.get(viewer.account).security;
    auto const security = m_accounts.get(it.account).security;
    if (its < security && (security > m_limits.who_gm_level || !it.gm_visible))
        return false;
    return its != 0 || security != 0 || m_rules.share(what) || viewer.facts.faction == it.faction;
}

void People::who(Player const& sender, msg::WhoQuery const& query)
{
    auto const security = m_accounts.get(sender.account).security;
    auto const guild_of = [&](Guid guid) { return m_guild_names ? m_guild_names(guid) : std::string{}; };
    if (query.whois)
    {
        msg::WhoisResult out;
        if (security < m_limits.whois_level)
        {
            ++m_counters.whois_refused;
            return; // as the original: a player's /whois gets nothing
        }
        ++m_counters.whois;
        auto const* target = m_presence.find_name(query.name);
        out.found = target != nullptr;
        out.name = link::sanitize_text(normalise_name(query.name), msg::max_chat_target);
        if (target != nullptr)
        {
            out.player = row_of(*target, link::sanitize_text(guild_of(target->guid), link::limits::name));
            out.account = target->account;
            out.map = target->facts.map;
            out.security = m_accounts.get(target->account).security;
        }
        m_distributor.deliver(Level::system, Event{std::move(out)}, sender.route);
        return;
    }
    ++m_counters.who;
    auto const name = name_key(query.name);
    auto const guild = name_key(query.guild);
    std::vector<std::pair<std::string, std::vector<std::uint32_t> const*>> words;
    for (auto const& word : query.words)
        if (!word.text.empty())
            words.emplace_back(name_key(word.text), &word.zones);
    std::vector<std::pair<std::string, msg::WhoRow>> matched;
    for (auto const guid : m_presence.guids())
    {
        auto const* player = m_presence.find(guid);
        if (player == nullptr || !shown(sender, guid, seen(*player), Together::who))
            continue;
        auto const& facts = player->facts;
        if ((query.level_min != 0 && facts.level < query.level_min) ||
            (query.level_max != 0 && facts.level > query.level_max))
            continue;
        if (query.races != 0 && (facts.race >= 32 || (query.races & (1U << facts.race)) == 0))
            continue;
        if (query.classes != 0 && (facts.class_id >= 32 || (query.classes & (1U << facts.class_id)) == 0))
            continue;
        if (!query.zones.empty() && std::ranges::find(query.zones, facts.zone) == query.zones.end())
            continue;
        if (!contains(player->key, name))
            continue;
        auto guild_name = guild_of(guid);
        auto const guild_key = name_key(guild_name);
        if (!contains(guild_key, guild))
            continue;
        auto const all = std::ranges::all_of(words, [&](auto const& word) {
            return contains(player->key, word.first) || contains(guild_key, word.first) || std::ranges::contains(*word.second, facts.zone);
        });
        if (!all)
            continue;
        matched.emplace_back(player->key, row_of(*player, link::sanitize_text(guild_name, link::limits::name)));
    }
    std::ranges::sort(matched, {}, &std::pair<std::string, msg::WhoRow>::first);
    msg::WhoResult out;
    out.total = static_cast<std::uint32_t>(matched.size());
    auto const rows = std::min({matched.size(), m_limits.who_rows, msg::max_who_rows});
    out.rows.reserve(rows);
    for (std::size_t i = 0; i < rows; ++i)
        out.rows.push_back(std::move(matched[i].second));
    m_distributor.deliver(Level::system, Event{std::move(out)}, sender.route);
}

// --- Announcements -------------------------------------------------------------------------------------------------

void People::announce(msg::Announce const& announce)
{
    std::vector<msg::Route> to;
    auto const take = [&](Player const& player) {
        switch (announce.scope)
        {
        case msg::AnnounceScope::realm: return true;
        case msg::AnnounceScope::faction:
            return player.facts.faction == announce.faction &&
                   !(announce.outside_instances && in_instance(player.facts.map_type));
        case msg::AnnounceScope::zone: return player.facts.zone == announce.zone;
        case msg::AnnounceScope::gm: return m_accounts.get(player.account).security >= announce.min_security;
        }
        return false;
    };
    auto const guids = announce.scope == msg::AnnounceScope::zone ? m_presence.in_zone(announce.zone)
                                                                  : m_presence.guids();
    for (auto const guid : guids)
    {
        if (auto const* player = m_presence.find(guid); player != nullptr && take(*player))
            to.push_back(player->route);
    }
    ++m_counters.announcements;
    if (to.empty())
        return;
    m_counters.announced += to.size();
    msg::AnnounceEvent out;
    out.kind = announce.kind;
    out.text_id = announce.text_id;
    out.arguments = announce.arguments;
    out.text = announce.text;
    out.from = announce.from;
    m_distributor.deliver(Level::system, Event{std::move(out)}, to);
}

// To the game masters, not to the moderators.
void People::ticket(msg::TicketAlert const& alert)
{
    auto const what = [&]() -> std::string_view {
        switch (alert.change)
        {
        case msg::TicketChange::created: return "is new";
        case msg::TicketChange::updated: return "has a new text";
        case msg::TicketChange::abandoned: return "is not wanted any more";
        case msg::TicketChange::taken: return "is looked at";
        case msg::TicketChange::answered: return "is answered";
        case msg::TicketChange::closed: return "is closed";
        }
        return {};
    }();
    msg::Announce out;
    out.scope = msg::AnnounceScope::gm;
    out.min_security = 2;
    out.kind = msg::AnnounceKind::system;
    out.text = "Ticket " + std::to_string(alert.ticket) + " of " + alert.author_name + " " + std::string{what} + ".";
    announce(out);
}

} // namespace cm::social
