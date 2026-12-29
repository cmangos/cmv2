// SPDX-License-Identifier: MIT
#include "game/client/packets/Chat.h"

#include "game/client/Languages.h"
#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

// A name the clients show (a character's: 12 characters, up to 4 bytes each), read bounded.
constexpr std::size_t max_name_read = 64;

// The types whose request carries a target or a channel before the text.
bool has_target(ChatType type) noexcept
{
    return type == ChatType::CHAT_MSG_WHISPER || type == ChatType::CHAT_MSG_CHANNEL;
}

// The types this writer writes: a player's, and the system's line.
bool written(ChatType type) noexcept
{
    switch (type)
    {
    case ChatType::CHAT_MSG_SAY:
    case ChatType::CHAT_MSG_PARTY:
    case ChatType::CHAT_MSG_PARTY_LEADER:
    case ChatType::CHAT_MSG_RAID:
    case ChatType::CHAT_MSG_GUILD:
    case ChatType::CHAT_MSG_OFFICER:
    case ChatType::CHAT_MSG_YELL:
    case ChatType::CHAT_MSG_WHISPER:
    case ChatType::CHAT_MSG_WHISPER_INFORM:
    case ChatType::CHAT_MSG_EMOTE:
    case ChatType::CHAT_MSG_SYSTEM:
    case ChatType::CHAT_MSG_CHANNEL:
    case ChatType::CHAT_MSG_AFK:
    case ChatType::CHAT_MSG_DND:
    case ChatType::CHAT_MSG_IGNORED:
    case ChatType::CHAT_MSG_RAID_LEADER:
    case ChatType::CHAT_MSG_RAID_WARNING:
    case ChatType::CHAT_MSG_BATTLEGROUND:
    case ChatType::CHAT_MSG_BATTLEGROUND_LEADER:
        return true;
    default:
        return false;
    }
}

// 1.12.1 writes the sender twice for these.
bool sender_twice(ChatType type) noexcept
{
    return type == ChatType::CHAT_MSG_SAY || type == ChatType::CHAT_MSG_PARTY || type == ChatType::CHAT_MSG_YELL;
}

// 1.12.1's tag: one value.
constexpr std::uint8_t classic_gm = 3;
std::uint8_t to_classic_tag(std::uint8_t tag) noexcept
{
    if ((tag & chat_tag::gm) != 0)
        return classic_gm;
    return (tag & chat_tag::afk) != 0 ? chat_tag::afk : static_cast<std::uint8_t>(tag & chat_tag::dnd);
}
std::uint8_t of_classic_tag(std::uint8_t tag) noexcept
{
    return tag == classic_gm ? chat_tag::gm : tag;
}

} // namespace

std::size_t max_addon_text() noexcept
{
    return since(Expansion::tbc) ? 2999 : 2047;
}

cm::expected<ChatRequest, std::string> read_chat_request(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const number = r.u32();
    ChatRequest request;
    request.language = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"CMSG_MESSAGECHAT: no type and language"});
    auto const type = number <= 0xFF ? find_chat_type(static_cast<std::uint8_t>(number)) : std::nullopt;
    if (!type)
        return cm::unexpected("CMSG_MESSAGECHAT: type " + std::to_string(number) + " unknown in this version");
    request.type = *type;
    if (has_target(request.type))
        request.target = r.cstring(max_chat_read);
    request.text = r.cstring(max_chat_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_MESSAGECHAT: not as the client writes it"});
    return request;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_chat_request(ChatRequest const& request)
{
    auto const number = wire(request.type);
    if (!number)
        return cm::unexpected(std::string{"CMSG_MESSAGECHAT: a type this version lacks"});
    bytes::Writer w{16 + request.target.size() + request.text.size()};
    w.u32(*number);
    w.u32(request.language);
    if (has_target(request.type))
        w.cstring(request.target);
    w.cstring(request.text);
    if (!w.ok())
        return cm::unexpected(std::string{"CMSG_MESSAGECHAT: a NUL in a string"});
    return std::move(w).take();
}

std::string_view cut_chat_text(std::string_view text) noexcept
{
    std::size_t characters = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        // A character starts at any byte but a continuation (10xxxxxx).
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80 && ++characters > max_chat_characters)
            return text.substr(0, i);
    }
    return text;
}

bool is_chat_command(std::string_view text) noexcept
{
    return text.size() >= 2 && (text[0] == '.' || text[0] == '!') && text[1] != text[0];
}

