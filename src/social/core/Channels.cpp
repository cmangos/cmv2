// SPDX-License-Identifier: MIT
#include "social/core/Channels.h"

#include "social/core/Names.h"

#include <algorithm>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;
using Kind = msg::ChannelEventKind;
using Verb = msg::ChannelVerb;

namespace
{

constexpr std::size_t max_channel_name = 31; // characters (the clients' own limit is in bytes: 127)

msg::ChannelEvent event(Kind kind, msg::ChannelRef channel)
{
    msg::ChannelEvent out;
    out.kind = kind;
    out.channel = std::move(channel);
    return out;
}

} // namespace

bool valid_channel_name(std::string_view name)
{
    if (name.empty() || (name.front() >= '0' && name.front() <= '9'))
        return false;
    std::size_t characters = 0;
    for (std::size_t i = 0; i < name.size();)
    {
        auto const c = static_cast<unsigned char>(name[i]);
        std::size_t length = 0;
        if (c < 0x80)
        {
            if (c <= 0x20 || c == 0x7F)
                return false; // space or control
            length = 1;
        }
        else if ((c & 0xE0) == 0xC0 && c >= 0xC2)
            length = 2;
        else if ((c & 0xF0) == 0xE0)
            length = 3;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4)
            length = 4;
        else
            return false;
        if (i + length > name.size())
            return false;
        for (std::size_t j = 1; j < length; ++j)
        {
            if ((static_cast<unsigned char>(name[i + j]) & 0xC0) != 0x80)
                return false;
        }
        if (length == 3)
        {
            auto const second = static_cast<unsigned char>(name[i + 1]);
            if ((c == 0xE0 && second < 0xA0) || (c == 0xED && second >= 0xA0))
                return false; // overlong, surrogate
        }
        if (length == 4)
        {
            auto const second = static_cast<unsigned char>(name[i + 1]);
            if ((c == 0xF0 && second < 0x90) || (c == 0xF4 && second >= 0x90))
                return false;
        }
        if (length == 2 && c == 0xC2 && static_cast<unsigned char>(name[i + 1]) <= 0xA0)
            return false; // C1 controls and the no-break space
        i += length;
        if (++characters > max_channel_name)
            return false;
    }
    return true;
}

Channels::Channels(Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, ChannelOptions options)
    : m_distributor(distributor), m_accounts(accounts), m_presence(presence), m_rules(rules), m_options(options)
{
}

Channels::~Channels() = default;

bool Channels::gm(Player const& player) const
{
    return m_options.gm_level > 0 && m_accounts.get(player.account).security >= m_options.gm_level;
}

bool Channels::hidden(Guid guid) const
{
    if (!m_options.silent_gm || m_options.gm_level == 0)
        return false;
    auto const it = m_account_of.find(guid);
    return it != m_account_of.end() && m_accounts.get(it->second).security >= m_options.gm_level;
}

std::uint8_t Channels::team_of(Player const& player) const
{
    if (m_rules.share(Together::channel))
        return 0;
    return player.facts.faction == link::Faction::alliance ? 1 : 2;
}

Channels::Place Channels::place(Player const& player, GameChannel const& channel, std::uint32_t zone) const
{
    Place out;
    out.key.team = team_of(player);
    out.key.number = channel.number;
    auto const* const its = data();
    bool const nowhere = zone == 0 && (channel.zone_dependent() || channel.city_only());
    if (nowhere || (channel.city_only() && !its->city_zone(zone) && zone != its->city_area()))
    {
        out.refusal = Kind::not_in_area;
        return out;
    }
    if (!channel.zone_dependent())
        return out;
    out.key.zone = channel.city_named() && its->capital(zone) && its->city_area() != 0 ? its->city_area() : zone;
    return out;
}

msg::ChannelRef Channels::ref(Channel const& channel)
{
    if (channel.custom())
        return msg::ChannelRef{0, 0, channel.name};
    return msg::ChannelRef{channel.key.number, channel.key.zone, {}};
}

