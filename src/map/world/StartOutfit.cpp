// SPDX-License-Identifier: MIT
// What a character begins with (game/items/StartOutfit.h), given once: its sheet says whether it was. That and the items are written together,
// or not at all.
#include "game/items/StartOutfit.h"

#include "map/world/Items.h"
#include "map/world/Shared.h"
#include "map/world/Travel.h"

#include <algorithm>

namespace cm::map::world
{

using namespace std::chrono_literals;
using client::Field;
namespace gen = link::msg::gen;

namespace
{

void try_again(MapCopy& m, entt::entity who, Deadline const& /*its*/)
{
    give_outfit(m, who);
}

} // namespace

void give_outfit(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Character, Inventory>(who))
        return;
    auto& shared = m.shared();
    auto& character = m.registry().get<Character>(who);
    auto& sheet = character.rows.character_sheet;
    auto const& cards = shared.tables->item_cards(shared.version);
    if ((sheet && sheet->outfit_given) || !cards || is_on_the_road(m, who))
        return;
    auto const& identity = character.identity;
    auto const listed = gamedata::start_items(shared.tables->outfits(shared.version), identity.race, identity.class_id, identity.gender);
    auto const outfit = items::start_outfit(shared.version, identity.class_id, listed, *cards);
    if (outfit.empty())
        return; // nobody knows: another time

    // Whole before it puts it on, whole after.
    bool const well = m.get(who, Field::UNIT_FIELD_HEALTH) == m.get(who, Field::UNIT_FIELD_MAXHEALTH);
    bool const rested = m.get(who, Field::UNIT_FIELD_POWER1) == m.get(who, Field::UNIT_FIELD_MAXPOWER1);
    auto const before = holdings(m, who);
    auto after = before;
    Deal deal; // what each is like
    Who const wearer{m, who};
    std::uint32_t left = 0;
    for (auto const& one : outfit)
    {
        auto gain = fresh(m, one.entry, one.count);
        if (!gain)
            continue; // it has a card: never
        items::Held like;
        like.kind = &kind_of(shared, one.entry).rules;
        auto const number = static_cast<std::uint32_t>(deal.gains.size());
        deal.gains.push_back(std::move(*gain));
        left += after.begin_with(like, one.count, number, wearer);
    }
    if (auto const applied = apply(m, who, before, after, &deal); !applied)
    {
        m.later(m.now() + 1s, who, &try_again); // no number yet for what is born
        return;
    }
    if (!sheet)
        sheet.emplace();
    sheet->outfit_given = true;
    if (sheet->ammo_entry.value_or(0) == 0)
        for (auto const& one : outfit)
            if (items::type_of(kind_of(shared, one.entry).rules) == items::Type::ammo)
            {
                sheet->ammo_entry = static_cast<std::int32_t>(one.entry);
                m.set(who, Field::PLAYER_AMMO_ID, one.entry, m.by(who));
                changed_worn(m, who);
                break;
            }
    if (well)
        m.set(who, Field::UNIT_FIELD_HEALTH, m.get(who, Field::UNIT_FIELD_MAXHEALTH), m.by(who));
    if (rested)
        m.set(who, Field::UNIT_FIELD_POWER1, m.get(who, Field::UNIT_FIELD_MAXPOWER1), m.by(who));
    shared.log.info("character {} has what it begins with: {} kinds of items", m.ref(who).guid, outfit.size());
    if (left != 0 || outfit.size() != listed.size())
        shared.log.warning("character {}: of what it begins with, {} found no room, {} kinds are not known", m.ref(who).guid, left, listed.size() - outfit.size());
}

} // namespace cm::map::world
