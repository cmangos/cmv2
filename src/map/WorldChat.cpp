// SPDX-License-Identifier: MIT
// What the players say and show around them.
#include "map/World.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace cm::map
{

using client::ChatType;
using client::Field;
using client::Opcode;
using client::VersionOf;

namespace
{

constexpr std::uint32_t leads_a_group = 0x01; // PLAYER_FLAGS
constexpr std::uint32_t is_afk = 0x02;
constexpr std::uint32_t is_dnd = 0x04;
constexpr std::uint32_t is_ghost = 0x10;
constexpr std::uint32_t low_level_raids = 0x00010000; // 3.3.5a: its client shows the box ticked. In 2.4.3 this bit is another's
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

std::vector<std::uint64_t> World::hearers(Player const& of, float range, std::optional<link::Faction> side) const
{
    std::vector<std::uint64_t> out;
    for (auto const& [guid, other] : m_players)
    {
        auto const dx = other.place.x - of.place.x;
        auto const dy = other.place.y - of.place.y;
        auto const dz = other.place.z - of.place.z;
        if (other.place.map == of.place.map && (dx * dx) + (dy * dy) + (dz * dz) <= range * range && (!side || other.side == *side))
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
    auto const left = std::chrono::seconds{player.account.mute_remaining_s} - (m_now - player.account_at);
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
        return away(player, said->type == ChatType::CHAT_MSG_AFK, said->text);
    if (said->language == client::language_addon)
        return;
    bool const emote = said->type == ChatType::CHAT_MSG_EMOTE;
    bool const yell = said->type == ChatType::CHAT_MSG_YELL;
    if (said->text.empty())
        return;
    // A player has none yet: what it says is said, as the relay does with the rest.
    if (player.account.security > 0 && client::reads_commands(said->type) && client::is_chat_command(said->text))
        return system_line(player, "There is no such command.");
    if (!emote && !yell && said->type != ChatType::CHAT_MSG_SAY)
        return; // not said around it: the relay gives it to the social service
    auto const language = client::language_index(m_version, said->language);
    // The one that all understand is no player's: no client sends it for what is said.
    bool const universal = said->language == client::language_universal;
    if (language == client::languages.size() || (universal ? player.account.security == 0 : (player.languages >> language & 1U) == 0))
        return send(player, Opcode::SMSG_NOTIFICATION, client::write_notification("You do not know that language."));
    if (!may_speak(player))
        return;
    client::ChatLine line;
    line.type = said->type;
    line.language = said->language;
    line.sender = line.target = player.character.identity.guid;
    line.text = client::cut_chat_text(said->text);
    auto const flags = player.fields.get(Field::PLAYER_FLAGS);
    line.tag = static_cast<std::uint8_t>(((flags & is_afk) != 0 ? client::chat_tag::afk : 0) | ((flags & is_dnd) != 0 ? client::chat_tag::dnd : 0));
    auto const tell = [&](std::vector<std::uint64_t> const& to) {
        if (auto const packet = client::write_chat_line(line))
            send(to, packet->opcode, packet->body);
    };
    if (!emote)
        return tell(hearers(player, yell ? m_rules.yell : m_rules.say));
    tell(hearers(player, m_rules.say, player.side));
    // Without its text for the other side: the clients say themselves that it makes strange gestures.
    line.text = {};
    tell(hearers(player, m_rules.say, player.side == link::Faction::alliance ? link::Faction::horde : link::Faction::alliance));
}

// With a text, away from now on, or still with another text; without, back. One ends the other.
void World::away(Player& player, bool afk, std::string_view text)
{
    auto const flags = player.fields.get(Field::PLAYER_FLAGS);
    auto const wanted = afk ? is_afk : is_dnd;
    if (text.empty() && (flags & wanted) == 0)
        return;
    player.fields.set(Field::PLAYER_FLAGS, (flags & ~(is_afk | is_dnd)) | (text.empty() ? 0 : wanted));
    player.away = client::cut_chat_text(link::sanitize_text(text, link::msg::max_away_message));
    changed(player);
}

void World::changed(Player const& player) const
{
    if (m_handlers.changed)
        m_handlers.changed(player.character.identity.guid);
}

std::uint32_t World::account(Guid guid) const
{
    auto const at = m_players.find(guid);
    return at == m_players.end() ? 0 : at->second.account.account;
}

std::optional<link::msg::GameFacts> World::facts(Guid guid) const
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return std::nullopt;
    VersionOf const scope{m_version};
    auto const& p = at->second;
    auto const& who = p.character.identity;
    auto const flags = p.fields.get(Field::PLAYER_FLAGS);
    link::msg::GameFacts out;
    out.name = who.name;
    out.race = who.race;
    out.class_id = who.class_id;
    out.gender = who.gender;
    out.faction = p.side;
    out.map = p.place.map;
    out.zone = p.zone;
    out.level = static_cast<std::uint8_t>(std::clamp<std::int64_t>(p.character.progress.level, 1, 255));
    out.afk = (flags & is_afk) != 0;
    out.dnd = (flags & is_dnd) != 0;
    if (out.afk || out.dnd)
        out.away_message = p.away;
    out.low_level_raids = client::since(link::Expansion::wotlk) && (flags & low_level_raids) != 0;
    for (std::size_t i = 0; i < client::languages.size(); ++i)
        if ((p.languages >> i & 1U) != 0 && client::languages[i].id != client::language_universal && client::languages[i].id != client::language_addon)
            out.languages.push_back(client::languages[i].id);
    return out;
}

void World::set_guild(Guid guid, std::uint32_t guild, std::uint8_t rank)
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return;
    VersionOf const scope{m_version};
    at->second.fields.set(Field::PLAYER_GUILDID, guild);
    at->second.fields.set(Field::PLAYER_GUILDRANK, rank);
}

void World::set_leader(Guid guid, bool leads)
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return;
    VersionOf const scope{m_version};
    auto& fields = at->second.fields;
    auto const flags = fields.get(Field::PLAYER_FLAGS);
    fields.set(Field::PLAYER_FLAGS, leads ? flags | leads_a_group : flags & ~leads_a_group);
}