std::uint8_t Channels::flags(Channel const& channel, Guid guid) const
{
    std::uint8_t out = 0;
    if (channel.owner == guid && guid != 0)
        out |= msg::channel_flag::owner | msg::channel_flag::moderator;
    if (channel.moderators.contains(guid))
        out |= msg::channel_flag::moderator;
    if (auto const it = channel.members.find(guid); it != channel.members.end() && it->second.muted)
        out |= msg::channel_flag::muted;
    return out;
}

Player const* Channels::online(Guid guid) const
{
    return m_presence.find(guid);
}

std::string Channels::name_of(Guid guid) const
{
    if (auto const* player = online(guid))
        return player->facts.name;
    auto const it = m_names.find(guid);
    return it == m_names.end() ? std::string{} : it->second;
}

msg::ChannelMember Channels::member_of(Channel const& channel, Guid guid) const
{
    return msg::ChannelMember{guid, name_of(guid), flags(channel, guid)};
}

std::vector<msg::Route> Channels::routes(Channel const& channel, Guid but) const
{
    std::vector<msg::Route> out;
    out.reserve(channel.members.size());
    for (auto const& [guid, member] : channel.members)
    {
        if (auto const* player = online(guid); player != nullptr && guid != but)
            out.push_back(player->route);
    }
    return out;
}

void Channels::tell(Player const& to, msg::ChannelEvent event)
{
    m_distributor.deliver(Level::channel, Event{std::move(event)}, to.route);
}

void Channels::refuse(Player const& to, msg::ChannelRef channel, Kind kind, std::string name)
{
    ++m_counters.refused;
    auto out = event(kind, std::move(channel));
    out.name = std::move(name);
    tell(to, std::move(out));
}

void Channels::broadcast(Channel const& channel, msg::ChannelEvent event, Guid but)
{
    auto const to = routes(channel, but);
    if (!to.empty())
        m_distributor.deliver(Level::channel, Event{std::move(event)}, to);
}

Channels::Channel& Channels::game_channel(Key const& key)
{
    auto& slot = m_channels[key];
    if (!slot)
    {
        slot = std::make_unique<Channel>();
        slot->key = key;
        slot->announcements = false; // the game's channels announce nobody (as the original server)
    }
    return *slot;
}

Channels::Channel* Channels::custom_channel(Key const& key)
{
    auto const it = m_channels.find(key);
    return it == m_channels.end() ? nullptr : it->second.get();
}

Channels::Channel* Channels::named(Player const& sender, msg::ChannelRef const& ref)
{
    auto const seats = m_players.find(sender.guid);
    if (seats == m_players.end())
        return nullptr;
    if (ref.game != 0)
    {
        auto const seat = seats->second.game.find(ref.game);
        return seat == seats->second.game.end() ? nullptr : seat->second.channel;
    }
    Key key{team_of(sender), 0, 0, name_key(ref.name)};
    auto* channel = custom_channel(key);
    return channel != nullptr && seats->second.custom.contains(channel) ? channel : nullptr;
}

// --- Membership -------------------------------------------------------------------------------------------------

void Channels::enter(Channel& channel, Player const& player, std::uint64_t order, bool tell_player)
{
    m_account_of[player.guid] = player.account;
    m_names[player.guid] = player.facts.name;
    if (channel.announcements && !hidden(player.guid))
    {
        // To those already there (the newcomer is told it joined, not that someone did).
        auto notice = event(Kind::joined, ref(channel));
        notice.player = msg::ChannelMember{player.guid, player.facts.name, 0};
        broadcast(channel, std::move(notice));
    }
    channel.members[player.guid] = Member{order, false};
    if (channel.custom() && channel.members.size() == 1 && !channel.owner_due)
        new_owner(channel, player.guid, false);
    if (tell_player)
    {
        auto joined = event(Kind::you_joined, ref(channel));
        joined.count = static_cast<std::uint32_t>(channel.members.size());
        joined.player = member_of(channel, player.guid);
        tell(player, std::move(joined));
    }
}

