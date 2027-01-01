// SPDX-License-Identifier: MIT
// What its items do to a player: what it wears makes its characteristics (Stats.h), and one it uses casts its spell (Spells.h).
//
//   used up     what has charges below 0 is one of them the less with each cast that goes, and goes itself with the last: of a stack, one. Above 0, it stays when
//               none is left, and is refused then. Nothing is taken from what is refused, stopped, or fails at its end
//   bound       one that binds when it is used, when its cast begins
//   recovers    by its card: its own time and that of its category, for every item and spell of it. The client counts by itself, from the same card. A potion of
//               3.3.5a: once a fight, for its time begins when that is over (Recoveries.h)
//   refused     a consumable that would only fill what is full
#include "game/client/packets/Spells.h"
#include "game/items/Kinds.h"
#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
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
using spells::CastResult;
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
    auto what = spells.begin();
    if (client::since(link::Expansion::wotlk)) // its client names it
        what = std::ranges::find_if(spells, [&](auto const& spell) { return spell.spell == use->cast.spell; });
    else if (use->which < spells.size())
        what = spells.begin() + use->which;
    if (what == spells.end() || !used(*what))
        return refuse({Error::not_found, 0, 0});
    auto const id = held->id;
    auto const which = static_cast<std::uint8_t>(what - spells.begin());
    use->cast.spell = what->spell;
    ByItem by{.guid = guid, .kind = card->entry,
        .recovery = {.category = what->category, .spell_ms = what->cooldown_ms, .category_ms = what->category_cooldown_ms}, .socket = use->glyph,
        .which = which, .consumable = card->numbers.item_class == items::item_class::consumable};
    if (what->charges != 0)
    {
        constexpr std::int32_t last = -1;
        auto const left = charges_of(m, who, id, which);
        if (left == 0)
            return world::refuse(m, who, what->spell, use->cast.count, {CastResult::no_charges_remain});
        (left == last && what->charges < 0 ? by.used_up : by.charged) = id;
    }
    if (cast(m, who, use->cast, by) && card->numbers.bonding == binds_when_used)
        bind(m, who, id);
}

} // namespace

CastResult why_not_used(MapCopy const& m, entt::entity who, entt::entity on, gamedata::Spell const& spell, ByItem const& item)
{
    if (item.used_up != 0 && !has_item(m, who, item.used_up))
        return CastResult::item_gone;
    if (auto const id = item.used_up != 0 ? item.used_up : item.charged; id != 0 && leaves_by_mail(m, who, id))
        return CastResult::item_gone;
    if (!item.consumable)
        return CastResult::none;
    auto why = CastResult::none;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        if (spell.effect.at(i) == spell_effect::heal)
        {
            if (m.get(on, Field::UNIT_FIELD_HEALTH) < m.get(on, Field::UNIT_FIELD_MAXHEALTH))
                return CastResult::none;
            why = CastResult::already_at_full_health;
        }
        else if (spell.effect.at(i) == spell_effect::energize)
        {
            constexpr std::uint8_t last = 6;
            auto const power = static_cast<std::uint8_t>(std::clamp(spell.effect_misc_value.at(i), 0, std::int32_t{last}));
            if (power_now(m, on, power) < power_most(m, on, power))
                return CastResult::none;
            why = power == spells::power::mana ? CastResult::already_at_full_mana : CastResult::already_at_full_power;
        }
    }
    return why;
}

void item_effects(Subjects& to)
{
    to.enters(&dress); // its auras are there, its health is not yet
    to.lands(&give_outfit);
    to.dresses(&dress);
    to.packet(Opcode::CMSG_USE_ITEM, &on_use);
}

} // namespace cm::map::world
