// SPDX-License-Identifier: MIT
#include "relay/Chat.h"

#include "game/client/Languages.h"
#include "game/client/Version.h"
#include "game/client/packets/Guild.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
using client::ChatType;

ChatRoute chat_route(ChatType type) noexcept
{
    switch (type)
    {
    case ChatType::CHAT_MSG_WHISPER:
    case ChatType::CHAT_MSG_PARTY:
    case ChatType::CHAT_MSG_PARTY_LEADER:
    case ChatType::CHAT_MSG_RAID:
    case ChatType::CHAT_MSG_RAID_LEADER:
    case ChatType::CHAT_MSG_RAID_WARNING: // outside a battleground (none yet)
    case ChatType::CHAT_MSG_GUILD:
    case ChatType::CHAT_MSG_OFFICER:
        return ChatRoute::social;
    case ChatType::CHAT_MSG_CHANNEL:
        return ChatRoute::channel;
    case ChatType::CHAT_MSG_SAY:
    case ChatType::CHAT_MSG_YELL:
    case ChatType::CHAT_MSG_EMOTE:
    case ChatType::CHAT_MSG_AFK:
    case ChatType::CHAT_MSG_DND:
    case ChatType::CHAT_MSG_BATTLEGROUND:
    case ChatType::CHAT_MSG_BATTLEGROUND_LEADER:
        return ChatRoute::map;
    default:
        return ChatRoute::none;
    }
}

std::optional<lm::ChatType> social_type(ChatType type) noexcept
{
    switch (type)
    {
    case ChatType::CHAT_MSG_WHISPER: return lm::ChatType::whisper;
    case ChatType::CHAT_MSG_PARTY:
    case ChatType::CHAT_MSG_PARTY_LEADER: return lm::ChatType::party; // who leads is not the client's to say
    case ChatType::CHAT_MSG_RAID: return lm::ChatType::raid;
    case ChatType::CHAT_MSG_RAID_LEADER: return lm::ChatType::raid_leader;
    case ChatType::CHAT_MSG_RAID_WARNING: return lm::ChatType::raid_warning;
    case ChatType::CHAT_MSG_GUILD: return lm::ChatType::guild;
    case ChatType::CHAT_MSG_OFFICER: return lm::ChatType::officer;
    case ChatType::CHAT_MSG_CHANNEL: return lm::ChatType::channel;
    default: return std::nullopt;
    }
}

std::optional<ChatType> client_type(lm::ChatType type) noexcept
{
    switch (type)
    {
    case lm::ChatType::whisper: return ChatType::CHAT_MSG_WHISPER;
    case lm::ChatType::party: return ChatType::CHAT_MSG_PARTY;
    case lm::ChatType::raid: return ChatType::CHAT_MSG_RAID;
    case lm::ChatType::raid_leader: return ChatType::CHAT_MSG_RAID_LEADER;
    case lm::ChatType::raid_warning: return ChatType::CHAT_MSG_RAID_WARNING;
    case lm::ChatType::guild: return ChatType::CHAT_MSG_GUILD;
    case lm::ChatType::officer: return ChatType::CHAT_MSG_OFFICER;
    case lm::ChatType::channel: return ChatType::CHAT_MSG_CHANNEL;
    }
    return std::nullopt;
}

bool addon_type(ChatType type) noexcept
{
    return type == ChatType::CHAT_MSG_WHISPER || type == ChatType::CHAT_MSG_PARTY || type == ChatType::CHAT_MSG_RAID ||
           type == ChatType::CHAT_MSG_GUILD;
}

std::string chat_text(std::string_view text)
{
    // Mended first (each byte that starts no character becomes one), then cut: 255 characters fit the link's bound.
    auto const fit = link::sanitize_text(text, lm::max_chat_text);
    return std::string{client::cut_chat_text(fit)};
}

std::string chat_target(std::string_view target)
{
    return link::sanitize_text(target, lm::max_chat_target);
}

std::vector<std::uint8_t> addon_text(std::string_view text)
{
    auto const kept = text.substr(0, lm::max_addon_text);
    return {kept.begin(), kept.end()};
}

std::optional<std::chrono::seconds> FloodGuard::silent(Clock::time_point now) const noexcept
{
    if (now >= m_until)
        return std::nullopt;
    auto const left = std::chrono::ceil<std::chrono::seconds>(m_until - now);
    return std::max(left, std::chrono::seconds{1});
}

bool FloodGuard::count(Clock::time_point now, FloodRules const& rules)
{
    if (rules.count == 0)
        return false;
    while (!m_times.empty() && now - m_times.front() >= rules.window)
        m_times.pop_front();
    m_times.push_back(now);
    if (m_times.size() <= rules.count)
        return false;
    m_times.clear();
    m_until = now + rules.silence;
    return true;
}

ChatPacket too_much(std::chrono::seconds left)
{
    if (client::since(link::Expansion::tbc))
        return client::write_chat_refusal(client::ChatRestriction::throttled);
    return {client::Opcode::SMSG_NOTIFICATION, client::write_notification("You must wait " + std::to_string(left.count()) + " Second(s) before speaking again.")};
}

