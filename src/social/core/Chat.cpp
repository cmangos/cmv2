// SPDX-License-Identifier: MIT
#include "social/core/Chat.h"

#include "social/core/Names.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;

namespace
{

template <class M>
M const& as(auto const& message)
{
    return std::get<M>(message);
}

std::uint32_t character_of(auto const& message)
{
    return std::visit([](auto const& m) { return m.character; }, message);
}

std::uint64_t session_of(auto const& message)
{
    return std::visit([](auto const& m) { return m.session; }, message);
}

std::uint32_t account_of(auto const& message)
{
    return std::visit([](auto const& m) { return m.account; }, message);
}

msg::Speaker speaker(Player const& player, bool tags)
{
    msg::Speaker out;
    out.guid = player.guid;
    out.name = player.facts.name;
    if (tags)
    {
        out.gm = player.facts.gm_badge;
        out.afk = player.facts.afk;
        out.dnd = player.facts.dnd;
    }
    return out;
}

bool speaks(msg::GameFacts const& facts, std::uint32_t language)
{
    if (language == 0) // universal: everyone
        return true;
    if (facts.language_forced && facts.forced_language == language)
        return true;
    return std::ranges::find(facts.languages, language) != facts.languages.end();
}

} // namespace

Chat::Chat(Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, People& people, Channels& channels,
    ChatLimits limits)
    : m_distributor(distributor), m_accounts(accounts), m_presence(presence), m_rules(rules), m_people(people), m_channels(channels), m_limits(limits)
{
}

void Chat::on_chat(ProcessId relay, msg::ChatSend message, Clock::time_point now)
{
    ++m_counters.received;
    take(relay, Message{std::move(message)}, now);
}

void Chat::on_addon(ProcessId relay, msg::AddonSend message, Clock::time_point now)
{
    ++m_counters.addons_received;
    take(relay, Message{std::move(message)}, now);
}

void Chat::on_channel(ProcessId relay, msg::ChannelCommand message, Clock::time_point now)
{
    ++m_counters.channel_commands;
    take(relay, Message{std::move(message)}, now);
}

void Chat::on_contact(ProcessId relay, msg::ContactCommand message, Clock::time_point now)
{
    ++m_counters.people_commands;
    take(relay, Message{std::move(message)}, now);
}

void Chat::on_who(ProcessId relay, msg::WhoQuery message, Clock::time_point now)
{
    ++m_counters.people_commands;
    take(relay, Message{std::move(message)}, now);
}

Player const* Chat::origin(ProcessId relay, Message const& message) const
{
    auto const* player = m_presence.find(character_of(message));
    if (player == nullptr || player->route.relay != relay || player->route.session != session_of(message) ||
        player->account != account_of(message))
        return nullptr;
    return player;
}

void Chat::take(ProcessId relay, Message message, Clock::time_point now)
{
    auto const guid = character_of(message);
    // Behind messages of the same session that wait: wait too (the order per sender is kept).
    if (auto const it = m_waiting.find(guid); it != m_waiting.end())
    {
        auto const same = std::ranges::any_of(it->second, [&](Waiting const& waiting) {
            return waiting.relay == relay && session_of(waiting.message) == session_of(message);
        });
        if (same)
        {
            if (m_waiting_count >= m_limits.wait_messages)
            {
                ++m_counters.wait_overflow;
                return unavailable(relay, message);
            }
            ++m_counters.waited;
            ++m_waiting_count;
            auto const until = now + wait_of(message);
            it->second.push_back(Waiting{relay, std::move(message), until});
            return;
        }
    }
    if (auto const* sender = origin(relay, message); sender != nullptr && ready(*sender, message))
        return handle(*sender, message, now);
    if (m_waiting_count >= m_limits.wait_messages)
    {
        ++m_counters.wait_overflow;
        return unavailable(relay, message);
    }
    ++m_counters.waited;
    ++m_waiting_count;
    auto const until = now + wait_of(message);
    m_waiting[guid].push_back(Waiting{relay, std::move(message), until});
}

