// SPDX-License-Identifier: MIT
#include "game/items/Holdings.h"

#include <algorithm>
#include <utility>

namespace cm::items
{

using Error = InventoryError;

namespace
{

constexpr std::uint8_t quiver_pouch = 3;

constexpr std::uint8_t bind_picked_up = 1;
constexpr std::uint8_t bind_equipped = 2;
constexpr std::uint8_t bind_quest = 4;

constexpr std::uint32_t flag_no_destroy = 0x20;
constexpr std::uint32_t flag_unique_worn = 0x80000;

// The families of bags (a mask: Items.h of cm/client/packets).
constexpr std::uint32_t family_keys = 0x100;
constexpr std::uint32_t family_tokens = 0x2000;

// The skill line a weapon or a piece of armour asks to be worn with at all, 0: none (a fist weapon's
// own line, not the unarmed one it strikes with).
std::uint32_t worn_skill(ItemKind const& kind) noexcept
{
    static constexpr std::array<std::uint16_t, 21> weapons{44, 172, 45, 46,  54, 160, 229, 43,  55,  0,  136,
                                                           0,  0,   473, 0, 173, 176, 0,   226, 228, 356};
    static constexpr std::array<std::uint16_t, 7> armours{0, 415, 414, 413, 293, 0, 433};
    if (kind.item_class == item_class::weapon && kind.item_subclass < weapons.size())
        return weapons[kind.item_subclass];
    if (kind.item_class == item_class::armor && kind.item_subclass < armours.size())
        return armours[kind.item_subclass];
    return 0;
}

// In a fight, only what is in the hands may change.
bool changes_in_combat(ItemKind const& kind) noexcept
{
    auto const type = type_of(kind);
    return type == Type::relic || type == Type::shield || type == Type::held ||
           kind.item_class == item_class::weapon || kind.item_class == item_class::projectile;
}

cm::unexpected<Refusal> refuse(Error error, std::uint8_t bag = 0, std::uint32_t detail = 0)
{
    return cm::unexpected(Refusal{error, bag, detail});
}

} // namespace

WornSlots worn_slots(ItemKind const& kind, std::uint8_t class_id, bool dual_wield, bool titan_grip) noexcept
{
    WornSlots out;
    auto const add = [&](std::uint8_t s) { out.slots[out.count++] = s; };
    switch (type_of(kind))
    {
    case Type::head: add(slot::head); break;
    case Type::neck: add(slot::neck); break;
    case Type::shoulders: add(slot::shoulders); break;
    case Type::body: add(slot::body); break;
    case Type::chest:
    case Type::robe: add(slot::chest); break;
    case Type::waist: add(slot::waist); break;
    case Type::legs: add(slot::legs); break;
    case Type::feet: add(slot::feet); break;
    case Type::wrists: add(slot::wrists); break;
    case Type::hands: add(slot::hands); break;
    case Type::finger: add(slot::finger_1); add(slot::finger_2); break;
    case Type::trinket: add(slot::trinket_1); add(slot::trinket_2); break;
    case Type::cloak: add(slot::back); break;
    case Type::weapon:
        add(slot::main_hand);
        if (dual_wield)
            add(slot::off_hand);
        break;
    case Type::two_hand:
        add(slot::main_hand);
        if (titan_grip)
            add(slot::off_hand);
        break;
    case Type::main_hand: add(slot::main_hand); break;
    case Type::shield:
    case Type::off_hand:
    case Type::held: add(slot::off_hand); break;
    case Type::ranged:
    case Type::thrown:
    case Type::ranged_right: add(slot::ranged); break;
    case Type::tabard: add(slot::tabard); break;
    case Type::bag:
        for (auto s = slot::bag_start; s < slot::bag_end; ++s)
            add(s);
        break;
    case Type::relic:
        // A libram, an idol, a totem, a sigil: its class's alone.
        if ((kind.item_subclass == 7 && class_id == 2) || (kind.item_subclass == 8 && class_id == 11) ||
            (kind.item_subclass == 9 && class_id == 7) || (kind.item_subclass == 10 && class_id == 6))
            add(slot::ranged);
        break;
    default: break; // the ammunition too: it is chosen, not worn
    }
    return out;
}

bool goes_in_bag(ItemKind const& kind, ItemKind const& bag) noexcept
{
    if (bag.item_class == item_class::quiver)
        return (bag.item_subclass == 2 && (kind.bag_family & 0x1) != 0) ||
               (bag.item_subclass == quiver_pouch && (kind.bag_family & 0x2) != 0);
    if (bag.item_class != item_class::container)
        return false;
    // By the subclass of the bag: any, soul shards, herbs, enchanting, engineering, gems, mining, leatherworking,
    // inscription.
    static constexpr std::array<std::uint32_t, 9> families{0, 0x4, 0x20, 0x40, 0x80, 0x200, 0x400, 0x8, 0x10};
    if (bag.item_subclass == 0)
        return true;
    return bag.item_subclass < families.size() && (kind.bag_family & families[bag.item_subclass]) != 0;
}

// ---- where things are ------------------------------------------------------------------------------------------------

Holdings::Holdings(link::Expansion expansion) noexcept : m_expansion{expansion}
{
    m_own.fill(empty);
    for (auto& bag : m_in)
        bag.fill(empty);
    if (expansion == link::Expansion::classic)
    {
        m_bank = {39, 63};
        m_bank_bags = {63, 69};
        m_keys = {81, 97};
    }
    else
    {
        m_bank = {39, 67};
        m_bank_bags = {67, 74};
        m_keys = {86, 118};
        if (expansion == link::Expansion::wotlk)
            m_tokens = {118, 150};
    }
}

int Holdings::bag_number(std::uint8_t s) const noexcept
{
    if (s >= slot::bag_start && s < slot::bag_end)
        return s - slot::bag_start;
    return m_bank_bags.has(s) ? 4 + s - m_bank_bags.first : -1;
}

std::int16_t const* Holdings::cell(Place place) const noexcept
{
    if (place.bag == Place::own)
    {
        auto const s = place.slot;
        bool const there = s < slot::backpack_end || m_bank.has(s) || m_bank_bags.has(s) || m_keys.has(s) ||
                           m_tokens.has(s);
        return there ? &m_own[s] : nullptr;
    }
    auto const n = bag_number(place.bag);
    return n >= 0 && place.slot < bag_places ? &m_in[static_cast<std::size_t>(n)][place.slot] : nullptr;
}

std::int16_t* Holdings::cell(Place place) noexcept
{
    return const_cast<std::int16_t*>(std::as_const(*this).cell(place));
}

std::int16_t Holdings::index_at(Place place) const noexcept
{
    auto const* at = cell(place);
    return at ? *at : empty;
}

Held const* Holdings::at(Place place) const noexcept
{
    auto const i = index_at(place);
    return i == empty ? nullptr : &m_items[static_cast<std::size_t>(i)];
}

ItemKind const* Holdings::bag_kind(std::uint8_t bag) const noexcept
{
    auto const* held = bag_number(bag) >= 0 ? at({Place::own, bag}) : nullptr;
    return held && held->kind->bag() ? held->kind : nullptr;
}

bool Holdings::valid(Place place) const noexcept
{
    if (place.bag == Place::anywhere)
        return place.slot == Place::any;
    if (place.bag == Place::own)
        return place.slot == Place::any || cell(place) != nullptr;
    auto const* bag = bag_kind(place.bag);
    return bag && (place.slot == Place::any || place.slot < bag->container_slots);
}

bool Holdings::bag_slot(Place place) const noexcept
{
    return place.bag == Place::own && bag_number(place.slot) >= 0;
}

bool Holdings::worn(Place place) const noexcept
{
    return place.bag == Place::own && (place.slot < slot::equipment_end || bag_number(place.slot) >= 0);
}

bool Holdings::of_bank(Place place) const noexcept
{
    return place.bag == Place::own ? m_bank.has(place.slot) || m_bank_bags.has(place.slot)
                                   : m_bank_bags.has(place.bag);
}

std::uint32_t Holdings::count_of(std::uint32_t entry) const noexcept
{
    std::uint64_t count = 0;
    for (auto const& item : m_items)
        if (item.kind->entry == entry)
            count += item.count;
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(count, 0xFFFFFFFF));
}