namespace
{

std::uint8_t tag_of(lm::Speaker const& speaker) noexcept
{
    std::uint8_t tag = 0;
    if (speaker.gm)
        tag |= client::chat_tag::gm;
    if (speaker.dnd)
        tag |= client::chat_tag::dnd;
    if (speaker.afk)
        tag |= client::chat_tag::afk;
    return tag;
}

cm::expected<std::optional<ChatPacket>, std::string> line(ChatType type, std::uint32_t language,
                                                          lm::Speaker const& sender, std::string_view text,
                                                          std::uint8_t tag, bool gm_packet)
{
    if (!client::wire(type))
        return std::optional<ChatPacket>{};
    client::ChatLine l;
    l.type = type;
    l.language = language;
    l.sender = sender.guid;
    l.text = text;
    l.tag = tag;
    if (gm_packet)
        l.gm_name = sender.name;
    auto packet = client::write_chat_line(l);
    if (!packet)
        return cm::unexpected(packet.error());
    if (!client::present(packet->opcode))
        return cm::unexpected(std::string{"this version has no "} + std::string{client::to_string(packet->opcode)});
    return std::optional<ChatPacket>{std::move(*packet)};
}

} // namespace

cm::expected<std::optional<ChatPacket>, std::string> render(lm::ChatEvent const& event)
{
    // A game master's line comes with its name (SMSG_GM_MESSAGECHAT): the badge, and no name to ask.
    bool const gm = event.sender.gm && !event.sender.name.empty();
    switch (event.type)
    {
    case lm::ChatEventType::whisper:
        return line(ChatType::CHAT_MSG_WHISPER, event.language, event.sender, event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::whisper_inform:
        // "To X: text": the sender is the receiver, without a tag.
        return line(ChatType::CHAT_MSG_WHISPER_INFORM, event.language, event.sender, event.text, 0, false);
    case lm::ChatEventType::afk:
        return line(ChatType::CHAT_MSG_AFK, 0, event.sender, event.text, 0, false);
    case lm::ChatEventType::dnd:
        return line(ChatType::CHAT_MSG_DND, 0, event.sender, event.text, 0, false);
    case lm::ChatEventType::party:
        return line(ChatType::CHAT_MSG_PARTY, event.language, event.sender, event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::raid:
        return line(ChatType::CHAT_MSG_RAID, event.language, event.sender, event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::raid_leader:
        return line(ChatType::CHAT_MSG_RAID_LEADER, event.language, event.sender, event.text, tag_of(event.sender),
                    gm);
    case lm::ChatEventType::raid_warning:
        return line(ChatType::CHAT_MSG_RAID_WARNING, event.language, event.sender, event.text, tag_of(event.sender),
                    gm);
    case lm::ChatEventType::guild:
        return line(ChatType::CHAT_MSG_GUILD, event.language, event.sender, event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::officer:
        return line(ChatType::CHAT_MSG_OFFICER, event.language, event.sender, event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::party_leader:
        return line(client::since(link::Expansion::wotlk) ? ChatType::CHAT_MSG_PARTY_LEADER : ChatType::CHAT_MSG_PARTY, event.language, event.sender,
            event.text, tag_of(event.sender), gm);
    case lm::ChatEventType::channel:
        return std::optional<ChatPacket>{}; // per session, the channel's name as its client holds it (Channels.h)
    }
    return std::optional<ChatPacket>{};
}

cm::expected<std::optional<ChatPacket>, std::string> render(lm::AddonEvent const& event)
{
    auto const type = client_type(event.type);
    if (!type || *type == ChatType::CHAT_MSG_CHANNEL)
        return std::optional<ChatPacket>{};
    // As it was sent; never the game master's packet.
    std::string const text{event.text.begin(), event.text.end()};
    return line(*type, client::language_addon, event.sender, text, tag_of(event.sender), false);
}

std::optional<ChatPacket> render(lm::SystemEvent const& event)
{
    using client::Opcode;
    switch (event.kind)
    {
    case lm::SystemKind::player_not_found:
        return ChatPacket{Opcode::SMSG_CHAT_PLAYER_NOT_FOUND, client::write_chat_player_not_found(event.name)};
    case lm::SystemKind::wrong_faction:
        return ChatPacket{Opcode::SMSG_CHAT_WRONG_FACTION, {}};
    case lm::SystemKind::muted:
        return client::write_chat_refusal(client::ChatRestriction::squelched);
    case lm::SystemKind::language_not_known:
        return ChatPacket{Opcode::SMSG_NOTIFICATION, client::write_notification("You do not know that language.")};
    case lm::SystemKind::chat_unavailable:
        return chat_unavailable();
    case lm::SystemKind::not_in_group:
        if (event.chat == lm::ChatType::guild || event.chat == lm::ChatType::officer)
            return ChatPacket{Opcode::SMSG_GUILD_COMMAND_RESULT, client::write_guild_result(client::GuildOperation::speak, event.name,
                                                                    event.name.empty() ? client::GuildResult::not_in_guild : client::GuildResult::no_rights)};
        if (auto const type = client_type(event.chat); type && client::present(Opcode::SMSG_CHAT_NOT_IN_PARTY))
            return ChatPacket{Opcode::SMSG_CHAT_NOT_IN_PARTY, client::write_chat_not_in_party(*type)};
        return std::nullopt;
    }
    return std::nullopt;
}

ChatPacket chat_unavailable()
{
    // Try again: the client's own "please wait to send another message", in its language.
    return client::write_chat_refusal(client::ChatRestriction::throttled);
}

} // namespace cm::relay
