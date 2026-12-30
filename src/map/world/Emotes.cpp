// SPDX-License-Identifier: MIT
#include "map/world/Emotes.h"

#include "game/client/packets/Chat.h"
#include "game/client/packets/MoveOrders.h"
#include "map/world/Chat.h"
#include "map/world/Death.h"
#include "map/world/Logout.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <array>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint32_t wave = 3; // the one the client plays by itself
// Those whose animation is a way to stand: the client asks for it besides.
constexpr std::array stands{12U, 13U, 16U};                // sleep, sit, kneel
constexpr std::array<std::uint32_t, 4> states{0, 1, 3, 8}; // stand, sit, sleep, kneel

void on_text_emote(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const& shared = m.shared();
    auto const sent = client::read_text_emote(packet.body);
    if (!sent || !shared.tables->may_be_an_emote(shared.version, sent->text_emote) || !may_speak(m, who))
        return;
    auto const guid = m.ref(who).guid;
    auto const played = shared.tables->emote(shared.version, sent->text_emote);
    if (played.emote != 0 && std::ranges::find(stands, played.emote) == stands.end())
    {
        if (played.lasts)
            m.set(who, Field::UNIT_NPC_EMOTESTATE, played.emote, m.by(who));
        else
            m.send(watchers(m, who, true), Opcode::SMSG_EMOTE, client::write_emote({.emote = played.emote, .unit = guid}));
    }
    client::TextEmoteLine line{.sender = guid, .text_emote = sent->text_emote, .sound = sent->sound, .target_name = {}};
    if (sent->target <= link::limits::max_character && shared.players.contains(static_cast<Guid>(sent->target)))
        line.target_name = shared.names.known.at(static_cast<Guid>(sent->target)).name;
    m.send(hearers(m, who, yards_of(m, rules::Rule::chat_emote_distance)), Opcode::SMSG_TEXT_EMOTE, client::write_text_emote(line));
}

void on_emote(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const emote = client::read_emote(packet.body); emote && (*emote == 0 || *emote == wave))
        m.send(watchers(m, who, true), Opcode::SMSG_EMOTE, client::write_emote({.emote = *emote, .unit = m.ref(who).guid}));
}

void on_stand_state(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const state = client::read_stand_state(packet.body);
    if (!state)
        return;
    if (!is_leaving(m, who) && life_of(m, who) != Life::dead && std::ranges::find(states, *state) != states.end())
        return stand(m, who, static_cast<std::uint8_t>(*state));
    // Its client did it already: without an answer, it stays so for itself alone.
    auto const refusal = client::stand_state_refused(stand_state(m, who));
    m.send(who, refusal.opcode, refusal.body);
}

} // namespace

std::uint8_t stand_state(MapCopy const& m, entt::entity who)
{
    return static_cast<std::uint8_t>(m.get(who, Field::UNIT_FIELD_BYTES_1));
}

void stand(MapCopy& m, entt::entity who, std::uint8_t state)
{
    m.set(who, Field::UNIT_FIELD_BYTES_1, (m.get(who, Field::UNIT_FIELD_BYTES_1) & 0xFFFFFF00U) | state, m.by(who));
}

void emotes(Subjects& to)
{
    to.packet(Opcode::CMSG_TEXT_EMOTE, &on_text_emote);
    to.packet(Opcode::CMSG_EMOTE, &on_emote);
    to.packet(Opcode::CMSG_STANDSTATECHANGE, &on_stand_state);
}

} // namespace cm::map::world