void Channels::exit(Channel& channel, Guid guid, bool notify_others)
{
    auto const it = channel.members.find(guid);
    if (it == channel.members.end())
        return;
    bool const hands_over = channel.custom() && channel.owner == guid && channel.members.size() > 1; // left empty, it goes (forget_if_empty)
    auto const announce = notify_others && channel.announcements && !hidden(guid);
    // Another has it while it is there still, and only then it leaves. Kicked, that is told already.
    if (hands_over && notify_others)
        new_owner(channel, successor(channel, guid), true, guid);
    msg::ChannelMember who = member_of(channel, guid);
    channel.members.erase(it);
    channel.moderators.erase(guid); // it comes back as anyone
    if (announce)
    {
        auto notice = event(Kind::left, ref(channel));
        notice.player = std::move(who);
        broadcast(channel, std::move(notice));
    }
    if (hands_over && !notify_others)
        new_owner(channel, successor(channel, guid), true, guid);
}

// Told as the official servers did: the new one is a moderator, the old one no more than that, the new one is the owner. Without an old
// one there, the last alone.
void Channels::new_owner(Channel& channel, Guid owner, bool announce, Guid leaving)
{
    auto const old = channel.owner;
    auto const step = [&](Guid guid, auto change) {
        auto const before = flags(channel, guid);
        change();
        if (!announce || flags(channel, guid) == before || (guid == leaving && hidden(guid)))
            return;
        auto out = event(Kind::mode_change, ref(channel));
        out.player = member_of(channel, guid);
        out.old_flags = before;
        broadcast(channel, std::move(out), leaving);
    };
    if (old != owner && channel.members.contains(old))
    {
        step(owner, [&] { channel.moderators.insert(owner); });
        step(old, [&] {
            channel.moderators.insert(old);
            channel.owner = 0;
        });
    }
    step(owner, [&] { channel.owner = owner; });
    channel.owner_due.reset();
    if (!announce)
        return;
    auto changed = event(Kind::owner_changed, ref(channel));
    changed.player = member_of(channel, owner);
    broadcast(channel, std::move(changed), leaving);
}

Guid Channels::successor(Channel const& channel, Guid leaving)
{
    Guid first = 0;
    for (auto const& [guid, member] : channel.members) // the smallest number first
    {
        if (guid == leaving)
            continue;
        if (channel.moderators.contains(guid))
            return guid;
        if (first == 0)
            first = guid;
    }
    return first;
}

Guid Channels::longest(Channel const& channel)
{
    return std::ranges::min_element(channel.members, {}, [](auto const& entry) { return entry.second.order; })->first;
}

void Channels::forget_if_empty(Channel* channel)
{
    if (channel == nullptr || !channel->members.empty())
        return;
    if (channel->custom())
        ++m_counters.removed;
    m_channels.erase(Key{channel->key}); // its own key would go with it
}

// --- Commands ---------------------------------------------------------------------------------------------------

void Channels::command(Player const& sender, msg::ChannelCommand const& command, Clock::time_point now)
{
    ++m_counters.commands;
    switch (command.verb)
    {
    case Verb::join: return join(sender, command);
    case Verb::leave: return leave(sender, command.channel);
    case Verb::resume: return resume(sender, command, now);
    default: return moderate(sender, command);
    }
}

void Channels::join(Player const& sender, msg::ChannelCommand const& command)
{
    if (command.channel.game != 0)
        return join_game(sender, command.channel);
    join_custom(sender, command.channel.name, command.argument);
}

