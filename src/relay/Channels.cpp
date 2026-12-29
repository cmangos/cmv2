// SPDX-License-Identifier: MIT
#include "relay/Channels.h"

#include "game/client/Version.h"
#include <cm/link/Text.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
using client::ChannelNotice;
using client::Opcode;

namespace
{

bool same_name(std::string_view a, std::string_view b)
{
    return same_channel_name(a, b);
}

std::optional<ChannelNotice> notice_of(lm::ChannelEventKind kind) noexcept
{
    using K = lm::ChannelEventKind;
    switch (kind)
    {
    case K::joined: return ChannelNotice::joined;
    case K::left: return ChannelNotice::left;
    case K::you_joined: return ChannelNotice::you_joined;
    case K::you_left: return ChannelNotice::you_left;
    case K::wrong_password: return ChannelNotice::wrong_password;
    case K::not_member: return ChannelNotice::not_member;
    case K::not_moderator: return ChannelNotice::not_moderator;
    case K::password_changed: return ChannelNotice::password_changed;
    case K::owner_changed: return ChannelNotice::owner_changed;
    case K::player_not_found: return ChannelNotice::player_not_found;
    case K::not_owner: return ChannelNotice::not_owner;
    case K::channel_owner: return ChannelNotice::channel_owner;
    case K::mode_change: return ChannelNotice::mode_change;
    case K::announcements_on: return ChannelNotice::announcements_on;
    case K::announcements_off: return ChannelNotice::announcements_off;
    case K::moderation_on: return ChannelNotice::moderation_on;
    case K::moderation_off: return ChannelNotice::moderation_off;
    case K::muted: return ChannelNotice::muted;
    case K::player_kicked: return ChannelNotice::player_kicked;
    case K::banned: return ChannelNotice::banned;
    case K::player_banned: return ChannelNotice::player_banned;
    case K::player_unbanned: return ChannelNotice::player_unbanned;
    case K::player_not_banned: return ChannelNotice::player_not_banned;
    case K::player_already_member: return ChannelNotice::player_already_member;
    case K::invite: return ChannelNotice::invite;
    case K::invite_wrong_faction: return ChannelNotice::invite_wrong_faction;
    case K::wrong_faction: return ChannelNotice::wrong_faction;
    case K::invalid_name: return ChannelNotice::invalid_name;
    case K::not_moderated: return ChannelNotice::not_moderated;
    case K::player_invited: return ChannelNotice::player_invited;
    case K::player_invite_banned: return ChannelNotice::player_invite_banned;
    case K::throttled: return ChannelNotice::throttled;
    case K::not_in_area: return ChannelNotice::not_in_area;
    case K::not_in_lfg: return ChannelNotice::not_in_lfg;
    case K::list:
    case K::member_count: return std::nullopt;
    }
    return std::nullopt;
}

// The notices after which the client frees its slot of the channel: its join refused, or
// it left (not suspended).
bool frees_slot(lm::ChannelEvent const& event) noexcept
{
    using K = lm::ChannelEventKind;
    switch (event.kind)
    {
    case K::you_left: return !event.suspended;
    case K::wrong_password:
    case K::banned:
    case K::wrong_faction:
    case K::invalid_name:
    case K::not_in_area:
    case K::not_in_lfg: return true;
    default: return false;
    }
}

} // namespace

bool same_channel_name(std::string_view a, std::string_view b)
{
    return a == b || link::fold_case(a) == link::fold_case(b);
}

bool ChannelTable::joining(std::uint32_t game, std::string_view name, Time now, std::string_view password, ChannelSaid said)
{
    // What left makes room when there is none.
    if (m_entries.size() >= max_session_channels)
        std::erase_if(m_entries, [&](Entry const& e) { return e.state == State::left && e.game != game; });
    auto it = std::ranges::find_if(m_entries, [&](Entry const& e) {
        return holds(e, lm::ChannelRef{game, 0, std::string{name}});
    });
    if (it == m_entries.end())
    {
        if (m_entries.size() >= max_session_channels)
            return false;
        it = m_entries.insert(m_entries.end(), Entry{});
        it->game = game;
    }
    // Asked again (the client lost the slot: a relog, a map that fell; or it left it): under the new name. The leaves
    // still to be answered stay so: they are older than this join.
    it->name = name;
    it->state = State::waiting;
    it->asked = now;
    it->zone = 0;
    it->old_name.clear();
    it->asked_by_relay = false;
    it->said_zone = said.zone;
    it->language = said.language;
    it->password = password;
    it->next_password.clear();
    it->rights = 0;
    if (game != 0)
    {
        it->ask = true;
        m_asking = true;
        m_asked = m_requested = now;
        m_delay = first_ask_again;
    }
    return true;
}