bool reads_commands(ChatType type) noexcept
{
    switch (type)
    {
    case ChatType::CHAT_MSG_SAY:
    case ChatType::CHAT_MSG_YELL:
    case ChatType::CHAT_MSG_EMOTE:
    case ChatType::CHAT_MSG_WHISPER:
    case ChatType::CHAT_MSG_PARTY:
    case ChatType::CHAT_MSG_PARTY_LEADER:
    case ChatType::CHAT_MSG_RAID:
    case ChatType::CHAT_MSG_RAID_LEADER:
    case ChatType::CHAT_MSG_GUILD:
    case ChatType::CHAT_MSG_OFFICER:
        return true;
    default:
        return false;
    }
}

cm::expected<ChatPacket, std::string> write_chat_line(ChatLine const& line)
{
    auto const number = wire(line.type);
    if (!number || !written(line.type))
        return cm::unexpected(std::string{"SMSG_MESSAGECHAT: a type not written in this version"});
    if (line.language == language_addon && line.text.size() > max_addon_text())
        return cm::unexpected("SMSG_MESSAGECHAT: an add-on's message of " + std::to_string(line.text.size()) + " bytes");
    bool const gm = !line.gm_name.empty() && since(Expansion::tbc);
    bool const channel = line.type == ChatType::CHAT_MSG_CHANNEL;
    ChatPacket packet;
    packet.opcode = gm ? Opcode::SMSG_GM_MESSAGECHAT : Opcode::SMSG_MESSAGECHAT;
    // A constant reservation (the line is far shorter but for a rare long channel or text): reserved to a computed
    // size, GCC 14 at -O3 sees a false -Wfree-nonheap-object here (GCC bug 115180).
    bytes::Writer w{512};
    w.u8(*number);
    w.u32(line.language);
    if (since(Expansion::tbc))
    {
        w.u64(line.sender);
        w.u32(0); // the sender's realm in a battleground of several realms
        auto const name = [&] {
            w.u32(static_cast<std::uint32_t>(line.gm_name.size() + 1));
            w.cstring(line.gm_name);
        };
        if (gm && since(Expansion::wotlk))
            name();
        if (channel)
            w.cstring(line.channel);
        w.u64(line.target);
        w.u32(static_cast<std::uint32_t>(line.text.size() + 1));
        w.cstring(line.text);
        w.u8(line.tag);
        if (gm && !since(Expansion::wotlk))
            name();
    }
    else
    {
        if (channel)
        {
            w.cstring(line.channel);
            w.u32(0); // the sender's rank in the channel
        }
        w.u64(line.sender);
        if (sender_twice(line.type))
            w.u64(line.sender);
        w.u32(static_cast<std::uint32_t>(line.text.size() + 1));
        w.cstring(line.text);
        w.u8(to_classic_tag(line.tag));
    }
    if (!w.ok())
        return cm::unexpected(std::string{"SMSG_MESSAGECHAT: a NUL in a string"});
    packet.body = std::move(w).take();
    return packet;
}