void World::on_low_level_raids(Player& player, std::span<const std::uint8_t> body)
{
    if (body.size() != 1)
        return;
    auto const flags = player.fields.get(Field::PLAYER_FLAGS);
    player.fields.set(Field::PLAYER_FLAGS, body[0] != 0 ? flags | low_level_raids : flags & ~low_level_raids);
    changed(player);
}

// As its own client would say it: the clients make the same bits of a player they see. Where the fight between players is marked changed
// with 3.3.5a.
std::uint16_t member_status(Fields const& fields)
{
    namespace is = link::msg::member_status;
    auto const flags = fields.get(Field::PLAYER_FLAGS);
    bool pvp = false;
    bool ffa_pvp = false;
    if (client::since(link::Expansion::wotlk))
    {
        auto const marks = fields.get(Field::UNIT_FIELD_BYTES_2) >> 8U;
        pvp = (marks & 0x01U) != 0;
        ffa_pvp = (marks & 0x04U) != 0;
    }
    else
    {
        pvp = (fields.get(Field::UNIT_FIELD_FLAGS) & 0x1000U) != 0;
        ffa_pvp = (flags & 0x80U) != 0;
    }
    std::uint16_t out = is::online;
    auto const add = [&out](bool there, std::uint16_t bit) { out = static_cast<std::uint16_t>(there ? out | bit : out); };
    add(pvp, is::pvp);
    add(ffa_pvp, is::ffa_pvp);
    add((flags & is_ghost) != 0, is::ghost);
    add((flags & is_ghost) == 0 && fields.get(Field::UNIT_FIELD_HEALTH) == 0, is::dead);
    add((flags & is_afk) != 0, is::afk);
    add((flags & is_dnd) != 0, is::dnd);
    return out;
}

std::optional<World::Afar> World::afar(Guid guid) const
{
    auto const at = m_players.find(guid);
    if (at == m_players.end())
        return std::nullopt;
    VersionOf const scope{m_version};
    namespace stat = link::msg::member_stat;
    auto const& p = at->second;
    Afar out;
    auto& stats = out.stats;
    stats.mask = stat::status | stat::health | stat::max_health | stat::power_type | stat::power | stat::max_power | stat::level | stat::zone | stat::position;
    stats.status = member_status(p.fields);
    stats.health = p.fields.get(Field::UNIT_FIELD_HEALTH);
    stats.max_health = p.fields.get(Field::UNIT_FIELD_MAXHEALTH);
    stats.power_type = static_cast<std::uint8_t>(p.fields.get(Field::UNIT_FIELD_BYTES_0) >> 24U);
    using Pair = std::pair<Field, Field>;
    auto const [power, max_power] = stats.power_type == 1   ? Pair{Field::UNIT_FIELD_POWER2, Field::UNIT_FIELD_MAXPOWER2}
                                    : stats.power_type == 3 ? Pair{Field::UNIT_FIELD_POWER4, Field::UNIT_FIELD_MAXPOWER4}
                                    : stats.power_type == 6 ? Pair{Field::UNIT_FIELD_POWER7, Field::UNIT_FIELD_MAXPOWER7}
                                                            : Pair{Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_MAXPOWER1};
    stats.power = p.fields.get(power);
    stats.max_power = p.fields.get(max_power);
    stats.level = static_cast<std::uint8_t>(std::clamp<std::int64_t>(p.character.progress.level, 1, 255));
    stats.zone = p.zone;
    stats.x = std::round(p.place.x); // the clients know no better
    stats.y = std::round(p.place.y);
    out.seen_by.assign(p.seen.begin(), p.seen.end());
    return out;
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
    send(hearers(player, m_rules.say), Opcode::SMSG_TEXT_EMOTE, client::write_text_emote(line));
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
