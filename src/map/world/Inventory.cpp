// SPDX-License-Identifier: MIT
#include "map/world/Inventory.h"

#include "game/client/packets/Inventory.h"
#include "game/client/packets/Update.h"
#include "game/items/Slots.h"
#include "map/Version.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <chrono>
#include <ranges>
#include <span>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using link::Expansion;
namespace gen = link::msg::gen;

namespace
{

constexpr std::uint32_t object_item = 0x01 | 0x02; // OBJECT_FIELD_TYPE
constexpr std::uint32_t object_container = 0x04;

// The fields of each visible slot: before 3.3.5a, then its own.
struct Seen
{
    Field creator;
    Field entry; // then its enchantments
    Field properties;
    Field seed;
    Field entry_wotlk;
    Field enchantments_wotlk;
};
#define CM_SEEN(n)                                                                                                                                  \
    Seen{Field::PLAYER_VISIBLE_ITEM_##n##_CREATOR,    Field::PLAYER_VISIBLE_ITEM_##n##_0,       Field::PLAYER_VISIBLE_ITEM_##n##_PROPERTIES,        \
        Field::PLAYER_VISIBLE_ITEM_##n##_PAD, Field::PLAYER_VISIBLE_ITEM_##n##_ENTRYID, Field::PLAYER_VISIBLE_ITEM_##n##_ENCHANTMENT}
constexpr std::array<Seen, visible_slots> seen{CM_SEEN(1), CM_SEEN(2), CM_SEEN(3), CM_SEEN(4), CM_SEEN(5), CM_SEEN(6), CM_SEEN(7), CM_SEEN(8), CM_SEEN(9),
    CM_SEEN(10), CM_SEEN(11), CM_SEEN(12), CM_SEEN(13), CM_SEEN(14), CM_SEEN(15), CM_SEEN(16), CM_SEEN(17), CM_SEEN(18), CM_SEEN(19)};
#undef CM_SEEN

// Those of an enchantment of an item in 3.3.5a: its number and its end, then its charges.
struct EnchantmentFields
{
    Field id;
    Field charges;
};
#define CM_ENCHANTMENT(n)                                                                                                                           \
    EnchantmentFields { Field::ITEM_FIELD_ENCHANTMENT_##n##_1, Field::ITEM_FIELD_ENCHANTMENT_##n##_3 }
constexpr std::array<EnchantmentFields, 12> enchantments_wotlk{CM_ENCHANTMENT(1), CM_ENCHANTMENT(2), CM_ENCHANTMENT(3), CM_ENCHANTMENT(4), CM_ENCHANTMENT(5),
    CM_ENCHANTMENT(6), CM_ENCHANTMENT(7), CM_ENCHANTMENT(8), CM_ENCHANTMENT(9), CM_ENCHANTMENT(10), CM_ENCHANTMENT(11), CM_ENCHANTMENT(12)};
#undef CM_ENCHANTMENT

// How many an item has room for.
std::uint16_t enchantments_of_an_item() noexcept
{
    return client::since(Expansion::wotlk) ? 12 : client::since(Expansion::tbc) ? 11 : 7;
}

struct EnchantmentPlace
{
    Field id;
    std::uint16_t id_offset;
    Field charges;
    std::uint16_t charges_offset;
};
EnchantmentPlace enchantment_place(std::uint16_t n) noexcept
{
    if (client::since(Expansion::wotlk))
        return {enchantments_wotlk[n].id, 0, enchantments_wotlk[n].charges, 0};
    auto const name = client::since(Expansion::tbc) ? Field::ITEM_FIELD_ENCHANTMENT_1_1 : Field::ITEM_FIELD_ENCHANTMENT;
    auto const offset = static_cast<std::uint16_t>(3 * n);
    return {name, offset, name, static_cast<std::uint16_t>(offset + 2)};
}

std::uint32_t natural(std::int64_t value) noexcept
{
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, 0xFFFFFFFF));
}

// In the order they are created.
std::vector<OwnItem const*> in_order(Inventory const& inventory)
{
    std::vector<OwnItem const*> out;
    out.reserve(inventory.items.size());
    for (auto const& item : inventory.items)
        out.push_back(&item);
    std::ranges::sort(out, {}, [](OwnItem const* item) { return item->bag == 0 ? std::tuple{item->slot, 0, 0} : std::tuple{item->bag, 1, int{item->slot}}; });
    return out;
}

} // namespace