void Chat::entered(std::span<const Guid> guids, Clock::time_point now)
{
    for (auto const guid : guids)
    {
        auto const it = m_waiting.find(guid);
        if (it == m_waiting.end())
            continue;
        auto& queue = it->second;
        // In order; a message whose origin is still wrong (another session), or whose sender's mirrors are not in
        // yet, keeps waiting, and so do the messages of its session behind it.
        std::deque<Waiting> still;
        std::vector<std::pair<ProcessId, SessionId>> held;
        while (!queue.empty())
        {
            auto waiting = std::move(queue.front());
            queue.pop_front();
            auto const session = std::pair{waiting.relay, session_of(waiting.message)};
            auto const behind = std::ranges::find(held, session) != held.end();
            Player const* sender = behind ? nullptr : origin(waiting.relay, waiting.message);
            if (sender != nullptr && !ready(*sender, waiting.message))
                sender = nullptr;
            if (sender == nullptr)
            {
                if (!behind)
                    held.push_back(session);
                still.push_back(std::move(waiting));
                continue;
            }
            --m_waiting_count;
            ++m_counters.wait_resolved;
            handle(*sender, waiting.message, now);
        }
        if (still.empty())
            m_waiting.erase(guid);
        else
            m_waiting[guid] = std::move(still);
    }
}

void Chat::tick(Clock::time_point now)
{
    if (m_waiting_count == 0)
        return;
    std::vector<Waiting> expired;
    for (auto it = m_waiting.begin(); it != m_waiting.end();)
    {
        auto& queue = it->second;
        std::erase_if(queue, [&](Waiting& waiting) {
            if (waiting.until > now)
                return false;
            expired.push_back(std::move(waiting));
            return true;
        });
        it = queue.empty() ? m_waiting.erase(it) : std::next(it);
    }
    for (auto const& waiting : expired)
    {
        --m_waiting_count;
        ++m_counters.wait_expired;
        unavailable(waiting.relay, waiting.message);
    }
}

void Chat::relay_gone(ProcessId relay)
{
    for (auto it = m_waiting.begin(); it != m_waiting.end();)
    {
        auto const before = it->second.size();
        std::erase_if(it->second, [relay](Waiting const& waiting) { return waiting.relay == relay; });
        auto const dropped = before - it->second.size();
        m_waiting_count -= dropped;
        m_counters.wait_dropped += dropped;
        it = it->second.empty() ? m_waiting.erase(it) : std::next(it);
    }
}

std::chrono::milliseconds Chat::wait_of(Message const& message) const
{
    auto const* const command = std::get_if<msg::ChannelCommand>(&message);
    return command != nullptr && command->verb == msg::ChannelVerb::resume ? m_limits.resume : m_limits.wait;
}

bool Chat::ready(Player const& sender, Message const& message) const
{
    return !std::holds_alternative<msg::ContactCommand>(message) || m_people.contacts_ready(sender.guid);
}

void Chat::handle(Player const& sender, Message const& message, Clock::time_point now)
{
    if (auto const* chat = std::get_if<msg::ChatSend>(&message))
    {
        if (chat->type == msg::ChatType::whisper)
            return whisper(sender, *chat, now);
        if (chat->type == msg::ChatType::channel)
            return channel(sender, *chat, now);
    }
    else if (auto const* command = std::get_if<msg::ChannelCommand>(&message))
        return m_channels.command(sender, *command, now);
    else if (auto const* contact = std::get_if<msg::ContactCommand>(&message))
        return m_people.contact(sender, *contact);
    else if (auto const* query = std::get_if<msg::WhoQuery>(&message))
        return m_people.who(sender, *query);
    else if (auto const& addon = as<msg::AddonSend>(message); addon.type == msg::ChatType::whisper)
        return addon_whisper(sender, addon);
    else
        return; // an add-on hears nothing back
    ++m_counters.unsupported;
    notice(sender.route, msg::SystemKind::chat_unavailable);
}