void Channels::join_game(Player const& sender, msg::ChannelRef const& wanted)
{
    auto const number = wanted.game;
    msg::ChannelRef asked{number, 0, {}};
    auto const* const its = data();
    if (its == nullptr)
    {
        ++m_counters.no_data;
        return refuse(sender, asked, Kind::not_in_area);
    }
    auto const* game = its->channel(number);
    if (game == nullptr)
        return refuse(sender, asked, Kind::invalid_name);
    if (game->looking_for_group() && !gm(sender))
        return refuse(sender, asked, Kind::not_in_lfg); // nobody looks for a group yet: the queues come later
    auto& seats = m_players[sender.guid];
    bool const says_where = m_rules.expansion == link::Expansion::classic && wanted.zone != 0;
    auto const at = place(sender, *game, says_where ? wanted.zone : sender.facts.zone);
    auto seat = seats.game.find(number);
    if (seat == seats.game.end() && seats.game.size() + seats.custom.size() >= m_options.max_per_player)
        return refuse(sender, asked, Kind::throttled);
    if (at.refusal != Kind::you_joined)
    {
        // Not offered here (Trade outside the cities): the seat is kept, suspended, and the client told so; it is
        // put in the channel when the player reaches a city.
        if (seat == seats.game.end())
            seat = seats.game.emplace(number, Seat{nullptr, 0, ++m_order}).first;
        else if (seat->second.channel != nullptr)
        {
            auto* channel = seat->second.channel;
            exit(*channel, sender.guid, true);
            forget_if_empty(channel);
            seat->second.channel = nullptr;
        }
        ++m_counters.suspends;
        auto left = event(Kind::you_left, asked);
        left.suspended = true;
        return tell(sender, std::move(left));
    }
    if (seat != seats.game.end() && seat->second.channel != nullptr && seat->second.channel->key == at.key)
    {
        auto joined = event(Kind::you_joined, ref(*seat->second.channel));
        joined.count = static_cast<std::uint32_t>(seat->second.channel->members.size());
        return tell(sender, std::move(joined)); // already there: confirmed again
    }
    if (seat != seats.game.end() && seat->second.channel != nullptr)
    {
        auto* old = seat->second.channel;
        exit(*old, sender.guid, true);
        forget_if_empty(old);
    }
    auto& channel = game_channel(at.key);
    if (channel.bans.contains(sender.guid) && !gm(sender)) // a game master enters past an old ban, as in join_custom
    {
        auto const banned = ref(channel);
        forget_if_empty(&channel);
        if (seat != seats.game.end())
        {
            seats.game.erase(seat);
        }
        return refuse(sender, banned, Kind::banned);
    }
    Seat placed{&channel, at.key.zone, seat != seats.game.end() ? seat->second.order : ++m_order};
    seats.game[number] = placed;
    ++m_counters.joins;
    enter(channel, sender, placed.order, true);
}

void Channels::join_custom(Player const& sender, std::string const& name, std::string const& password)
{
    msg::ChannelRef asked{0, 0, name};
    auto const key_name = name_key(name);
    if (!valid_channel_name(name))
        return refuse(sender, asked, Kind::invalid_name);
    Key key{team_of(sender), 0, 0, key_name};
    auto* channel = custom_channel(key);
    auto const known = m_players.find(sender.guid);
    bool const member = channel != nullptr && known != m_players.end() && known->second.custom.contains(channel);
    // A member asks first (a channel named like a channel of the game, made before the game data came, keeps its
    // members); a newcomer may not take the name of a channel of the game.
    if (!member && m_data && m_data->reserved(key_name))
        return refuse(sender, asked, Kind::invalid_name);
    auto& seats = m_players[sender.guid];
    if (member)
    {
        // Told again that it is in: a client asks only for a place it does not hold, and "already a member" would leave that place
        // pending in it for ever.
        auto joined = event(Kind::you_joined, ref(*channel));
        joined.count = static_cast<std::uint32_t>(channel->members.size());
        joined.player = member_of(*channel, sender.guid);
        return tell(sender, std::move(joined));
    }
    if (seats.game.size() + seats.custom.size() >= m_options.max_per_player)
        return refuse(sender, asked, Kind::throttled);
    bool const moderator = gm(sender);
    if (channel != nullptr)
    {
        if (channel->bans.contains(sender.guid) && !moderator)
            return refuse(sender, ref(*channel), Kind::banned);
        if (!channel->password.empty() && !moderator && password != channel->password)
            return refuse(sender, ref(*channel), Kind::wrong_password);
    }
    else
    {
        auto made = std::make_unique<Channel>();
        made->key = key;
        made->name = name;
        made->password = password;
        channel = made.get();
        m_channels[key] = std::move(made);
        ++m_counters.created;
    }
    seats.custom.insert(channel);
    ++m_counters.joins;
    enter(*channel, sender, ++m_order, true);
}

