// SPDX-License-Identifier: MIT
// The one door by which the items of a player change: Items.h.
#include "map/world/Items.h"

#include "map/world/Mail.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <map>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
namespace slot = items::slot;
using client::Field;
using items::Held;
using items::Holdings;
using items::Refusal;
using Error = items::InventoryError;
using Spot = items::Place;

namespace
{

constexpr std::int64_t bound_bit = 0x01; // ITEM_FIELD_FLAGS

OwnItem* own_by_id(Inventory& inventory, std::uint64_t id) noexcept
{
    auto const at = std::ranges::find(inventory.items, id, &OwnItem::id);
    return at == inventory.items.end() ? nullptr : &*at;
}

gen::ItemRow* row_of(gen::CharacterRows& rows, std::uint64_t id) noexcept
{
    auto const at = std::ranges::find(rows.item, static_cast<std::int64_t>(id), &gen::ItemRow::item_id);
    return at == rows.item.end() ? nullptr : &*at;
}

class Change
{
public:
    Change(MapCopy& m, entt::entity who, Holdings const& before, Holdings const& after, Deal const* deal)
        : m_map(m), m_who(who), m_before(before), m_after(after), m_was(before.items()), m_now(after.items()), m_deal(deal),
          m_rows(m.registry().get<Character>(who).rows), m_inventory(m.registry().get<Inventory>(who))
    {
    }

    cm::expected<Applied, Refusal> run()
    {
        auto& shared = m_map.shared();
        auto const not_now = cm::unexpected(Refusal{Error::not_now, 0, 0});
        if (!m_after.sound())
        {
            // A mistake in the rules: the store would refuse all that is written of this character from then on.
            shared.log.error("character {}: a move of its items that does not hold together is not done", m_map.ref(m_who).guid);
            return not_now;
        }
        std::size_t born = 0;
        for (std::size_t i = 0; i < m_now.size(); ++i)
            if (differs(i))
            {
                if (i < m_was.size() && m_was[i].shown)
                    return not_now; // another player looks at it
                m_changed.push_back(i);
                born += i >= m_was.size() && !moved(m_now[i]) ? 1 : 0;
            }
        if (m_changed.empty())
            return Applied{};
        if (shared.goods.ids.left() < born)
            return not_now;
        for (std::size_t i = 0; i < m_now.size(); ++i)
            m_ids.push_back(i < m_was.size() || m_now[i].count == 0 ? m_now[i].id
                            : moved(m_now[i])                       ? static_cast<std::uint64_t>(m_deal->gains[m_now[i].gained].like.item_id)
                                                                    : shared.goods.ids.take());
        write_rows();
        bear();
        auto out = place();
        name_places();
        erase_gone();
        m_inventory.changed = true;
        m_map.touch(m_who);
        if (m_dressed)
            changed_worn(m_map, m_who);
        return out;
    }

private:
    // The bag it is in, by its number among the items: two bags against each other leave a place its name.
    static std::ptrdiff_t bag_of(Holdings const& all, Held const& held)
    {
        auto const* const bag = held.place.bag == Spot::own ? nullptr : all.at({Spot::own, held.place.bag});
        return bag != nullptr ? bag - all.items().data() : -1;
    }
    [[nodiscard]] bool differs(std::size_t i) const
    {
        if (i >= m_was.size())
            return m_now[i].count > 0;
        return m_now[i].count != m_was[i].count || m_now[i].place != m_was[i].place || m_now[i].bound != m_was[i].bound ||
               bag_of(m_before, m_was[i]) != bag_of(m_after, m_now[i]);
    }
    [[nodiscard]] bool moved(Held const& held) const { return m_deal != nullptr && held.gained < m_deal->gains.size() && m_deal->gains[held.gained].moved; }
    [[nodiscard]] std::uint64_t id_at(Spot at) const
    {
        auto const* const held = m_after.at(at);
        return held != nullptr ? m_ids[static_cast<std::size_t>(held - m_now.data())] : 0;
    }
    [[nodiscard]] std::uint64_t bag_id(Held const& held) const { return held.place.bag == Spot::own ? 0 : id_at({Spot::own, held.place.bag}); }

    void put_row(gen::ItemRow& row, Held const& held) const
    {
        row.container = static_cast<std::int64_t>(bag_id(held));
        row.slot = held.place.slot;
        row.stack_count = static_cast<std::int32_t>(held.count);
        if (held.bound)
            row.flags |= bound_bit;
    }

