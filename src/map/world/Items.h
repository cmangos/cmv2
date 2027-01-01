// SPDX-License-Identifier: MIT
// What a player carries and wears, and the one door by which it changes.
//
//   what a client asks   ItemRequests.cpp. Tried on a copy of what the player has, by the rules alone (game/items/Holdings.h). Refused: one
//                        SMSG_INVENTORY_CHANGE_FAILURE, else its client keeps the items grey for ever; nothing else changes. Done: nothing is
//                        answered but the fields that changed
//   settle()             what the server gives and takes, items and money together: all of it or nothing. A command, a loot, a vendor, a
//                        quest. It finds the room, draws the numbers, writes
//   worn()               what it wears, as the characteristics ask it; to.dresses() (Subjects.h) says when that changed
//   the door             (ItemDoor.cpp, apply) changes the rows, the fields of the items, those of the player that name them, what is seen of it
//                        and what its characters' screen shows. They are written together, with its next save: money too
//
// An item keeps its number at the store wherever it goes. One that is born (a split, a gain) takes one at once of those the store gave us
// beforehand; none left: not now, and nothing changes.
//
// Without the cards of the items (gamedata/ItemCards.h) nothing is known of them: they are there, they are kept, and none may be moved.
#pragma once

#include "game/items/Holdings.h"
#include "game/items/Ids.h"
#include "game/stats/Sources.h"
#include "map/world/Inventory.h"
#include "map/world/MapCopy.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace cm::map
{
class Tables;
}

