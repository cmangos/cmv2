// SPDX-License-Identifier: MIT
#include "map/world/Items.h"

#include "game/client/packets/Inventory.h"
#include "game/client/packets/Vendor.h"
#include "map/world/Logout.h"
#include "map/world/Mail.h"
#include "map/world/Reputation.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"
#include "map/world/Trade.h"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace cm::map::world
{

namespace gen = link::msg::gen;
namespace slot = items::slot;
using client::Field;
using client::Opcode;
using items::Held;
using items::Holdings;
using items::Refusal;
using Error = items::InventoryError;
using Spot = items::Place; // where an item is: a Place is on a map

namespace
{

constexpr std::int64_t bound_bit = 0x01; // ITEM_FIELD_FLAGS
constexpr std::uint32_t stunned_bit = 0x00040000; // UNIT_FIELD_FLAGS
constexpr std::uint32_t fighting_bit = 0x00080000;
constexpr std::uint32_t ghost_bit = 0x10; // PLAYER_FLAGS
constexpr std::uint32_t dual_wield_spell = 674;
constexpr std::uint32_t titan_grip_spell = 46917;
constexpr std::int64_t most_money = std::numeric_limits<std::int32_t>::max(); // as the clients count it

// Its clients' items from its rows, at its entry.
void make_inventory(MapCopy& m, entt::entity who)
{
    auto& shared = m.shared();
    auto& r = m.registry();
    auto const& rows = r.get<Character>(who).rows;
    auto& inventory = r.emplace_or_replace<Inventory>(who);
    auto const owner = m.ref(who).guid;
    auto const by = m.by(who);
    Holdings const places{shared.version};
    auto const guid = [&] { return items_guid | ++shared.goods.last_guid; };
    for (auto const& row : rows.item)
    {
        auto const field = row.container == 0 && row.slot >= 0 && row.slot < slot::own_end ? slot_field(static_cast<std::uint8_t>(row.slot)) : std::nullopt;
        if (!field)
            continue; // in a bag: below; or in no place its version has: kept, and not told
        if (std::ranges::any_of(inventory.items, [&](OwnItem const& other) { return other.slot == row.slot; }))
            continue;
        auto const& item = inventory.items.emplace_back(own_item(rows, row, facts_of(kind_of(shared, row)), guid(), owner, owner));
        m.set_guid(who, field->name, item.guid, by, field->offset);
        show_worn(m, who, item.slot, &item);
        if (item.slot < slot::bag_end && kind_of(shared, row).known)
            note_outfit(m, who, item.slot, &item);
    }
    for (auto const& row : rows.item)
    {
        if (row.container == 0 || row.slot < 0)
            continue;
        auto const bag = std::ranges::find(inventory.items, static_cast<std::uint64_t>(row.container), &OwnItem::id);
        if (bag == inventory.items.end() || !bag->container || bag->bag != 0 || !places.takes_bag(bag->slot) || static_cast<std::uint32_t>(row.slot) >= bag->fields.get(Field::CONTAINER_FIELD_NUM_SLOTS))
            continue;
        auto const offset = static_cast<std::uint16_t>(2 * row.slot);
        if (bag->fields.get(Field::CONTAINER_FIELD_SLOT_1, offset) != 0)
            continue;
        auto item = own_item(rows, row, facts_of(kind_of(shared, row)), guid(), owner, bag->guid);
        item.bag = bag->slot;
        bag->fields.set_guid(Field::CONTAINER_FIELD_SLOT_1, item.guid, offset); // before the vector grows
        inventory.items.push_back(std::move(item));
    }
}

void enter(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Character>(who))
        return;
    make_inventory(m, who);
    auto const by = m.by(who);
    if (auto const& sheet = m.registry().get<Character>(who).rows.character_sheet)
    {
        m.set(who, Field::PLAYER_AMMO_ID, static_cast<std::uint32_t>(sheet->ammo_entry.value_or(0)), by);
        auto const bytes = m.get(who, Field::PLAYER_BYTES_2);
        m.set(who, Field::PLAYER_BYTES_2, (bytes & 0xFF00FFFFU) | static_cast<std::uint32_t>(sheet->bank_bag_slots & 0xFF) << 16U, by);
    }
}

} // namespace