cm::expected<ChatRead, std::string> read_chat_line(Opcode opcode, std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ChatRead line;
    auto const number = r.u8();
    line.language = r.u32();
    auto const type = find_chat_type(number);
    if (!r.ok() || !type)
        return cm::unexpected(std::string{"SMSG_MESSAGECHAT: no head"});
    line.type = *type;
    bool const gm = opcode == Opcode::SMSG_GM_MESSAGECHAT;
    bool const channel = line.type == ChatType::CHAT_MSG_CHANNEL;
    auto const text = [&](std::size_t max) {
        auto const size = r.u32();
        auto const chars = r.bytes(size);
        if (size == 0 || size > max + 1 || chars.empty() || chars.back() != 0)
            return std::string{};
        return std::string{reinterpret_cast<char const*>(chars.data()), chars.size() - 1};
    };
    if (since(Expansion::tbc))
    {
        line.sender = r.u64();
        r.u32();
        if (gm && since(Expansion::wotlk))
            line.gm_name = text(max_name_read);
        if (channel)
            line.channel = r.cstring(max_chat_read);
        line.target = r.u64();
        line.text = text(max_chat_read);
        line.tag = r.u8();
        if (gm && !since(Expansion::wotlk))
            line.gm_name = text(max_name_read);
    }
    else
    {
        if (channel)
        {
            line.channel = r.cstring(max_chat_read);
            r.u32();
        }
        line.sender = r.u64();
        line.target = sender_twice(line.type) ? r.u64() : line.sender;
        line.text = text(max_chat_read);
        line.tag = of_classic_tag(r.u8());
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_MESSAGECHAT: not as written"});
    return line;
}

std::vector<std::uint8_t> write_chat_player_not_found(std::string_view name)
{
    bytes::Writer w{name.size() + 1};
    w.cstring(name.substr(0, name.find('\0')));
    return std::move(w).take();
}

cm::expected<std::string, std::string> read_chat_player_not_found(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const name = r.cstring(max_chat_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CHAT_PLAYER_NOT_FOUND: not one string"});
    return std::string{name};
}

std::vector<std::uint8_t> write_chat_restricted(ChatRestriction kind)
{
    if (before(Expansion::tbc))
        return {};
    return {static_cast<std::uint8_t>(kind)};
}

ChatPacket write_chat_refusal(ChatRestriction kind)
{
    if (since(Expansion::tbc))
        return {Opcode::SMSG_CHAT_RESTRICTED, write_chat_restricted(kind)};
    switch (kind)
    {
    case ChatRestriction::restricted:
        return {Opcode::SMSG_CHAT_RESTRICTED, {}}; // its client's text is this one's
    case ChatRestriction::throttled:
        return {Opcode::SMSG_NOTIFICATION, write_notification("Too many messages: wait before sending another one.")};
    case ChatRestriction::squelched:
        break;
    }
    return {Opcode::SMSG_NOTIFICATION, write_notification("You cannot chat for now.")};
}

cm::expected<ChatRestriction, std::string> read_chat_restricted(std::span<const std::uint8_t> body)
{
    if (before(Expansion::tbc) && body.empty())
        return ChatRestriction::restricted;
    if (before(Expansion::tbc) || body.size() != 1 || body[0] > static_cast<std::uint8_t>(ChatRestriction::squelched))
        return cm::unexpected(std::string{"SMSG_CHAT_RESTRICTED: not one known kind"});
    return static_cast<ChatRestriction>(body[0]);
}

std::vector<std::uint8_t> write_chat_not_in_party(ChatType said)
{
    bytes::Writer w{4};
    w.u32(wire(said).value_or(0));
    return std::move(w).take();
}

cm::expected<ChatType, std::string> read_chat_not_in_party(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const number = r.u32();
    auto const type = number <= 0xFF ? find_chat_type(static_cast<std::uint8_t>(number)) : std::nullopt;
    if (!r.ok() || !r.at_end() || !type)
        return cm::unexpected(std::string{"SMSG_CHAT_NOT_IN_PARTY: not one type"});
    return *type;
}

std::vector<std::uint8_t> write_notification(std::string_view text)
{
    bytes::Writer w{text.size() + 1};
    w.cstring(text.substr(0, text.find('\0')));
    return std::move(w).take();
}

cm::expected<std::string, std::string> read_notification(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const text = r.cstring(max_chat_read);
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_NOTIFICATION: not one string"});
    return std::string{text};
}

cm::expected<TextEmoteSent, std::string> read_text_emote(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TextEmoteSent sent;
    sent.text_emote = r.u32();
    sent.sound = r.u32();
    sent.target = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_TEXT_EMOTE: not 16 bytes"});
    return sent;
}

std::vector<std::uint8_t> write_text_emote_request(TextEmoteSent const& sent)
{
    bytes::Writer w{16};
    w.u32(sent.text_emote);
    w.u32(sent.sound);
    w.u64(sent.target);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_text_emote(TextEmoteLine const& line)
{
    bytes::Writer w{21 + line.target_name.size()};
    w.u64(line.sender);
    w.u32(line.text_emote);
    w.u32(line.sound);
    w.u32(static_cast<std::uint32_t>(line.target_name.size() + 1));
    w.cstring(line.target_name);
    return std::move(w).take();
}

cm::expected<TextEmoteLine, std::string> read_text_emote_line(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TextEmoteLine line;
    line.sender = r.u64();
    line.text_emote = r.u32();
    line.sound = r.u32();
    auto const size = r.u32();
    auto const name = r.bytes(size);
    if (!r.ok() || !r.at_end() || size == 0 || size > max_name_read + 1 || name.back() != 0)
        return cm::unexpected(std::string{"SMSG_TEXT_EMOTE: not as written"});
    line.target_name.assign(reinterpret_cast<char const*>(name.data()), name.size() - 1);
    return line;
}

cm::expected<std::uint32_t, std::string> read_emote(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const emote = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_EMOTE: not one u32"});
    return emote;
}

std::vector<std::uint8_t> write_emote_request(std::uint32_t emote)
{
    bytes::Writer w{4};
    w.u32(emote);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_emote(EmotePlayed const& played)
{
    bytes::Writer w{12};
    w.u32(played.emote);
    w.u64(played.unit);
    return std::move(w).take();
}

cm::expected<EmotePlayed, std::string> read_emote_played(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    EmotePlayed played;
    played.emote = r.u32();
    played.unit = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_EMOTE: not 12 bytes"});
    return played;
}

cm::expected<std::uint32_t, std::string> read_stand_state(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const state = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_STANDSTATECHANGE: not one u32"});
    return state;
}

std::vector<std::uint8_t> write_stand_state_request(std::uint32_t state)
{
    bytes::Writer w{4};
    w.u32(state);
    return std::move(w).take();
}

} // namespace cm::client