void Channels::resume(Player const& sender, msg::ChannelCommand const& command, Clock::time_point now)
{
    auto const& name = command.channel.name;
    Key const key{team_of(sender), 0, 0, name_key(name)};
    auto& seats = m_players[sender.guid];
    auto* channel = custom_channel(key);
    if (channel != nullptr && seats.custom.contains(channel))
        return; // we were there all along
    if (!m_resuming || command.channel.game != 0 || !valid_channel_name(name) || seats.game.size() + seats.custom.size() >= m_options.max_per_player)
    {
        // Put out while the link was down: its client gives the place back.
        ++m_counters.refused;
        return tell(sender, event(Kind::you_left, command.channel));
    }
    if (channel == nullptr)
    {
        auto made = std::make_unique<Channel>();
        made->key = key;
        made->name = name;
        made->password = command.argument;
        made->owner_due = now + m_options.owner_wait;
        channel = made.get();
        m_channels[key] = std::move(made);
        ++m_counters.created;
    }
    // No password is asked of it: it was in. The one of who rules the channel is the last one.
    if ((command.rights & (msg::channel_flag::owner | msg::channel_flag::moderator)) != 0)
        channel->password = command.argument;
    seats.custom.insert(channel);
    m_account_of[sender.guid] = sender.account;
    m_names[sender.guid] = sender.facts.name;
    channel->members[sender.guid] = Member{++m_order, (command.rights & msg::channel_flag::muted) != 0};
    if ((command.rights & msg::channel_flag::owner) != 0 && channel->owner_due)
    {
        channel->owner = sender.guid;
        channel->owner_due.reset();
    }
    else if ((command.rights & msg::channel_flag::moderator) != 0)
        channel->moderators.insert(sender.guid);
    ++m_counters.resumed;
}

void Channels::leave(Player const& sender, msg::ChannelRef const& asked)
{
    auto const seats = m_players.find(sender.guid);
    if (seats == m_players.end())
        return refuse(sender, asked, Kind::not_member);
    if (asked.game != 0)
    {
        auto const seat = seats->second.game.find(asked.game);
        if (seat == seats->second.game.end())
            return refuse(sender, asked, Kind::not_member);
        auto* channel = seat->second.channel;
        auto left = event(Kind::you_left, channel != nullptr ? ref(*channel) : asked);
        seats->second.game.erase(seat);
        if (channel != nullptr)
        {
            exit(*channel, sender.guid, true);
            forget_if_empty(channel);
        }
        ++m_counters.leaves;
        return tell(sender, std::move(left));
    }
    auto* channel = named(sender, asked);
    if (channel == nullptr)
        return refuse(sender, asked, Kind::not_member);
    seats->second.custom.erase(channel);
    ++m_counters.leaves;
    tell(sender, event(Kind::you_left, ref(*channel)));
    exit(*channel, sender.guid, true);
    forget_if_empty(channel);
}

// --- Messages ---------------------------------------------------------------------------------------------------

void Channels::say(Player const& sender, msg::ChatSend const& message, std::string text)
{
    msg::ChannelRef asked{message.channel, 0, message.channel != 0 ? std::string{} : message.target};
    auto* channel = named(sender, asked);
    if (channel == nullptr)
        return refuse(sender, asked, Kind::not_member);
    auto const& member = channel->members.at(sender.guid);
    bool const moderator = gm(sender);
    // Muted, a game master is silent too: it may unmute itself.
    if (member.muted)
        return refuse(sender, ref(*channel), Kind::muted);
    if (channel->moderated && !moderator && (flags(*channel, sender.guid) & msg::channel_flag::moderator) == 0)
        return refuse(sender, ref(*channel), Kind::not_moderator);
    msg::ChatEvent out;
    out.type = msg::ChatEventType::channel;
    out.language = 0; // all of them understand, whatever its author speaks: as the official servers did
    out.sender.guid = sender.guid;
    out.sender.name = sender.facts.name;
    out.sender.gm = sender.facts.gm_badge;
    out.sender.afk = sender.facts.afk;
    out.sender.dnd = sender.facts.dnd;
    out.text = std::move(text);
    out.channel = ref(*channel);
    auto to = routes(*channel);
    if (m_ignores && m_accounts.get(sender.account).security == 0)
    {
        // The members that ignore the sender do not hear it (a game master's account is never ignored).
        std::vector<msg::Route> heard;
        heard.reserve(to.size());
        for (auto const& [guid, seat] : channel->members)
        {
            auto const* player = online(guid);
            if (player != nullptr && !m_ignores(guid, sender.guid))
                heard.push_back(player->route);
        }
        to = std::move(heard);
    }
    ++m_counters.messages;
    m_distributor.deliver(Level::channel, Event{std::move(out)}, to);
}