void ChannelTable::new_password(lm::ChannelRef const& channel, std::string_view password)
{
    for (auto& e : m_entries)
        if (e.game == 0 && channel.game == 0 && holds(e, channel))
            e.next_password = password;
}

std::vector<ChannelTable::Entry> ChannelTable::own() const
{
    std::vector<Entry> out;
    std::ranges::copy_if(m_entries, std::back_inserter(out), [](Entry const& e) { return e.game == 0 && e.state == State::joined; });
    return out;
}

bool ChannelTable::pending(lm::ChannelRef const& channel) const
{
    auto const* held = find(channel);
    return held != nullptr && held->state == State::waiting;
}

std::vector<ChannelTable::Entry> ChannelTable::take_pending(Time before)
{
    std::vector<Entry> out;
    std::erase_if(m_entries, [&](Entry& e) {
        if (e.game != 0 || e.state != State::waiting || e.asked > before)
            return false;
        out.push_back(std::move(e));
        return true;
    });
    return out;
}

std::optional<std::string> ChannelTable::leave(std::uint32_t game, bool sent, Time now)
{
    auto* const slot = game_entry(game);
    if (slot == nullptr || slot->state == State::left)
        return std::nullopt;
    auto name = std::move(slot->name);
    slot->state = State::left;
    slot->ask = false;
    if (sent)
    {
        slot->leaves = slot->leaves_until < now ? 1 : static_cast<std::uint8_t>(std::min(slot->leaves + 1, 255));
        slot->leaves_until = now + join_answer_timeout;
        m_requested = now;
    }
    return name;
}

void ChannelTable::unavailable(Time now)
{
    for (auto& e : m_entries)
        if (e.leaves != 0 && e.leaves_until - join_answer_timeout + presence_wait <= now)
        {
            e.leaves = 0;
            if (e.state == State::left)
                e.ask = m_asking = true;
        }
}

void ChannelTable::new_link()
{
    m_asking = false;
    for (auto& e : m_entries)
        if (e.game != 0)
        {
            e.leaves = 0;
            e.asked = {}; // what was sent on the last link is lost
            e.ask = true;
            m_asking = true;
        }
    m_delay = std::chrono::seconds{0};
}

std::vector<std::uint32_t> ChannelTable::take_leaves(Time now)
{
    std::vector<std::uint32_t> out;
    for (auto& e : m_entries)
        if (e.state == State::left && std::exchange(e.ask, false))
        {
            e.leaves = 1;
            e.leaves_until = now + join_answer_timeout;
            m_requested = now;
            out.push_back(e.game);
        }
    return out;
}

std::vector<lm::ChannelRef> ChannelTable::take_asks(Time now)
{
    std::vector<lm::ChannelRef> out;
    m_asking = false;
    for (auto& e : m_entries)
        if (e.ask)
        {
            m_asking = true;
            if (e.state == State::left || now - e.asked < first_ask_again)
                continue;
            e.asked_by_relay = true;
            out.push_back({e.game, e.said_zone, {}});
        }
    if (!out.empty())
        m_requested = now;
    // The clock of what is asked again, a leave too (its `chat_unavailable` may come after this).
    m_asked = now;
    m_delay = std::clamp(m_delay * 2, first_ask_again, most_ask_again);
    return out;
}