    void write_rows()
    {
        for (auto const i : m_changed)
        {
            auto const& held = m_now[i];
            if (held.count == 0)
                continue; // erase_gone()
            if (i < m_was.size())
            {
                put_row(m_rows.item[i], held); // in the same order: holdings()
                continue;
            }
            auto const id = static_cast<std::int64_t>(m_ids[i]);
            gen::ItemRow row;
            if (held.split_from != Held::none)
            {
                row = m_rows.item[held.split_from];
                add_belongings(m_rows.item_spell_charge, [&](auto const& of) { return of.item_id == row.item_id; }, m_rows.item_spell_charge, id);
            }
            else if (m_deal != nullptr && held.gained < m_deal->gains.size())
            {
                auto const& gain = m_deal->gains[held.gained];
                row = gain.like;
                add_belongings(gain.enchantments, [](auto const&) { return true; }, m_rows.item_enchantment, id);
                add_belongings(gain.charges, [](auto const&) { return true; }, m_rows.item_spell_charge, id);
                add_belongings(gain.gifts, [](auto const&) { return true; }, m_rows.item_gift, id);
            }
            row.item_id = id;
            put_row(row, held);
            m_rows.item.push_back(row);
        }
    }
    template <class Row, class F>
    static void add_belongings(std::vector<Row> from, F const& its, std::vector<Row>& to, std::int64_t id) // by value: it may be the same
    {
        for (auto& of : from)
            if (its(of))
            {
                of.item_id = id;
                to.push_back(of);
            }
    }

    void bear()
    {
        auto& shared = m_map.shared();
        auto const owner = m_map.ref(m_who).guid;
        for (auto i = m_was.size(); i < m_now.size(); ++i)
        {
            if (m_now[i].count == 0)
                continue;
            auto const& row = *row_of(m_rows, m_ids[i]);
            auto item = own_item(m_rows, row, facts_of(kind_of(shared, row)), items_guid | ++shared.goods.last_guid, owner, owner);
            item.born = true;
            m_inventory.items.push_back(std::move(item));
        }
    }

    // Each at its place, its count, its bond.
    Applied place()
    {
        for (auto const i : m_changed) // the places they leave
            if (i < m_was.size() && m_was[i].placed)
            {
                auto const* const bag = m_was[i].place.bag == Spot::own ? nullptr : m_before.at({Spot::own, m_was[i].place.bag});
                m_places[{bag != nullptr ? bag->id : 0, m_was[i].place.slot}] = 0;
            }
        Applied out{{}, true};
        for (auto const i : m_changed)
        {
            auto const& held = m_now[i];
            if (held.count == 0)
                continue;
            auto const bag = bag_id(held);
            m_places[{bag, held.place.slot}] = m_ids[i];
            auto* const item = own_by_id(m_inventory, m_ids[i]);
            auto const* const in = bag != 0 ? own_by_id(m_inventory, bag) : nullptr;
            item->bag = held.place.bag == Spot::own ? 0 : held.place.bag;
            item->slot = held.place.slot;
            item->fields.set_guid(Field::ITEM_FIELD_CONTAINED, in != nullptr ? in->guid : m_map.ref(m_who).guid);
            item->fields.set(Field::ITEM_FIELD_STACK_COUNT, held.count);
            if (held.bound)
                item->fields.set(Field::ITEM_FIELD_FLAGS, item->fields.get(Field::ITEM_FIELD_FLAGS) | static_cast<std::uint32_t>(bound_bit));
            if (m_deal == nullptr)
                continue;
            if (i >= m_was.size())
                out.got.push_back({held.gained, m_ids[i], held.place, held.count, true});
            else if (held.count > m_was[i].count)
            {
                auto const gain = std::ranges::find(m_deal->gains, static_cast<std::int32_t>(held.kind->entry), [](Deal::Gain const& g) { return g.like.entry; });
                out.got.push_back({static_cast<std::uint32_t>(gain - m_deal->gains.begin()), m_ids[i], held.place, held.count - m_was[i].count, false});
            }
        }
        return out;
    }

    // The fields of the player, and of its bags, that say what is where.
    void name_places()
    {
        for (auto const& [where, id] : m_places)
        {
            auto const& [bag, at] = where;
            auto const* const item = id != 0 ? own_by_id(m_inventory, id) : nullptr;
            auto const guid = item != nullptr ? item->guid : 0;
            if (bag != 0)
            {
                if (auto* const in = own_by_id(m_inventory, bag))
                    in->fields.set_guid(Field::CONTAINER_FIELD_SLOT_1, guid, static_cast<std::uint16_t>(2 * at));
                continue;
            }
            if (auto const field = slot_field(at))
                m_map.set_guid(m_who, field->name, guid, m_map.by(m_who), field->offset);
            show_worn(m_map, m_who, at, item);
            if (at < slot::bag_end)
            {
                note_outfit(m_map, m_who, at, item);
                m_dressed = true;
            }
        }
    }