std::optional<SlotField> slot_field(std::uint8_t slot) noexcept
{
    struct Range
    {
        std::uint8_t first;
        std::uint8_t end;
        Field name;
    };
    static constexpr std::array classic{
        Range{0, 23, Field::PLAYER_FIELD_INV_SLOT_HEAD},
        Range{23, 39, Field::PLAYER_FIELD_PACK_SLOT_1},
        Range{39, 63, Field::PLAYER_FIELD_BANK_SLOT_1},
        Range{63, 69, Field::PLAYER_FIELD_BANKBAG_SLOT_1},
        Range{81, 97, Field::PLAYER_FIELD_KEYRING_SLOT_1},
    };
    static constexpr std::array later{
        Range{0, 23, Field::PLAYER_FIELD_INV_SLOT_HEAD},
        Range{23, 39, Field::PLAYER_FIELD_PACK_SLOT_1},
        Range{39, 67, Field::PLAYER_FIELD_BANK_SLOT_1},
        Range{67, 74, Field::PLAYER_FIELD_BANKBAG_SLOT_1},
        Range{86, 118, Field::PLAYER_FIELD_KEYRING_SLOT_1},
        Range{118, 150, Field::PLAYER_FIELD_CURRENCYTOKEN_SLOT_1}, // 3.3.5a's
    };
    auto const ranges = client::before(Expansion::tbc) ? std::span<const Range>{classic} : std::span<const Range>{later};
    for (auto const& range : ranges)
        if (slot >= range.first && slot < range.end)
            return client::present(range.name) ? std::optional{SlotField{range.name, static_cast<std::uint16_t>(2 * (slot - range.first))}} : std::nullopt;
    return std::nullopt;
}

OwnItem own_item(gen::CharacterRows const& rows, gen::ItemRow const& row, std::optional<ItemFacts> const& facts, std::uint64_t guid, std::uint64_t owner,
    std::uint64_t contained)
{
    OwnItem item;
    item.id = static_cast<std::uint64_t>(row.item_id);
    item.guid = guid;
    item.slot = static_cast<std::uint8_t>(row.slot);
    item.container = facts && facts->container_slots > 0;
    auto& f = item.fields;
    f.set_guid(Field::OBJECT_FIELD_GUID, guid);
    f.set(Field::OBJECT_FIELD_TYPE, object_item | (item.container ? object_container : 0));
    f.set(Field::OBJECT_FIELD_ENTRY, static_cast<std::uint32_t>(row.entry));
    f.set_float(Field::OBJECT_FIELD_SCALE_X, 1.0F);
    f.set_guid(Field::ITEM_FIELD_OWNER, owner);
    f.set_guid(Field::ITEM_FIELD_CONTAINED, contained);
    if (item.container)
        f.set(Field::CONTAINER_FIELD_NUM_SLOTS, facts->container_slots);
    f.set(Field::ITEM_FIELD_STACK_COUNT, natural(row.stack_count));
    f.set(Field::ITEM_FIELD_FLAGS, static_cast<std::uint32_t>(row.flags & 0xFFFFFFFF));
    f.set(Field::ITEM_FIELD_CREATOR, natural(row.creator_id.value_or(0)));
    f.set(Field::ITEM_FIELD_GIFTCREATOR, natural(row.gift_creator_id.value_or(0)));
    f.set(Field::ITEM_FIELD_PROPERTY_SEED, static_cast<std::uint32_t>(row.suffix_factor));
    f.set(Field::ITEM_FIELD_RANDOM_PROPERTIES_ID, static_cast<std::uint32_t>(row.random_property));
    f.set(Field::ITEM_FIELD_DURATION, natural(row.duration_s.value_or(0)));
    // A text whose number is beyond what the client holds is not told: it would show another.
    if (auto const text = row.text_id.value_or(0); text > 0 && text <= 0xFFFFFFFF)
        f.set(Field::ITEM_FIELD_ITEM_TEXT_ID, static_cast<std::uint32_t>(text));
    auto const most = facts ? facts->max_durability : natural(row.durability);
    f.set(Field::ITEM_FIELD_DURABILITY, std::min(natural(row.durability), most));
    f.set(Field::ITEM_FIELD_MAXDURABILITY, most);

    // Of its spells: those of a new one, but where a row says otherwise.
    auto charges = facts ? facts->charges : std::array<std::int32_t, 5>{};
    for (auto const& of : rows.item_spell_charge)
        if (of.item_id == row.item_id && of.spell_index >= 0 && static_cast<std::size_t>(of.spell_index) < charges.size())
            charges[static_cast<std::size_t>(of.spell_index)] = of.charges;
    for (std::uint16_t i = 0; i < charges.size(); ++i)
        f.set(Field::ITEM_FIELD_SPELL_CHARGES, static_cast<std::uint32_t>(charges[i]), i);

    auto const now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    for (auto const& of : rows.item_enchantment)
    {
        if (of.item_id != row.item_id || of.enchant_slot < 0 || of.enchant_slot >= enchantments_of_an_item() || of.enchantment_id <= 0)
            continue;
        auto const place = enchantment_place(static_cast<std::uint16_t>(of.enchant_slot));
        f.set(place.id, static_cast<std::uint32_t>(of.enchantment_id), place.id_offset);
        // One for a time: when it ends, by the hour of the day.
        f.set(place.id, of.duration_ms > 0 ? natural(now + (of.duration_ms / 1000)) : 0, static_cast<std::uint16_t>(place.id_offset + 1));
        f.set(place.charges, natural(of.charges), place.charges_offset);
    }
    return item;
}

