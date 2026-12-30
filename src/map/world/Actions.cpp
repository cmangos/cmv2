// SPDX-License-Identifier: MIT
// The bar of a player: what each button does, and which of the extra bars are shown. Its client changes them and only says so; it is told them
// at each arrival (Arrival.cpp), from the rows kept here. A button without a spell it knows is not taken; what is on an item or a macro is its
// own business.
#include "game/client/packets/World.h"
#include "map/world/Book.h"
#include "map/world/Shared.h"

#include <algorithm>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;

namespace
{

constexpr unsigned shown_shift = 16; // PLAYER_FIELD_BYTES, the third byte, in the three versions

std::int16_t spec_of(gen::CharacterRows const& rows)
{
    return rows.character_sheet ? rows.character_sheet->active_spec : std::int16_t{0};
}

void on_button(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_set_action_button(packet.body);
    if (!read)
        return;
    auto& rows = m.registry().get<Character>(who).rows;
    auto& bar = rows.character_action;
    gen::CharacterActionRow const wanted{
        .spec = spec_of(rows), .button = read->button, .action_id = static_cast<std::int32_t>(read->action), .action_type = read->type};
    auto const at = std::ranges::find(bar, wanted.key(), &gen::CharacterActionRow::key);
    if (read->type == client::action_type::spell)
    {
        if (read->action == 0)
        {
            if (at != bar.end())
                bar.erase(at);
            return;
        }
        if (magic(m) != nullptr && !knows(m, who, read->action))
            return;
    }
    if (at != bar.end())
        *at = wanted;
    else
        bar.push_back(wanted); // one a button: as many as its client has, for each set of talents
}

void show(MapCopy& m, entt::entity who, std::uint8_t mask)
{
    m.set(who, Field::PLAYER_FIELD_BYTES, (m.get(who, Field::PLAYER_FIELD_BYTES) & ~(0xFFU << shown_shift)) | std::uint32_t{mask} << shown_shift, m.by(who));
}

void on_bars_shown(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const mask = client::read_set_action_bar_toggles(packet.body);
    if (!mask)
        return;
    show(m, who, *mask);
    if (auto& sheet = m.registry().get<Character>(who).rows.character_sheet)
        sheet->action_bars_shown = *mask;
}

void enter(MapCopy& m, entt::entity who)
{
    if (auto const& sheet = m.registry().get<Character>(who).rows.character_sheet; sheet && sheet->action_bars_shown != 0)
        show(m, who, sheet->action_bars_shown);
}

} // namespace

void actions(Subjects& to)
{
    to.packet(Opcode::CMSG_SET_ACTION_BUTTON, &on_button);
    to.packet(Opcode::CMSG_SET_ACTIONBAR_TOGGLES, &on_bars_shown);
    to.enters(&enter);
}

} // namespace cm::map::world