void Holdings::add(Held item)
{
    auto* to = item.placed ? cell(item.place) : nullptr;
    item.placed = to != nullptr && *to == empty;
    if (item.placed)
        *to = static_cast<std::int16_t>(m_items.size());
    m_items.push_back(item);
}

bool Holdings::filled(Held const& item) const noexcept
{
    if (!item.kind->bag())
        return false;
    auto const some = [](Contents const& contents) {
        return std::ranges::any_of(contents, [](std::int16_t i) { return i != empty; });
    };
    auto const i = static_cast<std::size_t>(&item - m_items.data());
    for (auto const& carried : m_carried)
        if (carried.bag == i)
            return some(carried.contents);
    return item.placed && bag_slot(item.place) &&
           some(m_in[static_cast<std::size_t>(bag_number(item.place.slot))]);
}

bool Holdings::two_handed_in_main(Wearer const& who) const noexcept
{
    auto const* main = at({Place::own, slot::main_hand});
    return main && type_of(*main->kind) == Type::two_hand && !who.titan_grip;
}

// Out of its place, what is in it (a bag) with it.
void Holdings::lift(std::size_t i) noexcept
{
    auto& item = m_items[i];
    if (bag_slot(item.place))
    {
        auto& contents = m_in[static_cast<std::size_t>(bag_number(item.place.slot))];
        if (filled(item))
            m_carried.push_back({i, contents});
        contents.fill(empty);
    }
    if (auto* from = cell(item.place); from && *from == static_cast<std::int16_t>(i))
        *from = empty;
    item.place = {Place::anywhere, Place::any};
}