Player const* Chat::receiver(Player const& sender, std::string const& target)
{
    auto const* receiver = m_presence.find_name(target);
    auto const sender_security = m_accounts.get(sender.account).security;
    if (receiver != nullptr)
    {
        auto const receiver_security = m_accounts.get(receiver->account).security;
        // A game master who refuses whispers is not there for players.
        if (sender_security == 0 && receiver_security > 0 && !receiver->facts.accepts_whispers)
            receiver = nullptr;
        else if (sender_security == 0 && receiver_security == 0 && !m_rules.share(Together::whisper) &&
                 sender.facts.faction != receiver->facts.faction)
        {
            ++m_counters.wrong_faction;
            notice(sender.route, msg::SystemKind::wrong_faction);
            return nullptr;
        }
    }
    if (receiver == nullptr)
    {
        ++m_counters.not_found;
        notice(sender.route, msg::SystemKind::player_not_found,
               link::sanitize_text(normalise_name(target), msg::max_chat_target));
    }
    return receiver;
}

bool Chat::may_speak(Player const& sender, std::uint32_t language, Clock::time_point now)
{
    auto const account = m_accounts.get(sender.account);
    if (account.muted_until > now)
    {
        ++m_counters.muted;
        auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(account.muted_until - now).count();
        notice(sender.route, msg::SystemKind::muted, {}, static_cast<std::uint32_t>(std::min<std::int64_t>(left, 0xFFFFFFFF)));
        return false;
    }
    if (!speaks(sender.facts, language))
    {
        ++m_counters.language;
        notice(sender.route, msg::SystemKind::language_not_known);
        return false;
    }
    return true;
}

void Chat::channel(Player const& sender, msg::ChatSend const& message, Clock::time_point now)
{
    if (!may_speak(sender, message.language, now))
        return;
    auto text = clip_characters(message.text, msg::chat_characters);
    if (text.empty())
    {
        ++m_counters.empty;
        return;
    }
    ++m_counters.channel_messages;
    m_channels.say(sender, message, std::move(text));
}

void Chat::whisper(Player const& sender, msg::ChatSend const& message, Clock::time_point now)
{
    if (!may_speak(sender, message.language, now))
        return;
    auto text = clip_characters(message.text, msg::chat_characters);
    if (text.empty())
    {
        ++m_counters.empty;
        return;
    }
    auto const* to = receiver(sender, message.target);
    if (to == nullptr)
        return;
    if (m_people.ignores(to->guid, sender))
    {
        ++m_counters.ignored;
        return m_people.whisper_ignored(sender, *to);
    }
    // Whispers are always in the universal language: every receiver reads them.
    m_distributor.deliver(Level::whisper, msg::ChatEvent{{}, msg::ChatEventType::whisper, 0, speaker(sender, true), text, {}},
                          to->route);
    ++m_counters.whispers;
    m_distributor.deliver(Level::whisper,
                          msg::ChatEvent{{}, msg::ChatEventType::whisper_inform, 0, speaker(*to, false), text, {}},
                          sender.route);
    ++m_counters.informs;
    if (to->facts.afk || to->facts.dnd)
    {
        m_distributor.deliver(Level::whisper,
                              msg::ChatEvent{{}, to->facts.afk ? msg::ChatEventType::afk : msg::ChatEventType::dnd, 0,
                                             speaker(*to, false), to->facts.away_message, {}},
                              sender.route);
        ++m_counters.away_replies;
    }
}

void Chat::addon_whisper(Player const& sender, msg::AddonSend const& message)
{
    auto const* to = receiver(sender, message.target);
    if (to == nullptr)
        return;
    if (m_people.ignores(to->guid, sender))
    {
        ++m_counters.ignored;
        return;
    }
    m_distributor.deliver(Level::addon,
                          msg::AddonEvent{{}, msg::ChatType::whisper, speaker(sender, false), message.prefix,
                                          clip_characters(message.text, msg::chat_characters)},
                          to->route);
    ++m_counters.addon_whispers;
}

void Chat::notice(msg::Route const& to, msg::SystemKind kind, std::string name, std::uint32_t remaining_ms)
{
    m_distributor.deliver(Level::system, msg::SystemEvent{{}, kind, std::move(name), remaining_ms}, to);
}

void Chat::unavailable(ProcessId relay, Message const& message)
{
    if (auto const* const command = std::get_if<msg::ChannelCommand>(&message); command != nullptr && command->verb == msg::ChannelVerb::resume)
        return; // its player asked for nothing
    notice(msg::Route{relay, session_of(message)}, msg::SystemKind::chat_unavailable);
}

} // namespace cm::social