Goods::Kind const& kind_of(Shared& shared, std::uint32_t entry)
{
    auto& goods = shared.goods;
    if (goods.from != shared.tables) // read again
    {
        goods.kinds.clear();
        goods.from = shared.tables;
    }
    auto const [at, is_new] = goods.kinds.try_emplace(entry);
    auto& kind = at->second;
    if (!is_new)
        return kind;
    kind.rules.entry = entry;
    auto const& cards = shared.tables->item_cards(shared.version);
    if (auto const card = cards ? cards->find(entry) : std::nullopt)
    {
        auto const& n = card->numbers;
        kind.rules = items::item_kind(entry, n);
        kind.stats = items::stats_item(n);
        kind.facts = {.max_durability = n.max_durability, .container_slots = kind.rules.container_slots, .charges = {}};
        for (std::size_t i = 0; i < kind.facts.charges.size(); ++i)
            kind.facts.charges.at(i) = n.spells.at(i).charges;
        kind.display = n.display_id;
        kind.known = true;
    }
    return kind;
}
Goods::Kind const& kind_of(Shared& shared, gen::ItemRow const& row)
{
    return kind_of(shared, static_cast<std::uint32_t>(row.entry));
}

std::optional<ItemFacts> facts_of(Goods::Kind const& kind)
{
    return kind.known ? std::optional{kind.facts} : std::nullopt;
}

bool items_known(Shared const& shared)
{
    return shared.tables->item_cards(shared.version) != nullptr;
}

void changed_worn(MapCopy& m, entt::entity who)
{
    for (auto const hook : m.shared().subjects.dressing())
        hook(m, who);
}

bool has_item(MapCopy const& m, entt::entity who, std::uint64_t item)
{
    auto const* const inventory = m.registry().try_get<Inventory>(who);
    return inventory != nullptr && std::ranges::contains(inventory->items, item, &OwnItem::id);
}

std::uint64_t guid_of(MapCopy const& m, entt::entity who, Held const* held)
{
    if (held == nullptr || held->id == 0)
        return 0;
    auto const& all = m.registry().get<Inventory>(who).items;
    auto const at = std::ranges::find(all, held->id, &OwnItem::id);
    return at == all.end() ? 0 : at->guid;
}

// --- As the rules see it ---

Who::Who(MapCopy const& m, entt::entity who) : m_map(m), m_who(who), m_rows(m.registry().get<Character>(who).rows)
{
    auto const& character = m.registry().get<Character>(who);
    auto const flags = m.get(who, Field::UNIT_FIELD_FLAGS);
    class_id = character.identity.class_id;
    race = character.identity.race;
    team = m.registry().get<Player>(who).side == link::Faction::horde ? 1 : 2;
    level = std::max(m.get(who, Field::UNIT_FIELD_LEVEL), 1U);
    dead = m.get(who, Field::UNIT_FIELD_HEALTH) == 0 || (m.get(who, Field::PLAYER_FLAGS) & ghost_bit) != 0;
    stunned = is_leaving(m, who) || (flags & stunned_bit) != 0;
    in_combat = (flags & fighting_bit) != 0;
    dual_wield = knows(dual_wield_spell);
    titan_grip = client::since(link::Expansion::wotlk) && knows(titan_grip_spell);
    busy = is_casting(m, who);
    at_bank = world::at_bank(m, who);
    bank_bag_slots = m_rows.character_sheet ? static_cast<std::uint8_t>(std::clamp<int>(m_rows.character_sheet->bank_bag_slots, 0, 0xFF)) : 0;
}

std::uint32_t Who::skill(std::uint32_t line) const
{
    if (m_rows.character_skill.empty())
        return 1; // those it has are not known: its client alone looks at them
    auto const at = std::ranges::find(m_rows.character_skill, static_cast<std::int32_t>(line), [](auto const& row) { return static_cast<std::int32_t>(row.skill_id); });
    return at == m_rows.character_skill.end() ? 0 : static_cast<std::uint32_t>(std::max<std::int32_t>(at->skill_value, 0));
}