void Holdings::put(std::size_t i, Place place) noexcept
{
    auto& item = m_items[i];
    *cell(place) = static_cast<std::int16_t>(i);
    item.place = place;
    item.placed = true;
    if (bag_slot(place))
        if (auto const it = std::ranges::find(m_carried, i, &Carried::bag); it != m_carried.end())
        {
            m_in[static_cast<std::size_t>(bag_number(place.slot))] = it->contents;
            for (auto const in : it->contents)
                if (in != empty)
                    m_items[static_cast<std::size_t>(in)].place.bag = place.slot;
            m_carried.erase(it);
        }
    auto const bonding = item.kind->bonding;
    if (bonding == bind_picked_up || bonding == bind_quest || (bonding == bind_equipped && worn(place)))
        item.bound = true;
}

bool Holdings::merges(Held const& from, Held const& into) const noexcept
{
    return from.kind == into.kind && !from.kind->bag() && !from.single && !into.single && !from.fixed && !from.shown && !into.shown &&
           into.count < into.kind->stack;
}

void Holdings::merge(std::size_t from, std::size_t into, std::uint32_t count) noexcept
{
    auto& a = m_items[from];
    auto& b = m_items[into];
    a.count -= count;
    b.count += count;
    b.bound |= a.bound || b.kind->bonding == bind_picked_up || b.kind->bonding == bind_quest;
}

// ---- may it ----------------------------------------------------------------------------------------------------------

Checked Holdings::may_name(Place from, Place to, Wearer const& who) const
{
    if (from.slot == Place::any || !valid(from))
        return refuse(Error::not_found);
    if (!valid(to))
        return refuse(Error::wrong_slot);
    if ((of_bank(from) || of_bank(to)) && !who.at_bank)
        return refuse(Error::far_from_bank);
    if (to.bag == Place::own && m_bank_bags.has(to.slot) && to.slot - m_bank_bags.first >= who.bank_bag_slots)
        return refuse(Error::bank_slot_not_bought);
    return {};
}

Checked Holdings::may_leave(Held const& item, Wearer const& who) const
{
    if (who.stunned)
        return refuse(Error::stunned);
    if (who.in_combat && !changes_in_combat(*item.kind))
        return refuse(Error::not_in_combat);
    return {};
}

Checked Holdings::may_wear(ItemKind const& kind, Wearer const& who) const
{
    auto const in = [](std::int32_t mask, std::uint8_t n) {
        return n > 0 && n <= 32 && ((static_cast<std::uint32_t>(mask) >> (n - 1)) & 1U) != 0;
    };
    if (!in(kind.class_mask, who.class_id) || !in(kind.race_mask, who.race) ||
        (kind.team != 0 && kind.team != 3 && kind.team != who.team))
        return refuse(Error::never);
    if (kind.required_skill != 0)
    {
        auto const has = who.skill(kind.required_skill);
        if (has == 0)
            return refuse(Error::proficiency);
        if (has < kind.required_skill_rank)
            return refuse(Error::skill);
    }
    if (kind.required_spell != 0 && !who.knows(kind.required_spell))
        return refuse(Error::proficiency);
    if (who.level < kind.required_level)
        return refuse(Error::level, 0, kind.required_level);
    if (m_expansion == link::Expansion::classic && who.honor_rank < kind.required_honor_rank)
        return refuse(Error::rank);
    if (auto const line = worn_skill(kind); line != 0 && who.skill(line) == 0)
        return refuse(Error::proficiency);
    if (kind.required_faction != 0 && who.faction_rank(kind.required_faction) < kind.required_faction_rank)
        return refuse(Error::reputation);
    return {};
}