lm::ChannelRef ChannelTable::channel(std::string_view name) const
{
    auto const of_game = [](Entry const& e) { return lm::ChannelRef{e.game, 0, {}}; };
    for (auto const& e : m_entries)
        if (e.state != State::left && same_name(e.name, name))
            return e.game != 0 ? of_game(e) : lm::ChannelRef{0, 0, e.name};
    for (auto const& e : m_entries)
        if (e.state != State::left && !e.old_name.empty() && same_name(e.old_name, name))
            return of_game(e);
    return lm::ChannelRef{0, 0, std::string{name}};
}

bool ChannelTable::holds(Entry const& entry, lm::ChannelRef const& channel) noexcept
{
    return channel.game != 0 ? entry.game == channel.game : entry.game == 0 && same_name(entry.name, channel.name);
}

ChannelTable::Entry const* ChannelTable::find(lm::ChannelRef const& channel) const
{
    auto const held = std::ranges::find_if(m_entries, [&](Entry const& e) {
        return e.state != State::left && holds(e, channel);
    });
    return held != m_entries.end() ? &*held : nullptr;
}

ChannelTable::Entry* ChannelTable::game_entry(std::uint32_t game)
{
    auto const it = std::ranges::find(m_entries, game, &Entry::game);
    return game != 0 && it != m_entries.end() ? &*it : nullptr;
}

std::optional<std::string_view> ChannelTable::name(lm::ChannelRef const& channel) const
{
    if (auto const* held = find(channel))
        return std::string_view{held->name};
    if (channel.game != 0)
        return std::nullopt;
    return std::string_view{channel.name};
}

std::optional<std::string> ChannelTable::apply(lm::ChannelEvent const& event, gamedata::GameChannels const* data,
                                               Time now)
{
    if (event.channel.game != 0)
        return apply_game(event, data, now);
    std::string shown{name(event.channel).value_or(event.channel.name)};
    if (auto const mine = std::ranges::find_if(m_entries, [&](Entry const& e) { return holds(e, event.channel); });
        mine != m_entries.end() && event.player.guid == m_self && m_self != 0)
    {
        if (event.kind == lm::ChannelEventKind::you_joined || event.kind == lm::ChannelEventKind::mode_change)
            mine->rights = event.player.flags;
        else if (event.kind == lm::ChannelEventKind::password_changed)
            mine->password = std::exchange(mine->next_password, {});
    }
    if (frees_slot(event))
        std::erase_if(m_entries, [&](Entry const& e) { return holds(e, event.channel); });
    else if (event.kind == lm::ChannelEventKind::you_joined)
    {
        auto const held = std::ranges::find_if(m_entries, [&](Entry const& e) { return holds(e, event.channel); });
        if (held != m_entries.end())
            held->state = State::joined;
        // Joined without a join of its own (kept for it by the social service): held under the social service's name.
        else if (m_entries.size() < max_session_channels)
        {
            m_entries.push_back({});
            m_entries.back().name = event.channel.name;
            m_entries.back().state = State::joined;
        }
    }
    return shown;
}

std::optional<std::string> ChannelTable::apply_game(lm::ChannelEvent const& event, gamedata::GameChannels const* data,
                                                    Time now)
{
    using K = lm::ChannelEventKind;
    auto* const slot = game_entry(event.channel.game);
    if (slot == nullptr)
        return std::nullopt; // no slot of its client's
    bool const left = event.kind == K::you_left && !event.suspended;
    // The answer to a leave its client was already told of.
    if (slot->leaves != 0 && now <= slot->leaves_until && (left || event.kind == K::not_member))
    {
        --slot->leaves;
        if (slot->leaves == 0 && slot->state == State::left)
            std::erase_if(m_entries, [&](Entry const& e) { return e.game == event.channel.game; });
        return std::nullopt;
    }
    if (slot->state == State::left)
    {
        // The answer to a leave, come late: not in it any more.
        if (left || event.kind == K::not_member)
            std::erase_if(m_entries, [&](Entry const& e) { return e.game == event.channel.game; });
        return std::nullopt;
    }

    switch (event.kind)
    {
    case K::you_joined: return placed(*slot, event.channel.zone, data);
    case K::you_left:
        if (event.suspended)
        {
            // Joined outside the cities: nothing is said, the client's place waits. Suspended already: nothing new.
            bool const was_joined = slot->state == State::joined;
            slot->state = State::suspended;
            slot->ask = false;
            return was_joined ? std::optional{slot->name} : std::nullopt;
        }
        break;
    case K::not_in_lfg:
        // Nothing is said: it waits, and is not asked again but on a new link.
        if (slot->state == State::waiting)
        {
            slot->ask = false;
            return std::nullopt;
        }
        break;
    case K::not_in_area:
    case K::throttled:
        // the social service cannot place the join for now: it is asked again; the slot stays as it is.
        if (slot->ask || slot->state == State::waiting)
            return std::nullopt;
        break;
    default: break;
    }
    auto shown = slot->name;
    if (frees_slot(event))
        std::erase_if(m_entries, [&](Entry const& e) { return e.game == event.channel.game; });
    return shown;
}

