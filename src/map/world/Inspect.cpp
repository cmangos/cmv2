// SPDX-License-Identifier: MIT
// To look at another player closely: what it wears, its talents, its honour. What it wears is in its fields, that whoever sees it has; 3.3.5a's
// client wants the gems and the suffixes besides, and again each time they change while it looks. Whoever is too far, or not seen, is not
// answered.
//
// Its talents are those of its rows. 2.4.3's client is told a bit for each rank (talents::Data).
// Nobody has any honour, any team of an arena, any achievement yet.
#include "game/client/packets/Inspect.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Inventory.h"
#include "map/world/Shared.h"
#include "map/world/Talents.h"

#include <algorithm>
#include <array>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

// The clients ask within 30 yards; both have moved a little since.
constexpr float near_enough = 35;

struct Inspecting // of who looks, in 3.3.5a: whom it looked at last
{
    EntityRef whom;
};

entt::entity inspected(MapCopy const& m, entt::entity who, std::uint64_t guid)
{
    auto const other = m.find(guid);
    if (other == entt::null || !m.registry().all_of<Player>(other))
        return entt::null;
    if (other != who && (!may_see(m, who, other) || !within(m.place(who), m.place(other), near_enough)))
        return entt::null;
    return other;
}

std::vector<client::InspectedItem> worn_by(MapCopy const& m, entt::entity whom)
{
    std::vector<client::InspectedItem> out;
    auto const* const inventory = m.registry().try_get<Inventory>(whom);
    if (inventory == nullptr)
        return out;
    auto const& enchantments = m.registry().get<Character>(whom).rows.item_enchantment;
    for (auto const& item : inventory->items)
    {
        if (item.bag != 0 || item.slot >= visible_slots)
            continue;
        client::InspectedItem seen{.slot = item.slot, .entry = item.fields.get(Field::OBJECT_FIELD_ENTRY),
            .random_property = static_cast<std::uint16_t>(item.fields.get(Field::ITEM_FIELD_RANDOM_PROPERTIES_ID) & 0xFFFFU),
            .creator = item.fields.get(Field::ITEM_FIELD_CREATOR) | std::uint64_t{item.fields.get(Field::ITEM_FIELD_CREATOR, 1)} << 32U,
            .suffix_factor = item.fields.get(Field::ITEM_FIELD_PROPERTY_SEED)};
        for (auto const& one : enchantments)
            if (static_cast<std::uint64_t>(one.item_id) == item.id && one.enchant_slot >= 0 && static_cast<std::size_t>(one.enchant_slot) < seen.enchantments.size())
                seen.enchantments.at(static_cast<std::size_t>(one.enchant_slot)) = static_cast<std::uint16_t>(one.enchantment_id);
        out.push_back(seen);
    }
    std::ranges::sort(out, {}, &client::InspectedItem::slot);
    return out;
}

struct Talents
{
    std::uint8_t active = 0;
    std::vector<client::TalentSpec> specs;
};
Talents talents_of(MapCopy const& m, entt::entity whom)
{
    constexpr std::size_t most_talents = 255; // a set, as they are written
    auto const& rows = m.registry().get<Character>(whom).rows;
    auto const& sheet = rows.character_sheet;
    auto const count = sheet ? std::clamp<int>(sheet->spec_count, 1, 2) : 1; // its client has room for two
    Talents out{.active = static_cast<std::uint8_t>(sheet ? std::clamp<int>(sheet->active_spec, 0, count - 1) : 0), .specs = std::vector<client::TalentSpec>(static_cast<std::size_t>(count))};
    for (auto const& row : rows.character_talent)
        if (row.spec >= 0 && row.spec < count && row.talent_id > 0 && row.talent_rank >= 0)
            if (auto& to = out.specs.at(static_cast<std::size_t>(row.spec)).talents; to.size() < most_talents)
                to.push_back({static_cast<std::uint32_t>(row.talent_id), static_cast<std::uint8_t>(row.talent_rank)});
    for (auto const& row : rows.character_glyph)
        if (row.spec >= 0 && row.spec < count)
            if (auto& to = out.specs.at(static_cast<std::size_t>(row.spec)).glyphs; row.glyph_slot >= 0 && static_cast<std::size_t>(row.glyph_slot) < to.size())
                to.at(static_cast<std::size_t>(row.glyph_slot)) = static_cast<std::uint16_t>(row.glyph_id);
    return out;
}

void on_inspect(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const guid = client::read_inspect(packet.body);
    auto const other = guid ? inspected(m, who, *guid) : entt::null;
    if (other == entt::null || client::before(link::Expansion::tbc))
        return;
    if (client::before(link::Expansion::wotlk))
    {
        constexpr std::size_t enough = 61; // for each of its classes
        std::vector<std::uint8_t> bits;
        if (auto const* const known = magic(m))
        {
            auto const& character = m.registry().get<Character>(other);
            std::vector<talents::Rank> learned;
            for (auto const& row : character.rows.character_talent)
                learned.push_back({static_cast<std::uint32_t>(row.talent_id), static_cast<std::uint8_t>(row.talent_rank)});
            bits = known->talents.told_to_who_inspects(character.identity.class_id, learned);
        }
        bits.resize(enough);
        m.send(who, Opcode::SMSG_INSPECT_TALENT, client::write_inspect_talents(*guid, bits));
        return;
    }
    auto const talents = talents_of(m, other);
    if (auto body = client::write_inspect_results(*guid, points_left(m, other), talents.active, talents.specs, worn_by(m, other)))
        m.send(who, Opcode::SMSG_INSPECT_RESULTS, std::move(*body));
    m.registry().emplace_or_replace<Inspecting>(who, Inspecting{m.ref(other)});
}

// Its client gives what it kept of who it looked at, even once that one wears something else.
void dressed(MapCopy& m, entt::entity whom)
{
    if (client::before(link::Expansion::wotlk))
        return;
    auto const ref = m.ref(whom);
    std::vector<std::uint64_t> to;
    for (auto&& [who, looks] : m.registry().view<Inspecting const>().each())
        if (looks.whom == ref && who != whom && inspected(m, who, ref.guid) != entt::null)
            to.push_back(m.registry().get<Client>(who).session);
    if (to.empty())
        return;
    if (auto body = client::write_inspect_worn(ref.guid, worn_by(m, whom)))
        m.send(std::move(to), Opcode::SMSG_INSPECT_RESULTS_UPDATE, std::move(*body));
}

void on_honour(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const guid = client::read_inspect(packet.body); guid && inspected(m, who, *guid) != entt::null)
        m.send(who, Opcode::MSG_INSPECT_HONOR_STATS, client::write_inspect_no_honour(*guid));
}

void on_achievements(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const guid = client::read_inspect_achievements(packet.body); guid && inspected(m, who, *guid) != entt::null)
        m.send(who, Opcode::SMSG_RESPOND_INSPECT_ACHIEVEMENTS, client::write_inspect_no_achievements(*guid));
}

} // namespace

void inspect(Subjects& to)
{
    to.packet(Opcode::CMSG_INSPECT, &on_inspect);
    to.packet(Opcode::MSG_INSPECT_HONOR_STATS, &on_honour);
    to.packet(Opcode::CMSG_QUERY_INSPECT_ACHIEVEMENTS, &on_achievements);
    to.dresses(&dressed);
}

} // namespace cm::map::world