bool Who::knows(std::uint32_t spell) const
{
    return std::ranges::any_of(m_rows.character_spell, [&](auto const& row) { return !row.disabled && row.spell_id == static_cast<std::int32_t>(spell); });
}

std::uint32_t Who::faction_rank(std::uint32_t faction) const
{
    return world::faction_rank(m_map, m_who, faction);
}

Holdings holdings(MapCopy& m, entt::entity who)
{
    auto const& rows = m.registry().get<Character>(who).rows;
    struct Bag
    {
        std::int64_t id = 0;
        std::uint8_t slot = 0;
        std::uint8_t size = 0;
    };
    Holdings out{m.shared().version};
    std::vector<Bag> bags;
    for (auto const& row : rows.item)
        if (row.container == 0 && row.slot >= 0 && row.slot < slot::own_end && out.takes_bag(static_cast<std::uint8_t>(row.slot)))
            if (auto const& kind = kind_of(m.shared(), row).rules; kind.bag())
                bags.push_back({row.item_id, static_cast<std::uint8_t>(row.slot), kind.container_slots});
    std::vector<std::int64_t> holders; // of rows in no place
    std::vector<Held> all;
    all.reserve(rows.item.size());
    for (auto const& row : rows.item)
    {
        Held held;
        held.id = static_cast<std::uint64_t>(row.item_id);
        held.kind = &kind_of(m.shared(), row).rules;
        held.count = static_cast<std::uint32_t>(std::max(row.stack_count, 1));
        held.bound = (row.flags & bound_bit) != 0;
        held.placed = row.slot >= 0 && row.slot < slot::own_end;
        if (row.container == 0)
            held.place = {Spot::own, static_cast<std::uint8_t>(held.placed ? row.slot : 0)};
        else
        {
            auto const bag = std::ranges::find(bags, row.container, &Bag::id);
            held.placed = held.placed && bag != bags.end() && row.slot < bag->size;
            if (held.placed)
                held.place = {bag->slot, static_cast<std::uint8_t>(row.slot)};
            else
                holders.push_back(row.container);
        }
        if (held.kind->stack > 1)
            held.single = row.random_property != 0 || row.text_id.has_value() || row.gift_creator_id.has_value() ||
                          std::ranges::contains(rows.item_enchantment, row.item_id, &gen::ItemEnchantmentRow::item_id);
        all.push_back(held);
    }
    for (auto& held : all)
    {
        held.fixed = std::ranges::contains(holders, static_cast<std::int64_t>(held.id));
        held.shown = is_shown(m, who, held.id);
        out.add(held);
    }
    return out;
}

void tell_refusal(MapCopy const& m, entt::entity who, Refusal const& refusal, std::uint64_t item, std::uint64_t other)
{
    client::InventoryFailure failure;
    failure.error = static_cast<std::uint8_t>(refusal.error);
    failure.item = item;
    failure.other = other;
    failure.bag = refusal.bag;
    failure.detail = refusal.detail;
    if (refusal.error == Error::nothing)
        failure.error = client::quiet_inventory_error().value_or(failure.error);
    if (refusal.error == Error::too_much_money && client::before(link::Expansion::tbc))
        failure.error = static_cast<std::uint8_t>(Error::not_now); // 1.12.1 has no word for it
    if (auto body = client::write_inventory_change_failure(failure))
        m.send(who, Opcode::SMSG_INVENTORY_CHANGE_FAILURE, std::move(*body));
}

// --- What the server gives and takes ---

std::optional<Deal::Gain> fresh(MapCopy& m, std::uint32_t entry, std::uint32_t count)
{
    auto const& cards = m.shared().tables->item_cards(m.shared().version);
    auto const card = cards ? cards->find(entry) : std::nullopt;
    if (!card || count == 0 || count > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()))
        return std::nullopt;
    Deal::Gain gain;
    gain.like.entry = static_cast<std::int32_t>(entry);
    gain.like.stack_count = static_cast<std::int32_t>(count);
    gain.like.durability = static_cast<std::int32_t>(std::min(card->numbers.max_durability, 0x7FFFFFFFU));
    if (card->numbers.duration_s != 0)
        gain.like.duration_s = card->numbers.duration_s;
    return gain;
}

