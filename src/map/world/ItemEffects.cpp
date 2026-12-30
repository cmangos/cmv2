// SPDX-License-Identifier: MIT
// What its items do to a player: what it wears makes its characteristics (Stats.h), and one it uses casts its spell (Spells.h).
//
// An item is used when its spell is one that is done here and nothing of the item goes with it: no charge, no bond. A glyph alone
// goes with its cast. All the others are refused.
#include "game/client/packets/Spells.h"
#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Effects.h"
#include "map/world/Items.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"

#include <algorithm>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using items::Refusal;
using Error = items::InventoryError;
using Spot = items::Place;

namespace
{

constexpr std::uint32_t when_used = 0; // of a spell of an item; 1: while it is worn, 2: on a hit
constexpr std::uint32_t when_used_at_once = 5;
constexpr std::uint8_t binds_when_used = 3;

void dress(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Character, Inventory>(who))
        return;
    auto const its = worn(m, who);
    recompute(m, who, {.items = its.items, .ammunition = its.ammunition});
}

void on_use(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto use = client::read_use_item(packet.body);
    if (!use)
        return;
    auto const& shared = m.shared();
    auto const all = holdings(m, who);
    auto const* const held = all.at({use->bag, use->slot});
    auto const guid = guid_of(m, who, held);
    auto const refuse = [&](Refusal const& why) { tell_refusal(m, who, why, guid); };
    if (guid == 0 || (client::since(link::Expansion::tbc) && guid != use->item))
        return refuse({Error::not_found, 0, 0});
    auto const& cards = shared.tables->item_cards(shared.version);
    auto const card = cards ? cards->find(held->kind->entry) : std::nullopt;
    if (!card)
        return refuse({Error::not_now, 0, 0});
    if (auto const may = all.may_use({use->bag, use->slot}, Who{m, who}); !may)
        return refuse(may.error());

    auto const& spells = card->numbers.spells;
    auto const used = [](auto const& spell) { return spell.spell != 0 && (spell.trigger == when_used || spell.trigger == when_used_at_once); };
    auto const* what = &spells.at(0);
    if (client::since(link::Expansion::wotlk)) // its client names it
        what = std::ranges::find_if(spells, [&](auto const& spell) { return spell.spell == use->cast.spell; });
    else if (use->which < spells.size())
        what = &spells.at(use->which);
    if (what == spells.end() || !used(*what))
        return refuse({Error::not_found, 0, 0});
    auto const* const spell = spell_of(m, what->spell);
    constexpr std::int32_t goes_with_it = -1; // charges
    bool const glyph = spell != nullptr && what->charges == goes_with_it && spells::has_effect(*spell, spell_effect::glyph);
    if ((what->charges != 0 && !glyph) || card->numbers.bonding == binds_when_used)
        return refuse({Error::not_now, 0, 0}); // it would have to be used up, or bound: not done yet
    use->cast.spell = what->spell;
    cast(m, who, use->cast, ByItem{.guid = guid, .kind = card->entry,
        .recovery = {.category = what->category, .spell_ms = what->cooldown_ms, .category_ms = what->category_cooldown_ms},
        .socket = use->glyph, .used_up = glyph ? held->id : 0});
}

} // namespace

void item_effects(Subjects& to)
{
    to.enters(&dress); // its auras are there, its health is not yet
    to.lands(&give_outfit);
    to.dresses(&dress);
    to.packet(Opcode::CMSG_USE_ITEM, &on_use);
}

} // namespace cm::map::world