Checked Holdings::may_equip(std::size_t i, std::uint8_t s, Wearer const& who, bool freeing) const
{
    auto const& item = m_items[i];
    auto const& kind = *item.kind;
    if (auto const leaves = may_leave(item, who); !leaves)
        return leaves;
    if (who.busy)
        return refuse(Error::not_now);
    auto const type = type_of(kind);
    auto const slots = worn_slots(kind, who.class_id, true, who.titan_grip);
    bool const goes = m_bank_bags.has(s) ? type == Type::bag
                                         : std::ranges::find(slots.slots.begin(), slots.slots.begin() + slots.count, s) !=
                                               slots.slots.begin() + slots.count;
    if (!goes || (type == Type::bag && !kind.bag()))
        return refuse(Error::wrong_slot);
    if (auto const may = may_wear(kind, who); !may)
        return may;
    if ((kind.flags & flag_unique_worn) != 0)
        for (std::uint8_t other = 0; other < slot::equipment_end; ++other)
            if (auto const* held = at({Place::own, other}); held && held->kind == item.kind)
                return refuse(m_expansion == link::Expansion::classic ? Error::not_equippable : Error::unique_worn);
    if (kind.item_class == item_class::quiver && !m_bank_bags.has(s))
        for (auto other = slot::bag_start; other < slot::bag_end; ++other)
            if (auto const* bag = bag_kind(other); bag && other != s && bag->item_class == item_class::quiver)
                return refuse(bag->item_subclass == quiver_pouch ? Error::one_pouch : Error::one_quiver);
    if (s == slot::off_hand)
    {
        if ((type == Type::weapon || type == Type::off_hand || type == Type::two_hand) && !who.dual_wield)
            return refuse(Error::dual_wield);
        if (two_handed_in_main(who))
            return refuse(Error::two_handed);
    }
    if (s == slot::main_hand && type == Type::two_hand && !who.titan_grip && !freeing &&
        at({Place::own, slot::off_hand}))
        return refuse(Error::no_free_slot);
    return {};
}

Checked Holdings::fits(ItemKind const& kind, Place place) const
{
    if (place.bag == Place::own)
    {
        if ((m_keys.has(place.slot) && (kind.bag_family & family_keys) == 0) ||
            (m_tokens.has(place.slot) && (kind.bag_family & family_tokens) == 0))
            return refuse(Error::wrong_bag, place.bag);
        return {};
    }
    auto const* bag = bag_kind(place.bag);
    if (!bag || !goes_in_bag(kind, *bag))
        return refuse(Error::wrong_bag, place.bag);
    return {};
}

// ---- putting ---------------------------------------------------------------------------------------------------------

Checked Holdings::place_at(std::size_t i, Place to, Wearer const& who)
{
    auto const& item = m_items[i];
    if (worn(to))
    {
        if (auto const may = may_equip(i, to.slot, who, false); !may)
            return may;
    }
    else
    {
        if (filled(item) || (item.fixed && to.bag != Place::own))
            return refuse(Error::bag_in_bag, to.bag);
        if (auto const goes = fits(*item.kind, to); !goes)
            return goes;
    }
    put(i, to);
    return {};
}

void Holdings::fill(std::size_t i, std::uint8_t bag, Range slots, std::uint32_t apart) noexcept
{
    if (m_items[i].kind->stack < 2)
        return;
    for (unsigned s = slots.first; s < slots.end && m_items[i].count > 0; ++s)
    {
        auto const at = index_at({bag, static_cast<std::uint8_t>(s)});
        if (at == empty || static_cast<std::uint32_t>(at) == apart)
            continue;
        auto const into = static_cast<std::size_t>(at);
        if (merges(m_items[i], m_items[into]))
            merge(i, into, std::min(m_items[i].count, m_items[into].kind->stack - m_items[into].count));
    }
}

void Holdings::fill_own(std::size_t i, std::uint32_t apart) noexcept
{
    fill(i, Place::own, m_keys, apart);
    fill(i, Place::own, m_tokens, apart);
    fill(i, Place::own, {slot::backpack_start, slot::backpack_end}, apart);
}

bool Holdings::free_in(std::uint8_t bag, Range slots, Place& found) const noexcept
{
    for (unsigned s = slots.first; s < slots.end; ++s)
        if (index_at({bag, static_cast<std::uint8_t>(s)}) == empty)
        {
            found = {bag, static_cast<std::uint8_t>(s)};
            return true;
        }
    return false;
}

bool Holdings::free_ring(ItemKind const& kind, Place& found) const noexcept
{
    return ((kind.bag_family & family_keys) != 0 && free_in(Place::own, m_keys, found)) ||
           ((kind.bag_family & family_tokens) != 0 && free_in(Place::own, m_tokens, found));
}

Checked Holdings::store_in(std::size_t i, std::uint8_t bag, std::uint32_t apart)
{
    Range inside{slot::backpack_start, slot::backpack_end};
    if (bag == Place::own)
        fill_own(i, apart);
    else
    {
        if (auto const goes = fits(*m_items[i].kind, {bag, 0}); !goes)
            return goes;
        inside = {0, bag_kind(bag)->container_slots};
        fill(i, bag, inside, apart);
    }
    if (m_items[i].count == 0)
        return {};
    Place found;
    if (!(bag == Place::own && free_ring(*m_items[i].kind, found)) && !free_in(bag, inside, found))
        return refuse(Error::bag_full);
    if (filled(m_items[i]) || (m_items[i].fixed && bag != Place::own))
        return refuse(Error::bag_in_bag);
    put(i, found);
    return {};
}