namespace
{

struct Plan
{
    std::optional<std::pair<Holdings, Holdings>> items; // before and after
};

// Whether it can be, and how: nothing changes.
cm::expected<Plan, Refusal> plan(MapCopy& m, entt::entity who, Deal const& deal)
{
    if (is_at_the_post(m, who))
        return cm::unexpected(Refusal{Error::not_now, 0, 0});
    auto const money = m.registry().get<Character>(who).progress.money;
    if (deal.money < 0 && (deal.money < -most_money || money < -deal.money))
        return cm::unexpected(Refusal{Error::no_money, 0, 0});
    if (deal.money > 0 && deal.money > most_money - money)
        return cm::unexpected(Refusal{Error::too_much_money, 0, 0});
    if (deal.losses.empty() && deal.gains.empty())
        return Plan{};
    if (!items_known(m.shared()))
        return cm::unexpected(Refusal{Error::not_now, 0, 0});
    auto const before = holdings(m, who);
    auto after = before;
    for (auto const& loss : deal.losses)
        if (auto const lost = after.lose(loss.item, loss.count); !lost)
            return cm::unexpected(lost.error());
    for (std::size_t n = 0; n < deal.gains.size(); ++n)
    {
        auto const& gain = deal.gains[n];
        if (gain.like.entry <= 0 || gain.like.stack_count <= 0)
            return cm::unexpected(Refusal{Error::not_found, 0, 0});
        Held like;
        like.kind = &kind_of(m.shared(), gain.like).rules;
        like.bound = (gain.like.flags & bound_bit) != 0;
        like.single = gain.like.random_property != 0 || gain.like.text_id.has_value() || gain.like.gift_creator_id.has_value() || !gain.enchantments.empty();
        auto const count = static_cast<std::uint32_t>(gain.like.stack_count);
        auto const number = static_cast<std::uint32_t>(n);
        if (auto const stored = gain.whole ? after.gain_whole(like, count, number) : after.gain(like, count, number); !stored)
            return cm::unexpected(stored.error());
    }
    return Plan{std::pair{before, std::move(after)}};
}

cm::expected<std::vector<Got>, Refusal> carry_out(MapCopy& m, entt::entity who, Deal const& deal, Plan const& plan)
{
    std::vector<Got> got;
    if (plan.items)
    {
        auto applied = apply(m, who, plan.items->first, plan.items->second, &deal);
        if (!applied)
            return cm::unexpected(applied.error());
        got = std::move(applied->got);
    }
    if (deal.money != 0)
    {
        auto& money = m.registry().get<Character>(who).progress.money;
        money += deal.money;
        m.set(who, Field::PLAYER_FIELD_COINAGE, static_cast<std::uint32_t>(money), m.by(who));
    }
    return got;
}

} // namespace

cm::expected<std::vector<Got>, Refusal> settle(MapCopy& m, entt::entity who, Deal const& deal)
{
    auto const planned = plan(m, who, deal);
    if (!planned)
        return cm::unexpected(planned.error());
    return carry_out(m, who, deal, *planned);
}

cm::expected<RoomFound, Refusal> where_it_goes(MapCopy& m, entt::entity who, Deal const& deal)
{
    auto const planned = plan(m, who, deal);
    if (!planned)
        return cm::unexpected(planned.error());
    auto const& [before, after] = planned->items.value();
    auto const was = before.items();
    auto const now = after.items();
    for (std::size_t i = 0; i < now.size(); ++i)
    {
        auto const& held = now[i];
        bool const is_new = i >= was.size();
        if (held.count == 0 || (!is_new && held.count <= was[i].count))
            continue;
        auto const* const bag = held.place.bag == Spot::own ? nullptr : after.at({Spot::own, held.place.bag});
        return RoomFound{.container = bag != nullptr ? bag->id : 0, .slot = held.place.slot, .onto = is_new ? 0 : held.id, .onto_count = is_new ? 0 : was[i].count};
    }
    return cm::unexpected(Refusal{Error::not_now, 0, 0});
}