// --- Moderation -------------------------------------------------------------------------------------------------

void Channels::moderate(Player const& sender, msg::ChannelCommand const& command)
{
    auto* channel = named(sender, command.channel);
    if (channel == nullptr)
    {
        if (command.verb == Verb::member_count)
            return; // asked by the channels pane for a channel it is not in: nothing to say
        return refuse(sender, command.channel, Kind::not_member);
    }
    auto const at = ref(*channel);
    bool const master = gm(sender);
    auto const mine = flags(*channel, sender.guid);
    bool const moderator = master || (mine & msg::channel_flag::moderator) != 0;
    switch (command.verb)
    {
    case Verb::list:
    case Verb::roster:
    case Verb::member_count:
    {
        auto out = event(command.verb == Verb::member_count ? Kind::member_count : Kind::list, at);
        out.display = command.verb == Verb::roster;
        for (auto const& [guid, member] : channel->members)
        {
            if (guid != sender.guid && !master && hidden(guid))
                continue; // silent game masters are unseen by players
            ++out.count;
            if (command.verb != Verb::member_count)
                out.members.push_back(member_of(*channel, guid));
        }
        return tell(sender, std::move(out));
    }
    case Verb::owner:
    {
        auto out = event(Kind::channel_owner, at);
        out.name = channel->owner != 0 && !(hidden(channel->owner) && !master) ? name_of(channel->owner)
                                                                             : std::string{};
        return tell(sender, std::move(out));
    }
    case Verb::password:
    case Verb::announcements:
    case Verb::moderate:
    {
        if (!moderator)
            return refuse(sender, at, Kind::not_moderator);
        auto out = event(Kind::password_changed, at);
        out.player = member_of(*channel, sender.guid);
        if (command.verb == Verb::password)
            channel->password = command.argument;
        else if (command.verb == Verb::announcements)
        {
            channel->announcements = !channel->announcements;
            out.kind = channel->announcements ? Kind::announcements_on : Kind::announcements_off;
        }
        else
        {
            channel->moderated = !channel->moderated;
            out.kind = channel->moderated ? Kind::moderation_on : Kind::moderation_off;
        }
        return broadcast(*channel, std::move(out));
    }
    case Verb::set_owner:
    {
        if (!channel->custom() || (!master && channel->owner != sender.guid))
            return refuse(sender, at, Kind::not_owner);
        auto const* target = m_presence.find_name(command.target);
        if (target == nullptr || !channel->members.contains(target->guid))
            return refuse(sender, at, Kind::player_not_found, normalise_name(command.target));
        if (target->guid == channel->owner)
            return;
        return new_owner(*channel, target->guid, true);
    }
    case Verb::moderator:
    case Verb::unmoderator:
        if (!moderator)
            return refuse(sender, at, Kind::not_moderator);
        return set_flag(sender, *channel, command.target, msg::channel_flag::moderator, command.verb == Verb::moderator);
    case Verb::mute:
    case Verb::unmute:
        if (!moderator)
            return refuse(sender, at, Kind::not_moderator);
        return set_flag(sender, *channel, command.target, msg::channel_flag::muted, command.verb == Verb::mute);
    case Verb::kick:
    case Verb::ban:
        if (!moderator)
            return refuse(sender, at, Kind::not_moderator);
        return kick(sender, *channel, command.target, command.verb == Verb::ban);
    case Verb::unban:
    {
        if (!moderator)
            return refuse(sender, at, Kind::not_moderator);
        auto const key = name_key(command.target);
        auto const it = key.empty() ? channel->bans.end() : std::ranges::find_if(channel->bans, [&](auto const& entry) {
            return name_key(entry.second) == key;
        });
        if (it == channel->bans.end())
            return refuse(sender, at, Kind::player_not_banned, normalise_name(command.target));
        auto out = event(Kind::player_unbanned, at);
        out.player = msg::ChannelMember{it->first, it->second, 0};
        out.other = member_of(*channel, sender.guid);
        channel->bans.erase(it);
        return broadcast(*channel, std::move(out));
    }
    case Verb::invite:
    {
        auto const* target = m_presence.find_name(command.target);
        auto const name = normalise_name(command.target);
        // A game master who refuses whispers is not found by players (as for whispers).
        if (target == nullptr ||
            (!master && m_accounts.get(target->account).security > 0 && !target->facts.accepts_whispers))
            return refuse(sender, at, Kind::player_not_found, name);
        if (channel->members.contains(target->guid))
        {
            auto out = event(Kind::player_already_member, at);
            out.player = member_of(*channel, target->guid);
            ++m_counters.refused;
            return tell(sender, std::move(out));
        }
        if (channel->bans.contains(target->guid) && !gm(*target)) // a game master enters past an old ban
            return refuse(sender, at, Kind::player_invite_banned, name);
        if (channel->key.team != 0 && team_of(*target) != channel->key.team)
            return refuse(sender, at, Kind::invite_wrong_faction);
        // Who ignores it sees nothing, and it is not told. The clients since 2.4.3 hide it by themselves, 1.12.1's does not.
        if (!m_ignores || m_accounts.get(sender.account).security > 0 || !m_ignores(target->guid, sender.guid))
        {
            auto invite = event(Kind::invite, at);
            invite.player = msg::ChannelMember{sender.guid, sender.facts.name, 0};
            tell(*target, std::move(invite));
        }
        auto out = event(Kind::player_invited, at);
        out.name = target->facts.name;
        return tell(sender, std::move(out));
    }
    case Verb::join:
    case Verb::leave:
    case Verb::resume: return;
    }
}