Holdings::Bags Holdings::bags_for(ItemKind const& kind, Range slots) const noexcept
{
    Bags out;
    for (bool const plain : {false, true})
    {
        for (auto s = slots.first; s < slots.end && out.count < out.slots.size(); ++s)
            if (auto const* bag = bag_kind(s);
                bag && (bag->item_class == item_class::container && bag->item_subclass == 0) == plain && goes_in_bag(kind, *bag))
                out.slots[out.count++] = s;
        if (!plain)
            out.special = out.count;
    }
    return out;
}

bool Holdings::free_bag(Bags const& bags, std::size_t from, std::size_t to, Place& found) const noexcept
{
    for (auto n = from; n < to; ++n)
        if (free_in(bags.slots[n], {0, bag_kind(bags.slots[n])->container_slots}, found))
            return true;
    return false;
}

Checked Holdings::store_anywhere(std::size_t i, std::uint32_t apart)
{
    auto const& kind = *m_items[i].kind;
    auto const bags = bags_for(kind, {slot::bag_start, slot::bag_end});
    fill_own(i, apart);
    for (std::size_t n = 0; n < bags.count; ++n)
        fill(i, bags.slots[n], {0, bag_kind(bags.slots[n])->container_slots}, apart);
    if (m_items[i].count == 0)
        return {};
    Place found;
    bool const own_only = m_items[i].fixed;
    if (!free_ring(kind, found) && !(!own_only && free_bag(bags, 0, bags.special, found)) &&
        !free_in(Place::own, {slot::backpack_start, slot::backpack_end}, found) &&
        !(!own_only && free_bag(bags, bags.special, bags.count, found)))
        return refuse(Error::full);
    if (filled(m_items[i]))
        return refuse(Error::bag_in_bag);
    put(i, found);
    return {};
}

Checked Holdings::exchange(std::size_t full, std::size_t with)
{
    auto const& to = *m_items[with].kind;
    auto const it = std::ranges::find(m_carried, full, &Carried::bag);
    if (it == m_carried.end())
        return {};
    Contents contents;
    contents.fill(empty);
    std::size_t next = 0;
    for (auto const in : it->contents)
    {
        if (in == empty)
            continue;
        if (!goes_in_bag(*m_items[static_cast<std::size_t>(in)].kind, to))
            return refuse(Error::bag_in_bag);
        if (next >= to.container_slots)
            return refuse(Error::cannot_swap);
        contents[next] = in;
        m_items[static_cast<std::size_t>(in)].place.slot = static_cast<std::uint8_t>(next++);
    }
    it->bag = with;
    it->contents = contents;
    return {};
}

// ---- the requests ----------------------------------------------------------------------------------------------------

Checked Holdings::swap(Place from, Place to, Wearer const& who)
{
    if (auto const may = may_name(from, to, who); !may)
        return may;
    if (to.bag == Place::anywhere || to.slot == Place::any)
        return refuse(Error::wrong_slot);
    if (from == to)
        return {};
    auto const a = index_at(from);
    auto const b = index_at(to);
    if (a == empty)
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    auto const moved = static_cast<std::size_t>(a);
    auto const other = static_cast<std::size_t>(b == empty ? 0 : b);
    if (worn(from))
        if (auto const may = may_leave(m_items[moved], who); !may)
            return may;
    if (worn(to) && b != empty)
        if (auto const may = may_leave(m_items[other], who); !may)
            return may;
    // A bag never goes into itself, nor against what it holds.
    if ((bag_slot(from) && from.slot == to.bag) || (bag_slot(to) && to.slot == from.bag))
        return refuse(Error::bag_in_bag, to.bag);

    if (b == empty)
    {
        lift(moved);
        return place_at(moved, to, who);
    }
    if (merges(m_items[moved], m_items[other]))
    {
        // The rest stays where it was.
        merge(moved, other, std::min(m_items[moved].count, m_items[other].kind->stack - m_items[other].count));
        if (m_items[moved].count == 0)
            lift(moved);
        return {};
    }
    lift(moved);
    lift(other);
    // A full bag out of its slot, against an empty one: what it holds goes in the other.
    if (m_items[moved].kind->bag() && m_items[other].kind->bag())
    {
        bool const out = filled(m_items[moved]) && !bag_slot(to);
        bool const in = filled(m_items[other]) && !bag_slot(from);
        if (out && bag_slot(from) && !filled(m_items[other]))
        {
            if (auto const done = exchange(moved, other); !done)
                return done;
        }
        else if (in && bag_slot(to) && !filled(m_items[moved]))
        {
            if (auto const done = exchange(other, moved); !done)
                return done;
        }
    }
    if (auto const placed = place_at(moved, to, who); !placed)
        return placed;
    return place_at(other, from, who);
}