std::optional<std::string> ChannelTable::placed(Entry& slot, std::uint32_t zone, gamedata::GameChannels const* data)
{
    auto const before = std::exchange(slot.state, State::joined);
    auto const old_zone = std::exchange(slot.zone, zone);
    slot.ask = false;
    m_delay = first_ask_again;
    // The answer to its client's own join: under the name it gave. Where it was already: nothing new.
    if (before == State::waiting && !slot.asked_by_relay)
        return slot.name;
    if (before == State::joined && zone == old_zone)
        return std::nullopt;
    // Moved, back from a suspension, or placed long after its join: the name of where it is now (the one it holds, when
    // that is where it was).
    auto made = data != nullptr && zone != old_zone ? data->name(slot.game, zone, slot.language) : std::nullopt;
    bool const renamed = made && !same_name(*made, slot.name);
    if (renamed)
        slot.old_name = std::exchange(slot.name, std::move(*made));
    return renamed || before != State::joined ? std::optional{slot.name} : std::nullopt;
}

std::vector<ChannelOpcode> channel_opcodes()
{
    using V = lm::ChannelVerb;
    std::vector<ChannelOpcode> out{
        {Opcode::CMSG_CHANNEL_LIST, V::list, false},
        {Opcode::CMSG_CHANNEL_PASSWORD, V::password, true},
        {Opcode::CMSG_CHANNEL_SET_OWNER, V::set_owner, true},
        {Opcode::CMSG_CHANNEL_OWNER, V::owner, false},
        {Opcode::CMSG_CHANNEL_MODERATOR, V::moderator, true},
        {Opcode::CMSG_CHANNEL_UNMODERATOR, V::unmoderator, true},
        {Opcode::CMSG_CHANNEL_MUTE, V::mute, true},
        {Opcode::CMSG_CHANNEL_UNMUTE, V::unmute, true},
        {Opcode::CMSG_CHANNEL_INVITE, V::invite, true},
        {Opcode::CMSG_CHANNEL_KICK, V::kick, true},
        {Opcode::CMSG_CHANNEL_BAN, V::ban, true},
        {Opcode::CMSG_CHANNEL_UNBAN, V::unban, true},
        {Opcode::CMSG_CHANNEL_ANNOUNCEMENTS, V::announcements, false},
        {Opcode::CMSG_CHANNEL_MODERATE, V::moderate, false},
    };
    if (client::since(link::Expansion::tbc))
    {
        out.push_back({Opcode::CMSG_GET_CHANNEL_MEMBER_COUNT, V::member_count, false});
        out.push_back({Opcode::CMSG_CHANNEL_DISPLAY_LIST, V::roster, false});
    }
    return out;
}

std::string channel_text(std::string_view text)
{
    return link::sanitize_text(text, lm::max_chat_target);
}

std::string channel_password(std::string_view text)
{
    return link::sanitize_text(text, lm::max_channel_password);
}

std::uint8_t client_member_flags(std::uint8_t flags) noexcept
{
    std::uint8_t out = 0;
    if ((flags & lm::channel_flag::owner) != 0)
        out |= client::member_flags::owner;
    if ((flags & lm::channel_flag::moderator) != 0)
        out |= client::member_flags::moderator;
    if ((flags & lm::channel_flag::muted) == 0)
        out |= client::member_flags::voiced;
    return out;
}

