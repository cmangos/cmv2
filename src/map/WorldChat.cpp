// SPDX-License-Identifier: MIT
// What the players say and show around them.
#include "map/World.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"

#include <algorithm>
#include <format>

namespace cm::map
{

using client::ChatType;
using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint32_t is_afk = 0x02; // PLAYER_FLAGS
constexpr std::uint32_t is_dnd = 0x04;
constexpr std::uint32_t wave = 3; // the one the client plays by itself
// Those whose animation is a way to stand: the client asks for it besides.
constexpr std::array stands{12U, 13U, 16U}; // sleep, sit, kneel
constexpr std::array<std::uint32_t, 4> states{0, 1, 3, 8}; // stand, sit, sleep, kneel

} // namespace

std::uint8_t World::stand_state(Player const& player)
{
    return static_cast<std::uint8_t>(player.fields.get(Field::UNIT_FIELD_BYTES_1));
}

void World::stand(Player& player, std::uint8_t state)
{
    player.fields.set(Field::UNIT_FIELD_BYTES_1, (player.fields.get(Field::UNIT_FIELD_BYTES_1) & 0xFFFFFF00U) | state);
}

std::vector<std::uint64_t> World::hearers(Player const& of, float range, bool its_side) const
{
    std::vector<std::uint64_t> out;
    for (auto const& [guid, other] : m_players)
    {
        auto const dx = other.place.x - of.place.x;
        auto const dy = other.place.y - of.place.y;
        auto const dz = other.place.z - of.place.z;
        if (other.place.map == of.place.map && (dx * dx) + (dy * dy) + (dz * dz) <= range * range && (!its_side || other.side == of.side))
            out.push_back(other.session);
    }
    return out;
}

void World::system_line(Player const& player, std::string_view text) const
{
    client::ChatLine line;
    line.type = ChatType::CHAT_MSG_SYSTEM;
    line.language = client::language_universal;
    line.text = text;
    if (auto const packet = client::write_chat_line(line))
        send(player, packet->opcode, packet->body);
}

bool World::may_speak(Player const& player) const
{
    auto const left = std::chrono::seconds{player.account.mute_remaining_s} - (m_now - player.entered);
    if (player.account.mute_remaining_s == 0 || left <= left.zero())
        return true;
    auto const refusal = client::write_chat_refusal(client::ChatRestriction::squelched);
    send(player, refusal.opcode, refusal.body);
    return false;
}

void World::on_chat(Player& player, std::span<const std::uint8_t> body)
{
    auto const said = client::read_chat_request(body);
    if (!said)
        return;
    if (said->type == ChatType::CHAT_MSG_AFK || said->type == ChatType::CHAT_MSG_DND)
        return away(player, said->type == ChatType::CHAT_MSG_AFK);
    if (said->language == client::language_addon)
        return;
    bool const emote = said->type == ChatType::CHAT_MSG_EMOTE;
    bool const yell = said->type == ChatType::CHAT_MSG_YELL;
    if (!emote && !yell && said->type != ChatType::CHAT_MSG_SAY)
        return system_line(player, "Only those around you can hear you for now: /say, /yell, /emote.");
    if (said->text.empty())
        return;
    if (client::is_chat_command(said->text))
        return system_line(player, "There is no such command.");
    auto const language = client::language_index(m_version, said->language);
    if (language == client::languages.size() || (said->language != client::language_universal && (player.languages >> language & 1U) == 0))
        return send(player, Opcode::SMSG_NOTIFICATION, client::write_notification("You do not know that language."));
    if (!may_speak(player))
        return;
    client::ChatLine line;
    line.type = said->type;
    line.language = emote ? client::language_universal : said->language;
    line.sender = line.target = player.character.identity.guid;
    line.text = client::cut_chat_text(said->text);
    auto const flags = player.fields.get(Field::PLAYER_FLAGS);
    line.tag = static_cast<std::uint8_t>(((flags & is_afk) != 0 ? client::chat_tag::afk : 0) | ((flags & is_dnd) != 0 ? client::chat_tag::dnd : 0));
    if (auto const packet = client::write_chat_line(line))
        send(hearers(player, yell ? m_rules.yell : m_rules.say, emote), packet->opcode, packet->body);
}

// On, or off again; one ends the other.
void World::away(Player& player, bool afk)
{
    auto const flags = player.fields.get(Field::PLAYER_FLAGS);
    auto const wanted = afk ? is_afk : is_dnd;
    player.fields.set(Field::PLAYER_FLAGS, (flags & ~(is_afk | is_dnd)) | ((flags & wanted) != 0 ? 0 : wanted));
}

void World::on_text_emote(Player& player, std::span<const std::uint8_t> body)
{
    auto const sent = client::read_text_emote(body);
    if (!sent || !m_tables->may_be_an_emote(m_version, sent->text_emote) || !may_speak(player))
        return;
    auto const guid = player.character.identity.guid;
    auto const played = m_tables->emote(m_version, sent->text_emote);
    if (played.emote != 0 && std::ranges::find(stands, played.emote) == stands.end())
    {
        if (played.lasts)
            player.fields.set(Field::UNIT_NPC_EMOTESTATE, played.emote);
        else
            send(watchers(player, true), Opcode::SMSG_EMOTE, client::write_emote({.emote = played.emote, .unit = guid}));
    }
    client::TextEmoteLine line{.sender = guid, .text_emote = sent->text_emote, .sound = sent->sound, .target_name = {}};
    if (auto const target = sent->target <= link::limits::max_character ? m_players.find(static_cast<Guid>(sent->target)) : m_players.end(); target != m_players.end())
        line.target_name = target->second.character.identity.name;
    send(hearers(player, m_rules.say, false), Opcode::SMSG_TEXT_EMOTE, client::write_text_emote(line));
}

void World::on_emote(Player& player, std::span<const std::uint8_t> body)
{
    if (auto const emote = client::read_emote(body); emote && (*emote == 0 || *emote == wave))
        send(watchers(player, true), Opcode::SMSG_EMOTE, client::write_emote({.emote = *emote, .unit = player.character.identity.guid}));
}

void World::on_stand_state(Player& player, std::span<const std::uint8_t> body)
{
    auto const state = client::read_stand_state(body);
    if (!state)
        return;
    if (!player.leaves && std::ranges::find(states, *state) != states.end())
        return stand(player, static_cast<std::uint8_t>(*state));
    // Its client did it already: without an answer, it stays so for itself alone.
    auto const refusal = client::stand_state_refused(stand_state(player));
    send(player, refusal.opcode, refusal.body);
}

} // namespace cm::map