Checked Holdings::equip(Place from, Wearer const& who)
{
    if (auto const may = may_name(from, {Place::own, Place::any}, who); !may)
        return may;
    auto const index = index_at(from);
    if (index == empty)
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    auto const a = static_cast<std::size_t>(index);
    auto const& kind = *m_items[a].kind;
    auto const slots = worn_slots(kind, who.class_id, who.dual_wield, who.titan_grip);
    if (slots.count == 0)
        return refuse(Error::not_equippable);
    std::uint8_t goes = Place::any;
    for (std::size_t n = 0; n < slots.count && goes == Place::any; ++n)
    {
        auto const s = slots.slots[n];
        // The off hand is not free beside a two-handed weapon held in both.
        bool const kept = s == slot::off_hand && n > 0 && two_handed_in_main(who);
        if (!kept && index_at({Place::own, s}) == empty)
            goes = s;
    }
    if (goes == Place::any)
    {
        if (type_of(kind) == Type::bag)
            return refuse(Error::no_bag_slot);
        goes = slots.slots[0];
    }
    Place const to{Place::own, goes};
    if (to == from)
        return {};
    if (worn(from))
        if (auto const may = may_leave(m_items[a], who); !may)
            return may;
    auto const taken = index_at(to);
    if (taken != empty)
    {
        if (auto const may = may_leave(m_items[static_cast<std::size_t>(taken)], who); !may)
            return may;
        lift(static_cast<std::size_t>(taken));
    }
    lift(a);
    if (auto const may = may_equip(a, goes, who, true); !may)
        return may;
    auto const beside = goes == slot::main_hand && type_of(kind) == Type::two_hand && !who.titan_grip
                            ? index_at({Place::own, slot::off_hand})
                            : empty;
    if (beside != empty)
        lift(static_cast<std::size_t>(beside));
    put(a, to);

    // What leaves the hands: where the item was, else in the same bag, else anywhere.
    if (taken != empty)
    {
        auto const b = static_cast<std::size_t>(taken);
        if (worn(from))
        {
            if (auto const placed = place_at(b, from, who); !placed)
                return refuse(Error::cannot_swap);
        }
        else if (!place_at(b, from, who) && !store_in(b, from.bag) && !store_anywhere(b))
            return refuse(Error::cannot_swap);
    }
    if (beside != empty)
    {
        auto const c = static_cast<std::size_t>(beside);
        if (!store_in(c, from.bag) && !store_anywhere(c))
            return refuse(Error::cannot_swap);
    }
    return {};
}

Checked Holdings::store(Place from, std::uint8_t bag, Wearer const& who)
{
    if (auto const may = may_name(from, {bag, Place::any}, who); !may)
        return may;
    auto const index = index_at(from);
    if (index == empty)
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    auto const i = static_cast<std::size_t>(index);
    if (worn(from))
        if (auto const may = may_leave(m_items[i], who); !may)
            return may;
    if (bag_slot(from) && from.slot == bag)
        return refuse(Error::bag_in_bag);
    lift(i);
    return bag == Place::anywhere ? store_anywhere(i) : store_in(i, bag);
}

Checked Holdings::split(Place from, Place to, std::uint32_t count, Wearer const& who)
{
    if (auto const may = may_name(from, to, who); !may)
        return may;
    auto const index = index_at(from);
    if (index == empty)
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    auto const a = static_cast<std::size_t>(index);
    if (count == 0 || count == m_items[a].count)
        return refuse(Error::cannot_split);
    if (count > m_items[a].count)
        return refuse(Error::split_too_many);
    if (from == to)
        return refuse(Error::cannot_split);

    auto part = m_items[a];
    part.id = 0;
    part.count = count;
    part.place = {Place::anywhere, Place::any};
    part.fixed = false;
    part.shown = false;
    part.split_from = static_cast<std::uint32_t>(a);
    m_items[a].count -= count;
    auto const n = m_items.size();
    m_items.push_back(part);
    if (to.bag == Place::anywhere)
        return store_anywhere(n, static_cast<std::uint32_t>(a));
    if (to.slot == Place::any)
        return store_in(n, to.bag, static_cast<std::uint32_t>(a));
    auto const there = index_at(to);
    if (there == empty)
        return place_at(n, to, who);
    auto const b = static_cast<std::size_t>(there);
    if (!merges(m_items[n], m_items[b]))
        return refuse(Error::cannot_stack);
    merge(n, b, std::min(count, m_items[b].kind->stack - m_items[b].count));
    m_items[a].count += m_items[n].count; // what did not fit stays
    m_items[n].count = 0;
    return {};
}