std::uint8_t client_channel_flags(lm::ChannelRef const& channel, gamedata::GameChannels const* data)
{
    namespace from = gamedata::game_channel_flag;
    namespace to = client::channel_flags;
    if (channel.game == 0)
        return to::custom;
    auto const flags = (data != nullptr ? data->flags(channel.game) : std::nullopt).value_or(0);
    std::uint8_t out = to::general;
    if ((flags & from::trade) != 0)
        out |= to::trade;
    if ((flags & from::capitals) != 0)
        out |= to::city;
    out |= (flags & from::looking) != 0 ? to::lfg : to::not_lfg;
    return out;
}

std::optional<client::ChatPacket> render(lm::ChannelEvent const& event, std::string_view name,
                                         gamedata::GameChannels const* data)
{
    auto const flags = client_channel_flags(event.channel, data);
    if (event.kind == lm::ChannelEventKind::list)
    {
        client::ChannelList list;
        list.display = event.display;
        list.channel = name;
        list.flags = flags;
        list.members.reserve(event.members.size());
        for (auto const& member : event.members)
            list.members.push_back({member.guid, client_member_flags(member.flags)});
        return client::ChatPacket{Opcode::SMSG_CHANNEL_LIST, client::write_channel_list(list)};
    }
    if (event.kind == lm::ChannelEventKind::member_count)
    {
        if (!client::present(Opcode::SMSG_CHANNEL_MEMBER_COUNT))
            return std::nullopt;
        return client::ChatPacket{Opcode::SMSG_CHANNEL_MEMBER_COUNT,
                                  client::write_channel_member_count({std::string{name}, flags, event.count})};
    }
    auto const notice = notice_of(event.kind);
    if (!notice)
        return std::nullopt;
    client::ChannelNotify notify;
    notify.notice = *notice;
    notify.channel = name;
    notify.player = event.player.guid;
    notify.other = event.other.guid;
    notify.name = event.name;
    notify.flags = flags;
    notify.number = event.channel.game;
    notify.suspended = event.suspended;
    switch (event.kind)
    {
    case lm::ChannelEventKind::mode_change:
        notify.before = client_member_flags(event.old_flags);
        notify.after = client_member_flags(event.player.flags);
        break;
    case lm::ChannelEventKind::channel_owner:
        // Nobody (the client writes "Channel owner is %s.").
        if (notify.name.empty())
            notify.name = "Nobody";
        break;
    case lm::ChannelEventKind::player_invited:
    case lm::ChannelEventKind::player_not_found:
    case lm::ChannelEventKind::player_not_banned:
    case lm::ChannelEventKind::player_invite_banned:
        // A name the client shows: the social service's, or the player's in the event.
        if (notify.name.empty())
            notify.name = event.player.name;
        break;
    default:
        break;
    }
    auto body = client::write_channel_notify(notify);
    if (!body)
        return std::nullopt;
    return client::ChatPacket{Opcode::SMSG_CHANNEL_NOTIFY, std::move(*body)};
}

cm::expected<std::optional<client::ChatPacket>, std::string> render_channel_line(lm::ChatEvent const& event,
                                                                                 std::string_view name)
{
    client::ChatLine line;
    line.type = client::ChatType::CHAT_MSG_CHANNEL;
    line.language = event.language;
    line.sender = event.sender.guid;
    line.channel = name;
    // As the official servers.
    line.target = event.sender.guid;
    line.text = event.text;
    std::uint8_t tag = 0;
    if (event.sender.gm)
        tag |= client::chat_tag::gm;
    if (event.sender.dnd)
        tag |= client::chat_tag::dnd;
    if (event.sender.afk)
        tag |= client::chat_tag::afk;
    line.tag = tag;
    // A game master's line comes with its name (SMSG_GM_MESSAGECHAT): the badge, and no name to ask.
    if (event.sender.gm)
        line.gm_name = event.sender.name;
    auto packet = client::write_chat_line(line);
    if (!packet)
        return cm::unexpected(packet.error());
    if (!client::present(packet->opcode))
        return cm::unexpected(std::string{"this version has no "} + std::string{client::to_string(packet->opcode)});
    return std::optional<client::ChatPacket>{std::move(*packet)};
}

} // namespace cm::relay
