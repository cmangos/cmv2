// SPDX-License-Identifier: MIT
// The helm and the cloak of a player, shown or not: two flags that all see, and its own client waits for. Before 3.3.5a it asks for the other way
// than now, and asks again when the flag is late: the flag goes at the end of this very turn.
#include "game/client/packets/Looks.h"
#include "map/world/Shared.h"

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using Sheet = link::msg::gen::CharacterSheetRow;

namespace
{

struct Piece
{
    std::uint32_t flag = 0;
    bool Sheet::* hidden = nullptr;
};
constexpr Piece helm{client::looks_flag::no_helm, &Sheet::helm_hidden};
constexpr Piece cloak{client::looks_flag::no_cloak, &Sheet::cloak_hidden};

template <Piece const& piece>
void show(MapCopy& m, entt::entity who)
{
    auto const& sheet = m.registry().get<Character>(who).rows.character_sheet;
    auto const flags = m.get(who, Field::PLAYER_FLAGS);
    m.set(who, Field::PLAYER_FLAGS, sheet && (*sheet).*piece.hidden ? flags | piece.flag : flags & ~piece.flag, m.by(who));
}

template <Piece const& piece>
void on_toggle(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (!sheet || !packet.body.empty())
        return;
    (*sheet).*piece.hidden = !((*sheet).*piece.hidden);
    show<piece>(m, who);
}

template <Piece const& piece>
void on_shown(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const shown = client::read_showing(packet.body);
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (!sheet || !shown)
        return;
    (*sheet).*piece.hidden = !*shown;
    show<piece>(m, who);
}

} // namespace

void helm_and_cloak(Subjects& to)
{
    to.packet(Opcode::CMSG_TOGGLE_HELM, &on_toggle<helm>);
    to.packet(Opcode::CMSG_TOGGLE_CLOAK, &on_toggle<cloak>);
    to.packet(Opcode::CMSG_SHOWING_HELM, &on_shown<helm>);
    to.packet(Opcode::CMSG_SHOWING_CLOAK, &on_shown<cloak>);
    to.enters(&show<helm>);
    to.enters(&show<cloak>);
}

} // namespace cm::map::world