namespace cm::map::world
{

// --- Of the realm: Shared ---

struct Goods
{
    struct Kind // of an item, made once from its card
    {
        items::ItemKind rules;
        stats::Item stats;
        ItemFacts facts;
        std::uint32_t display = 0;
        bool known = false;
    };
    std::shared_ptr<Tables const> from; // what the kinds were made of
    std::unordered_map<std::uint32_t, Kind> kinds{};
    std::uint32_t last_guid = 0;
    items::Ids ids{};
};

inline constexpr std::uint64_t items_guid = std::uint64_t{0x4000} << 48U; // how the clients know the GUID of an item
[[nodiscard]] Goods::Kind const& kind_of(Shared& shared, std::uint32_t entry);
[[nodiscard]] Goods::Kind const& kind_of(Shared& shared, link::msg::gen::ItemRow const& row);
[[nodiscard]] std::optional<ItemFacts> facts_of(Goods::Kind const& kind);

// --- What the subject of the characteristics needs ---

struct Worn
{
    std::vector<stats::WornItem> items;       // the equipment, then the bags; not those nobody knows
    stats::Item const* ammunition = nullptr;  // the one it chose, if it still has some
};
// For the call at hand only: what it points at may go once a player asks something of its items.
[[nodiscard]] Worn worn(MapCopy& m, entt::entity who);

// --- What the server gives and takes ---

struct Deal
{
    struct Gain
    {
        // Its entry and its count (any number: as many stacks as it takes), and what each new one is like: its durability, its random
        // property, who made it. Its number, its place and its bond are the door's.
        link::msg::gen::ItemRow like;
        std::vector<link::msg::gen::ItemEnchantmentRow> enchantments{}; // of a single one; their item_id is not read
        std::vector<link::msg::gen::ItemSpellChargeRow> charges{};      // likewise
        std::vector<link::msg::gen::ItemGiftRow> gifts{};               // likewise
        bool moved = false; // the very item like.item_id, that another loses: exchange(), or a letter
        bool whole = false; // all of it in one place, as the letters give it: on one stack that has room for all, else apart
    };
    struct Loss
    {
        std::uint64_t item = 0;  // its number at the store
        std::uint32_t count = 0; // 0: all of it
    };
    std::vector<Loss> losses{}; // first: their room is free for the gains
    std::vector<Gain> gains{};
    std::int64_t money = 0; // below 0: it pays
};
// Where a gain went: on a stack it had, or a new item.
struct Got
{
    std::uint32_t gain = 0; // its number in the deal
    std::uint64_t item = 0;
    items::Place place;
    std::uint32_t count = 0;
    bool born = false;
};
// A new item as it is made: whole, for its time. None: there is no such item, or nobody knows.
[[nodiscard]] std::optional<Deal::Gain> fresh(MapCopy& m, std::uint32_t entry, std::uint32_t count);
[[nodiscard]] cm::expected<std::vector<Got>, items::Refusal> settle(MapCopy& m, entt::entity who, Deal const& deal);
// Where the one gain of this deal would go: in a free place, or on an item it has.
struct RoomFound
{
    std::uint64_t container = 0; // the bag it is in, its number at the store; 0: none
    std::uint8_t slot = 0;
    std::uint64_t onto = 0; // the item at that place; 0: none
    std::uint32_t onto_count = 0;
};
[[nodiscard]] cm::expected<RoomFound, items::Refusal> where_it_goes(MapCopy& m, entt::entity who, Deal const& deal);
// Two players at once, `first` for one and `second` for the other: both, or neither. An item one loses and the other gains keeps its number.
struct Unfit
{
    entt::entity who = entt::null; // the one it is refused to
    items::Refusal why;
};
[[nodiscard]] cm::expected<void, Unfit> exchange(MapCopy& m, entt::entity a, Deal const& first, entt::entity b, Deal const& second);
// A line of its chat for each place.
void tell_got(MapCopy& m, entt::entity who, Deal const& deal, std::span<const Got> got);
// How many of `count` it has room for, and may have.
[[nodiscard]] std::uint32_t room_for(MapCopy& m, entt::entity who, std::uint32_t entry, std::uint32_t count);

// --- For who asks something new of its items ---

// All that it has, for the rules: a copy.
[[nodiscard]] items::Holdings holdings(MapCopy& m, entt::entity who);
// It, as the rules ask it.
class Who final : public items::Wearer
{
public:
    Who(MapCopy const& m, entt::entity who);
    [[nodiscard]] std::uint32_t skill(std::uint32_t line) const override;
    [[nodiscard]] bool knows(std::uint32_t spell) const override;
    [[nodiscard]] std::uint32_t faction_rank(std::uint32_t faction) const override;

private:
    MapCopy const& m_map;
    entt::entity m_who;
    link::msg::gen::CharacterRows const& m_rows;
};
// Makes it what `after` says, from `before`, what it is; a gain is one of the deal's. A refusal changes nothing.
struct Applied
{
    std::vector<Got> got;
    bool changed = false;
};
[[nodiscard]] cm::expected<Applied, items::Refusal> apply(
    MapCopy& m, entt::entity who, items::Holdings const& before, items::Holdings const& after, Deal const* deal);
// One of the items at the store `item`, of a player: no more than that changes of it, and it is told and kept as the rest.
// The charges that are left of one of its spells: those of a new one are below 0 when it goes with the last of them. 0: none.
[[nodiscard]] std::int32_t charges_of(MapCopy const& m, entt::entity who, std::uint64_t item, std::uint8_t which);
void spend_a_charge_of(MapCopy& m, entt::entity who, std::uint64_t item, std::uint8_t which);
void bind(MapCopy& m, entt::entity who, std::uint64_t item);
// What the screen of its characters shows of this slot, one of those it wears or of its bags, when it is out. Null: nothing.
void note_outfit(MapCopy& m, entt::entity who, std::uint8_t slot, OwnItem const* item);
// The refusal, about these items (their GUIDs for the clients; 0: none).
void tell_refusal(MapCopy const& m, entt::entity who, items::Refusal const& refusal, std::uint64_t item = 0, std::uint64_t other = 0);
[[nodiscard]] bool has_item(MapCopy const& m, entt::entity who, std::uint64_t item); // its number at the store
[[nodiscard]] std::uint64_t guid_of(MapCopy const& m, entt::entity who, items::Held const* held);
// Whether the cards of the items are there, for this version.
[[nodiscard]] bool items_known(Shared const& shared);
// It changed its ammunition.
void changed_worn(MapCopy& m, entt::entity who);

// Whoever has not had what its race and its class begin with is given it, once. Not now, the numbers to come not being there: a little later.
void give_outfit(MapCopy& m, entt::entity who);

// Its bank is open where it stands: until it goes away. A banker's step, when there are some.
void open_bank(MapCopy& m, entt::entity who);
[[nodiscard]] bool at_bank(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