Checked Holdings::destroy(Place from, std::uint32_t count, Wearer const& who)
{
    if (auto const may = may_name(from, {Place::own, Place::any}, who); !may)
        return may;
    auto const index = index_at(from);
    if (index == empty)
        return refuse(Error::not_found);
    auto const i = static_cast<std::size_t>(index);
    if (worn(from))
        if (auto const may = may_leave(m_items[i], who); !may)
            return may;
    if ((m_items[i].kind->flags & flag_no_destroy) != 0)
        return refuse(Error::not_destroyable);
    if (filled(m_items[i]))
        return refuse(Error::not_empty);
    if (count != 0 && count < m_items[i].count)
    {
        m_items[i].count -= count;
        return {};
    }
    if (m_items[i].fixed)
        return refuse(Error::not_now);
    lift(i);
    m_items[i].count = 0;
    return {};
}

Checked Holdings::may_use(Place from, Wearer const& who) const
{
    auto const* const held = at(from);
    if (held == nullptr || of_bank(from))
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    if (type_of(*held->kind) != Type::none && !worn(from))
        return refuse(Error::not_found);
    if (held->shown)
        return refuse(Error::not_now);
    return may_wear(*held->kind, who);
}

Checked Holdings::may_use_ammo(std::uint32_t entry, Wearer const& who) const
{
    if (who.dead)
        return refuse(Error::dead);
    // One it carries.
    auto const it = std::ranges::find_if(m_items, [&](Held const& held) {
        return held.placed && held.kind->entry == entry && !of_bank(held.place);
    });
    if (it == m_items.end())
        return refuse(Error::not_found);
    if (type_of(*it->kind) != Type::ammo)
        return refuse(Error::only_ammo);
    return may_wear(*it->kind, who);
}

Checked Holdings::may_gain(ItemKind const& kind, std::uint32_t count) const
{
    if (kind.most != 0 && std::uint64_t{count_of(kind.entry)} + count > kind.most)
        return refuse(Error::too_many);
    return {};
}

std::size_t Holdings::birth(Held const& like, std::uint32_t count, std::uint32_t number)
{
    auto piece = like;
    piece.id = 0;
    piece.count = std::min(count, like.kind->stack);
    piece.place = {Place::anywhere, Place::any};
    piece.placed = true;
    piece.fixed = false;
    piece.split_from = Held::none;
    piece.gained = number;
    m_items.push_back(piece);
    return m_items.size() - 1;
}

Checked Holdings::gain(Held const& like, std::uint32_t count, std::uint32_t number)
{
    if (auto const may = may_gain(*like.kind, count); !may)
        return may;
    while (count > 0)
    {
        auto const i = birth(like, count, number);
        count -= m_items[i].count;
        if (auto const stored = store_anywhere(i); !stored)
            return stored;
    }
    return {};
}

Checked Holdings::gain_whole(Held const& like, std::uint32_t count, std::uint32_t number)
{
    auto const& kind = *like.kind;
    if (count == 0 || count > kind.stack)
        return refuse(Error::cannot_stack);
    if (auto const may = may_gain(kind, count); !may)
        return may;
    auto const i = birth(like, count, number);
    auto const takes_all = [&](std::uint8_t bag, Range slots) {
        for (unsigned s = slots.first; s < slots.end; ++s)
        {
            auto const at = index_at({bag, static_cast<std::uint8_t>(s)});
            if (at == empty)
                continue;
            auto const into = static_cast<std::size_t>(at);
            if (!merges(m_items[i], m_items[into]) || kind.stack - m_items[into].count < count)
                continue;
            merge(i, into, count);
            return true;
        }
        return false;
    };
    if (takes_all(Place::own, m_keys) || takes_all(Place::own, m_tokens) || takes_all(Place::own, {slot::backpack_start, slot::backpack_end}))
        return {};
    auto const bags = bags_for(kind, {slot::bag_start, slot::bag_end});
    for (std::size_t n = 0; n < bags.count; ++n)
        if (takes_all(bags.slots[n], {0, bag_kind(bags.slots[n])->container_slots}))
            return {};
    m_items[i].single = true; // store_anywhere() would share it out
    auto const stored = store_anywhere(i);
    m_items[i].single = like.single;
    return stored;
}

Checked Holdings::gain_at(Held const& like, std::uint32_t count, std::uint32_t number, Place to, Wearer const& who)
{
    if (!valid(to) || to.bag == Place::anywhere || of_bank(to))
        return refuse(Error::wrong_slot);
    if (auto const may = may_gain(*like.kind, count); !may)
        return may;
    if (to.slot != Place::any)
    {
        if (worn(to) && count != 1)
            return refuse(Error::not_equippable);
        auto const i = birth(like, count, number);
        auto const all = m_items[i].count;
        if (auto const there = index_at(to); there == empty)
        {
            if (auto const placed = place_at(i, to, who); !placed)
                return placed;
            count -= all;
        }
        else
        {
            auto const into = static_cast<std::size_t>(there);
            if (!merges(m_items[i], m_items[into]))
                return refuse(Error::cannot_stack);
            merge(i, into, std::min(all, m_items[into].kind->stack - m_items[into].count));
            count -= all - m_items[i].count;
            m_items[i].count = 0; // the rest is born again below
        }
    }
    while (count > 0)
    {
        auto const i = birth(like, count, number);
        count -= m_items[i].count;
        if (auto const stored = store_in(i, to.bag); stored)
            continue;
        if (auto const stored = store_anywhere(i); !stored)
            return stored;
    }
    return {};
}