void Channels::set_flag(Player const& sender, Channel& channel, std::string const& target, std::uint8_t flag, bool set)
{
    auto const at = ref(channel);
    auto const* victim = m_presence.find_name(target);
    if (victim == nullptr || !channel.members.contains(victim->guid))
        return refuse(sender, at, Kind::player_not_found, normalise_name(target));
    if (flag == msg::channel_flag::moderator && sender.guid == channel.owner && victim->guid == channel.owner)
        return; // the owner is a moderator, always
    if (victim->guid == channel.owner && channel.owner != sender.guid)
        return refuse(sender, at, Kind::not_owner);
    auto const before = flags(channel, victim->guid);
    if (flag == msg::channel_flag::moderator)
    {
        if (set)
            channel.moderators.insert(victim->guid);
        else
            channel.moderators.erase(victim->guid);
    }
    else
        channel.members.at(victim->guid).muted = set;
    auto const after = flags(channel, victim->guid);
    if (after == before)
        return;
    auto out = event(Kind::mode_change, at);
    out.player = member_of(channel, victim->guid);
    out.old_flags = before;
    broadcast(channel, std::move(out));
}

void Channels::kick(Player const& sender, Channel& channel, std::string const& target, bool ban)
{
    auto const at = ref(channel);
    auto const* victim = m_presence.find_name(target);
    if (victim == nullptr || !channel.members.contains(victim->guid))
        return refuse(sender, at, Kind::player_not_found, normalise_name(target));
    // Nobody bans a game master: its author is told that it has not the right. A kick is allowed.
    if (ban && gm(*victim))
        return refuse(sender, at, Kind::not_moderator);
    if (victim->guid == channel.owner && sender.guid != channel.owner && !gm(sender))
        return refuse(sender, at, Kind::not_owner);
    auto out = event(Kind::player_kicked, at);
    out.player = member_of(channel, victim->guid);
    out.other = member_of(channel, sender.guid);
    if (ban && !channel.bans.contains(victim->guid))
    {
        channel.bans[victim->guid] = victim->facts.name;
        out.kind = Kind::player_banned;
    }
    broadcast(channel, std::move(out)); // the victim among them
    // The victim's slot is freed: it is told it left (the original server left the slot behind).
    tell(*victim, event(Kind::you_left, at));
    auto seats = m_players.find(victim->guid);
    if (seats != m_players.end())
    {
        if (channel.custom())
            seats->second.custom.erase(&channel);
        else
        {
            seats->second.game.erase(channel.key.number);
        }
    }
    auto* gone = &channel;
    exit(channel, victim->guid, false);
    forget_if_empty(gone);
}