void show_worn(MapCopy& m, entt::entity who, std::uint8_t slot, OwnItem const* item)
{
    if (slot >= visible_slots)
        return;
    auto const& to = seen.at(slot);
    auto const by = m.by(who);
    auto const of = [&](Field name, std::uint16_t offset = 0) { return item != nullptr ? item->fields.get(name, offset) : 0U; };
    auto const enchantment = [&](std::uint16_t n) {
        auto const place = enchantment_place(n);
        return of(place.id, place.id_offset);
    };
    if (client::since(Expansion::wotlk))
    {
        // The lasting enchantment and the one for a time, 16 bits each: it shows no other.
        m.set(who, to.entry_wotlk, of(Field::OBJECT_FIELD_ENTRY), by);
        m.set(who, to.enchantments_wotlk, (enchantment(0) & 0xFFFFU) | (enchantment(1) & 0xFFFFU) << 16U, by);
        return;
    }
    m.set(who, to.creator, of(Field::ITEM_FIELD_CREATOR), by);
    m.set(who, to.entry, of(Field::OBJECT_FIELD_ENTRY), by);
    for (std::uint16_t n = 0; n < enchantments_of_an_item(); ++n)
        m.set(who, to.entry, enchantment(n), by, static_cast<std::uint16_t>(n + 1));
    m.set(who, to.properties, of(Field::ITEM_FIELD_RANDOM_PROPERTIES_ID) & 0xFFFFU, by);
    m.set(who, to.seed, of(Field::ITEM_FIELD_PROPERTY_SEED), by);
}

// --- What its client is told ---

std::uint32_t item_count(MapCopy const& m, entt::entity who)
{
    auto const* const inventory = m.registry().try_get<Inventory>(who);
    return inventory == nullptr ? 0 : static_cast<std::uint32_t>(inventory->items.size());
}

template <Expansion E>
void write_items(MapCopy const& m, entt::entity who, Bytes& body)
{
    if (auto const* const inventory = m.registry().try_get<Inventory>(who))
        for (auto const* const item : in_order(*inventory))
        {
            client::write_create_item_block<E>(body, item->guid, item->container);
            client::write_values(body, item->fields.all(true));
        }
}
template void write_items<Expansion::classic>(MapCopy const&, entt::entity, Bytes&);
template void write_items<Expansion::tbc>(MapCopy const&, entt::entity, Bytes&);
template void write_items<Expansion::wotlk>(MapCopy const&, entt::entity, Bytes&);

void tell_own(MapCopy& m, entt::entity who)
{
    static Inventory const none;
    auto const* const its = m.registry().try_get<Inventory>(who);
    auto const& inventory = its != nullptr && its->changed ? *its : none;
    auto const& fields = m.fields(who);
    for (auto const guid : inventory.gone)
        m.send(who, Opcode::SMSG_DESTROY_OBJECT, client::write_destroy_object(guid));
    std::uint32_t blocks = fields.changed() ? 1 : 0;
    for (auto const& item : inventory.items)
        blocks += item.born || item.fields.changed() ? 1 : 0;
    if (blocks != 0)
    {
        Bytes body;
        in_version(m.shared().version, [&]<Expansion E>() {
            client::write_update_head<E>(body, blocks);
            for (auto const& item : inventory.items)
                if (!item.born && item.fields.changed())
                {
                    client::write_values_block(body, item.guid);
                    client::write_values(body, item.fields.changes(true));
                }
            if (fields.changed())
            {
                client::write_values_block(body, m.ref(who).guid);
                client::write_values(body, fields.changes(true));
            }
            for (auto const& item : inventory.items)
                if (item.born)
                {
                    client::write_create_item_block<E>(body, item.guid, item.container, true);
                    client::write_values(body, item.fields.all(true));
                }
        });
        m.send(who, Opcode::SMSG_UPDATE_OBJECT, std::move(body));
    }
    items_told(m, who);
}

void items_told(MapCopy& m, entt::entity who)
{
    auto* const inventory = m.registry().try_get<Inventory>(who);
    if (inventory == nullptr)
        return;
    for (auto& item : inventory->items)
    {
        item.fields.told();
        item.born = false;
    }
    inventory->gone.clear();
    inventory->changed = false;
    inventory->entered = true;
}

} // namespace cm::map::world
