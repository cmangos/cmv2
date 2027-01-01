// SPDX-License-Identifier: MIT
#include "map/world/Chat.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "map/world/Afar.h"
#include "map/world/Shared.h"

#include <cm/link/Text.h>

#include <algorithm>

namespace cm::map::world
{

using client::ChatType;
using client::Field;
using client::Opcode;

namespace
{

// With a text, away from now on, or still with another text; without, back. One ends the other.
void away(MapCopy& m, entt::entity who, bool afk, std::string_view text)
{
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    auto const wanted = afk ? player_flag::afk : player_flag::dnd;
    if (text.empty() && (flags & wanted) == 0)
        return;
    m.set(who, Field::PLAYER_FLAGS, (flags & ~(player_flag::afk | player_flag::dnd)) | (text.empty() ? 0 : wanted), m.by(who));
    m.registry().get<Away>(who).text = client::cut_chat_text(link::sanitize_text(text, link::msg::max_away_message));
    changed(m, who);
}

// `.gm on`, `.gm off`; `.gm`: the other. Until it leaves the game. What it may do is its account's, whether it shows itself or not.
void on_gm(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    auto const word = words.word();
    if (word != "on" && word != "off" && !word.empty())
        return system_line(m, who, "Usage: .gm [on|off]");
    bool const on = word.empty() ? (flags & player_flag::game_master) == 0 : word == "on";
    m.set(who, Field::PLAYER_FLAGS, on ? flags | player_flag::game_master : flags & ~player_flag::game_master, m.by(who));
    system_line(m, who, on ? "You show yourself as a game master, and write your letters as one." : "You are a player like any other.");
}

void on_chat(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const said = client::read_chat_request(packet.body);
    if (!said)
        return;
    if (said->type == ChatType::CHAT_MSG_AFK || said->type == ChatType::CHAT_MSG_DND)
        return away(m, who, said->type == ChatType::CHAT_MSG_AFK, said->text);
    if (said->language == client::language_addon || said->text.empty())
        return;
    auto const& player = m.registry().get<Player>(who);
    auto const security = m.registry().get<Client>(who).account.security;
    // What a player says is said, whatever it begins with, as the relay does with the rest.
    if (security > 0 && client::reads_commands(said->type) && client::is_chat_command(said->text))
        return m.shared().subjects.commands().run(m, who, said->text);
    bool const emote = said->type == ChatType::CHAT_MSG_EMOTE;
    bool const yell = said->type == ChatType::CHAT_MSG_YELL;
    if (!emote && !yell && said->type != ChatType::CHAT_MSG_SAY)
        return; // not said around it: the relay gives it to the social service
    auto const language = client::language_index(m.shared().version, said->language);
    // The one that all understand is no player's: no client sends it for what is said.
    bool const universal = said->language == client::language_universal;
    if (language == client::languages.size() || (universal ? security == 0 : (player.languages >> language & 1U) == 0))
        return m.send(who, Opcode::SMSG_NOTIFICATION, client::write_notification("You do not know that language."));
    if (!may_speak(m, who))
        return;
    client::ChatLine line;
    line.type = said->type;
    line.language = said->language;
    line.sender = line.target = m.ref(who).guid;
    line.text = client::cut_chat_text(said->text);
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    line.tag = static_cast<std::uint8_t>(
        ((flags & player_flag::afk) != 0 ? client::chat_tag::afk : 0) | ((flags & player_flag::dnd) != 0 ? client::chat_tag::dnd : 0));
    auto const tell = [&](std::vector<std::uint64_t> to) {
        if (auto const written = client::write_chat_line(line))
            m.send(std::move(to), written->opcode, written->body);
    };
    using enum rules::Rule;
    if (!emote)
        return tell(hearers(m, who, yards_of(m, yell ? chat_yell_distance : chat_say_distance)));
    auto const near = yards_of(m, chat_emote_distance);
    tell(hearers(m, who, near, player.side));
    // Without its text for the other side: the clients say themselves that it makes strange gestures.
    line.text = {};
    tell(hearers(m, who, near, player.side == link::Faction::alliance ? link::Faction::horde : link::Faction::alliance));
}

} // namespace

void system_line(MapCopy const& m, entt::entity to, std::string_view text)
{
    client::ChatLine line;
    line.type = ChatType::CHAT_MSG_SYSTEM;
    line.language = client::language_universal;
    line.text = text;
    if (auto const packet = client::write_chat_line(line))
        m.send(to, packet->opcode, packet->body);
}

bool may_speak(MapCopy const& m, entt::entity who)
{
    auto const& client = m.registry().get<Client>(who);
    auto const left = std::chrono::seconds{client.account.mute_remaining_s} - (m.now() - client.account_at);
    if (client.account.mute_remaining_s == 0 || left <= left.zero())
        return true;
    auto const refusal = client::write_chat_refusal(client::ChatRestriction::squelched);
    m.send(who, refusal.opcode, refusal.body);
    return false;
}

std::vector<std::uint64_t> hearers(MapCopy const& m, entt::entity of, float range, std::optional<link::Faction> side)
{
    auto const& r = m.registry();
    std::vector<Link> around;
    m.around(m.place(of), range, [&](Link const& one) {
        if (r.all_of<Client>(one.entity) && (!side || r.get<Player>(one.entity).side == *side))
            around.push_back(one);
    });
    std::ranges::sort(around, {}, &Link::guid);
    std::vector<std::uint64_t> out;
    out.reserve(around.size());
    for (auto const& one : around)
        out.push_back(r.get<Client>(one.entity).session);
    return out;
}

void chat(Subjects& to)
{
    to.packet(Opcode::CMSG_MESSAGECHAT, &on_chat);
    to.enters([](MapCopy& m, entt::entity who) { m.registry().emplace<Away>(who); });
    to.carries<Away>();
    to.command({"gm", &on_gm});
}

} // namespace cm::map::world