cm::expected<void, Unfit> exchange(MapCopy& m, entt::entity a, Deal const& first, entt::entity b, Deal const& second)
{
    auto const one = plan(m, a, first);
    if (!one)
        return cm::unexpected(Unfit{a, one.error()});
    auto const other = plan(m, b, second);
    if (!other)
        return cm::unexpected(Unfit{b, other.error()});
    // All that carry_out() could still refuse, for the two, before one is changed: no item is born here that would want a number.
    for (auto const& [who, its] : {std::pair{a, &*one}, std::pair{b, &*other}})
        if (its->items && !its->items->second.sound())
            return cm::unexpected(Unfit{who, {Error::not_now, 0, 0}});
    if (!carry_out(m, a, first, *one) || !carry_out(m, b, second, *other))
        m.shared().log.error("characters {} and {}: half of an exchange only, which the store will refuse", m.ref(a).guid, m.ref(b).guid);
    return {};
}

std::uint32_t room_for(MapCopy& m, entt::entity who, std::uint32_t entry, std::uint32_t count)
{
    auto const now = holdings(m, who);
    Held like;
    like.kind = &kind_of(m.shared(), entry).rules;
    if (auto all = now; all.gain(like, count, 0))
        return count;
    std::uint32_t fits = 0;
    std::uint32_t beyond = count;
    while (beyond - fits > 1)
    {
        auto const middle = fits + ((beyond - fits) / 2);
        auto some = now;
        (some.gain(like, middle, 0) ? fits : beyond) = middle;
    }
    return fits;
}

void tell_got(MapCopy& m, entt::entity who, Deal const& deal, std::span<const Got> got)
{
    auto const& rows = m.registry().get<Character>(who).rows.item;
    for (auto const& piece : got)
    {
        auto const& like = deal.gains[piece.gain].like;
        client::ItemPush push;
        push.player = m.ref(who).guid;
        push.made = true;
        push.place = piece.place;
        push.stacked = !piece.born;
        push.item = static_cast<std::uint32_t>(like.entry);
        push.suffix = static_cast<std::uint32_t>(like.suffix_factor);
        push.random_property = like.random_property;
        push.count = piece.count;
        for (auto const& row : rows)
            if (row.entry == like.entry)
                push.total += static_cast<std::uint32_t>(row.stack_count);
        m.send(who, Opcode::SMSG_ITEM_PUSH_RESULT, client::write_item_push(push));
    }
}

Worn worn(MapCopy& m, entt::entity who)
{
    auto& shared = m.shared();
    auto const& rows = m.registry().get<Character>(who).rows;
    Worn out;
    for (auto const& row : rows.item)
    {
        if (row.container != 0 || row.slot < 0 || row.slot >= slot::bag_end)
            continue;
        auto const& kind = kind_of(shared, row);
        if (!kind.known)
            continue;
        stats::WornItem item;
        item.slot = static_cast<std::uint8_t>(row.slot);
        item.item = &kind.stats;
        for (auto const& of : rows.item_enchantment)
            if (of.item_id == row.item_id && of.enchant_slot >= 0 && static_cast<std::size_t>(of.enchant_slot) < item.enchantments.size())
                item.enchantments.at(static_cast<std::size_t>(of.enchant_slot)) = static_cast<std::uint32_t>(std::max(of.enchantment_id, 0));
        item.random = row.random_property;
        item.suffix_points = static_cast<std::uint16_t>(static_cast<std::uint32_t>(row.suffix_factor) & 0xFFFFU);
        item.broken = kind.facts.max_durability != 0 && row.durability <= 0;
        out.items.push_back(item);
    }
    std::ranges::sort(out.items, {}, &stats::WornItem::slot);
    if (auto const ammo = m.get(who, Field::PLAYER_AMMO_ID); ammo != 0 && std::ranges::contains(rows.item, static_cast<std::int32_t>(ammo), &gen::ItemRow::entry))
        if (auto const& kind = kind_of(shared, ammo); kind.known)
            out.ammunition = &kind.stats;
    return out;
}

void items(Subjects& to)
{
    to.enters(&enter);
    to.carries<Inventory>();
}

} // namespace cm::map::world