// --- Presence ---------------------------------------------------------------------------------------------------

void Channels::set_data(GameData data)
{
    m_data = std::move(data);
    rules_changed();
}

void Channels::rules_changed()
{
    for (auto& [guid, seats] : m_players)
        if (auto const* const player = m_presence.find(guid))
            follow(*player, seats);
}

void Channels::present(Guid guid)
{
    auto const it = m_players.find(guid);
    auto const* const player = m_presence.find(guid);
    if (it == m_players.end() || player == nullptr)
        return;
    m_account_of[guid] = player->account;
    m_names[guid] = player->facts.name;
    follow(*player, it->second);
}

void Channels::follow(Player const& player, Seats& seats)
{
    if (!m_data || m_rules.expansion == link::Expansion::classic)
        return;
    for (auto& [number, seat] : seats.game)
    {
        auto const* game = m_data->channel(number);
        if (game == nullptr)
            continue;
        auto const at = place(player, *game, player.facts.zone);
        auto* current = seat.channel;
        if (at.refusal != Kind::you_joined)
        {
            if (current == nullptr)
                continue; // suspended already
            auto left = event(Kind::you_left, ref(*current));
            left.suspended = true;
            exit(*current, player.guid, true);
            forget_if_empty(current);
            seat.channel = nullptr;
            ++m_counters.suspends;
            tell(player, std::move(left));
            continue;
        }
        if (current != nullptr && current->key == at.key)
            continue;
        if (current != nullptr)
        {
            exit(*current, player.guid, true);
            forget_if_empty(current);
        }
        auto& channel = game_channel(at.key);
        if (channel.bans.contains(player.guid) && !gm(player))
        {
            forget_if_empty(&channel);
            seat.channel = nullptr;
            continue;
        }
        // you_joined, again: the client shows "changed channel" for a place it has, "joined" for one that waited.
        seat.channel = &channel;
        seat.zone = at.key.zone;
        ++m_counters.renames;
        enter(channel, player, seat.order, true);
    }
}

void Channels::offline(Guid guid)
{
    auto const it = m_players.find(guid);
    if (it == m_players.end())
        return;
    auto const seats = std::move(it->second);
    m_players.erase(it);
    auto const out = [&](Channel* channel) {
        exit(*channel, guid, true);
        forget_if_empty(channel);
    };
    for (auto const& [number, seat] : seats.game)
        if (seat.channel != nullptr)
            out(seat.channel);
    for (auto* channel : seats.custom)
        out(channel);
    m_account_of.erase(guid);
    m_names.erase(guid);
}

void Channels::tick(Clock::time_point now)
{
    for (auto const& [key, channel] : m_channels)
        if (auto const due = channel->owner_due; due && *due <= now)
            new_owner(*channel, longest(*channel), true);
}

std::vector<Guid> Channels::members(std::uint8_t team, std::uint32_t number, std::uint32_t zone,
                                    std::string const& name) const
{
    Key key{team, number, number == 0 ? 0 : zone, number == 0 ? name_key(name) : std::string{}};
    auto const it = m_channels.find(key);
    std::vector<Guid> out;
    if (it != m_channels.end())
    {
        for (auto const& [guid, member] : it->second->members)
            out.push_back(guid);
    }
    return out;
}

} // namespace cm::social