    // The last thing: the rows are in the order of the items until then.
    void erase_gone()
    {
        for (auto const i : m_changed)
        {
            if (m_now[i].count != 0)
                continue;
            auto const its = [id = static_cast<std::int64_t>(m_now[i].id)](auto const& row) { return row.item_id == id; };
            std::erase_if(m_rows.item, its);
            std::erase_if(m_rows.item_enchantment, its);
            std::erase_if(m_rows.item_spell_charge, its);
            std::erase_if(m_rows.item_gift, its);
            std::erase_if(m_rows.item_loot, its);
            auto const at = std::ranges::find(m_inventory.items, m_now[i].id, &OwnItem::id);
            if (at == m_inventory.items.end())
                continue;
            if (!at->born) // else its client never heard of it
                m_inventory.gone.push_back(at->guid);
            m_inventory.items.erase(at);
        }
    }

    MapCopy& m_map;
    entt::entity m_who;
    Holdings const& m_before;
    Holdings const& m_after;
    std::span<const Held> m_was;
    std::span<const Held> m_now;
    Deal const* m_deal;
    gen::CharacterRows& m_rows;
    Inventory& m_inventory;
    std::vector<std::size_t> m_changed;
    std::vector<std::uint64_t> m_ids; // of each of m_now
    std::map<std::pair<std::uint64_t, std::uint8_t>, std::uint64_t> m_places; // the bag (0: none) and the slot: what is there now
    bool m_dressed = false;
};

} // namespace

void note_outfit(MapCopy& m, entt::entity who, std::uint8_t where, OwnItem const* item)
{
    auto& rows = m.registry().get<Character>(who).rows;
    std::erase_if(rows.character_outfit, [&](gen::CharacterOutfitRow const& row) { return row.equip_slot == where; });
    if (item == nullptr)
        return;
    auto const& kind = kind_of(m.shared(), item->fields.get(Field::OBJECT_FIELD_ENTRY));
    if (!kind.known)
        return;
    gen::CharacterOutfitRow const row{.equip_slot = where, .display_id = static_cast<std::int32_t>(kind.display), .inventory_type = kind.rules.inventory_type, .enchant_visual = 0};
    rows.character_outfit.insert(std::ranges::upper_bound(rows.character_outfit, row.equip_slot, {}, &gen::CharacterOutfitRow::equip_slot), row);
}

std::int32_t charges_of(MapCopy const& m, entt::entity who, std::uint64_t item, std::uint8_t which)
{
    auto const& all = m.registry().get<Inventory>(who).items;
    auto const its = std::ranges::find(all, item, &OwnItem::id);
    return its == all.end() ? 0 : static_cast<std::int32_t>(its->fields.get(Field::ITEM_FIELD_SPELL_CHARGES, which));
}

void spend_a_charge_of(MapCopy& m, entt::entity who, std::uint64_t item, std::uint8_t which)
{
    auto& inventory = m.registry().get<Inventory>(who);
    auto* const its = own_by_id(inventory, item);
    auto const now = charges_of(m, who, item, which);
    if (its == nullptr || now == 0)
        return;
    auto const left = now > 0 ? now - 1 : now + 1;
    its->fields.set(Field::ITEM_FIELD_SPELL_CHARGES, static_cast<std::uint32_t>(left), which);
    auto& rows = m.registry().get<Character>(who).rows.item_spell_charge;
    gen::ItemSpellChargeRow const row{.item_id = static_cast<std::int64_t>(item), .spell_index = which, .charges = left};
    auto const at = std::ranges::find_if(rows, [&](auto const& one) { return one.item_id == row.item_id && one.spell_index == row.spell_index; });
    if (at == rows.end())
        rows.push_back(row);
    else
        *at = row;
    inventory.changed = true;
    m.touch(who);
}

void bind(MapCopy& m, entt::entity who, std::uint64_t item)
{
    auto& inventory = m.registry().get<Inventory>(who);
    auto* const its = own_by_id(inventory, item);
    auto* const row = row_of(m.registry().get<Character>(who).rows, item);
    if (its == nullptr || row == nullptr || (row->flags & bound_bit) != 0)
        return;
    row->flags |= bound_bit;
    its->fields.set(Field::ITEM_FIELD_FLAGS, its->fields.get(Field::ITEM_FIELD_FLAGS) | static_cast<std::uint32_t>(bound_bit));
    inventory.changed = true;
    m.touch(who);
}

cm::expected<Applied, Refusal> apply(MapCopy& m, entt::entity who, Holdings const& before, Holdings const& after, Deal const* deal)
{
    if (is_at_the_post(m, who))
        return cm::unexpected(Refusal{Error::not_now, 0, 0});
    return Change{m, who, before, after, deal}.run();
}

} // namespace cm::map::world