std::uint32_t Holdings::begin_with(Held const& like, std::uint32_t count, std::uint32_t number, Wearer const& who)
{
    auto const& kind = *like.kind;
    if (!may_gain(kind, count))
        return count;
    auto const places = worn_slots(kind, who.class_id, who.dual_wield, who.titan_grip);
    auto const type = type_of(kind);
    for (std::size_t n = 0; n < places.count && count > 0; ++n)
    {
        auto const s = places.slots[n];
        bool const beside = (s == slot::off_hand && two_handed_in_main(who)) ||
                            (s == slot::main_hand && type == Type::two_hand && !who.titan_grip && at({Place::own, slot::off_hand}));
        if (at({Place::own, s}) || beside || (type == Type::bag && !kind.bag()))
            continue;
        put(birth(like, 1, number), {Place::own, s});
        --count;
    }
    while (count > 0)
    {
        auto const i = birth(like, count, number);
        auto const piece = m_items[i].count;
        if (!store_anywhere(i))
        {
            count -= piece - std::exchange(m_items[i].count, 0); // what went on stacks it had
            break;
        }
        count -= piece;
    }
    return count;
}

Checked Holdings::deposit(Place from, Wearer const& who)
{
    if (auto const may = may_name(from, {Place::own, m_bank.first}, who); !may)
        return may;
    auto const index = index_at(from);
    if (index == empty)
        return refuse(Error::not_found);
    if (who.dead)
        return refuse(Error::dead);
    auto const i = static_cast<std::size_t>(index);
    if (worn(from))
        if (auto const may = may_leave(m_items[i], who); !may)
            return may;
    if (filled(m_items[i]))
        return refuse(Error::bag_in_bag);
    lift(i);
    auto const bags = bags_for(*m_items[i].kind, m_bank_bags);
    fill(i, Place::own, m_bank, Held::none);
    for (std::size_t n = 0; n < bags.count; ++n)
        fill(i, bags.slots[n], {0, bag_kind(bags.slots[n])->container_slots}, Held::none);
    if (m_items[i].count == 0)
        return {};
    Place found;
    bool const own_only = m_items[i].fixed;
    if (!(!own_only && free_bag(bags, 0, bags.special, found)) && !free_in(Place::own, m_bank, found) &&
        !(!own_only && free_bag(bags, bags.special, bags.count, found)))
        return refuse(Error::bank_full);
    put(i, found);
    return {};
}

Checked Holdings::withdraw(Place from, Wearer const& who)
{
    if (!who.at_bank)
        return refuse(Error::far_from_bank);
    if (!of_bank(from))
        return refuse(Error::wrong_slot);
    return store(from, Place::anywhere, who);
}

Checked Holdings::lose(std::uint64_t id, std::uint32_t count)
{
    auto const it = std::ranges::find_if(m_items, [&](Held const& held) { return held.id == id && held.count > 0; });
    if (id == 0 || it == m_items.end() || !it->placed)
        return refuse(Error::not_found);
    if (count > it->count)
        return refuse(Error::split_too_many);
    if (count != 0 && count < it->count)
    {
        it->count -= count;
        return {};
    }
    if (filled(*it))
        return refuse(Error::not_empty);
    if (it->fixed)
        return refuse(Error::not_now);
    lift(static_cast<std::size_t>(it - m_items.begin()));
    it->count = 0;
    return {};
}

bool Holdings::sound() const noexcept
{
    if (!m_carried.empty())
        return false;
    for (std::size_t i = 0; i < m_items.size(); ++i)
    {
        auto const& item = m_items[i];
        if (item.count == 0 || !item.placed)
            continue; // gone, or never in a place
        if (item.place.slot == Place::any || !valid(item.place) || index_at(item.place) != static_cast<std::int16_t>(i))
            return false;
        if (item.place.bag != Place::own && (item.kind->bag() && filled(item)))
            return false;
        if (item.fixed && item.place.bag != Place::own)
            return false;
    }
    auto const live = [&](std::int16_t i) { return i == empty || m_items[static_cast<std::size_t>(i)].count > 0; };
    return std::ranges::all_of(m_own, live) &&
           std::ranges::all_of(m_in, [&](Contents const& contents) { return std::ranges::all_of(contents, live); });
}

} // namespace cm::items
