// SPDX-License-Identifier: MIT
// The rules of what a character carries: a Holdings is what it has, item by item, each at its place; a request (swap, split, equip, destroy,
// gain...) changes it, or answers why not. Nothing else: no world, no network, no clock. The world works on a copy: a request refused leaves
// nothing half done, and what changed is the difference of the two.
//
// The order of what is looked at, and the answer to each refusal, are those of the official servers wherever they are known:
//   - a given bag (or the backpack) that is full refuses, bag_full: the others are not tried;
//   - a two-handed weapon dropped on the main hand while the off hand holds something is refused, no_free_slot, though the bags have room;
//     put on by itself (a right click), what both hands held goes to the bags;
//   - a bag that is not empty dropped in another: bag_in_bag, not not_empty;
//   - a bag put on by itself with its four slots taken: no_bag_slot, not not_equippable;
//   - what does not go where it is dropped: wrong_slot, not not_equippable.
// Ours, on purpose:
//   - why an item may not be worn is said: its level, its skill...
//   - moving what one has never asks how many one may have (their number does not change): only gain() does;
//   - the room for what leaves the hands counts the place the weapon leaves.
//
// The bank's places are refused unless the bank is open (Wearer::at_bank).
// Not here yet: an item being looted (Held::fixed is where that stops it); the limits by category of 3.3.5a; a unique gem in what
// is worn.
#pragma once

#include "game/client/packets/Inventory.h"
#include "game/items/Kinds.h"
#include "game/items/Slots.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::items
{

using Place = client::InventoryPlace;

// The client's numbers (InventoryResult), the same in the three versions but for those said.
enum class InventoryError : std::uint8_t
{
    level = 1,
    skill = 2,
    wrong_slot = 3,
    bag_full = 4,
    bag_in_bag = 5,
    only_ammo = 7,
    proficiency = 8,
    never = 10,
    no_free_slot = 12,
    two_handed = 13,
    dual_wield = 14,
    wrong_bag = 16, // the client says which kind of bag: Refusal::bag
    too_many = 17,
    no_bag_slot = 18,
    cannot_stack = 19,
    not_equippable = 20,
    cannot_swap = 21,
    not_found = 23,
    not_destroyable = 24,
    split_too_many = 26,
    cannot_split = 27,
    no_money = 29,
    not_empty = 31,
    one_quiver = 33,
    bank_slot_not_bought = 34,
    far_from_bank = 35,
    stunned = 37,
    dead = 38,
    not_now = 39,
    one_pouch = 42,
    full = 50,
    bank_full = 51,
    nothing = 59, // both items as they were (2.4.3: 82, 3.3.5a: 83, without a message)
    not_in_combat = 60,
    rank = 63,
    reputation = 64,
    no_turn_ins = 68, // since 2.x, as the three below: 1.12.1 has no such price
    no_honor = 69,
    no_arena = 70,
    rating = 80,
    unique_worn = 67, // since 2.x; 1.12.1: not_equippable
    too_much_money = 77, // since 2.x
};

struct Refusal
{
    InventoryError error = InventoryError::not_now;
    std::uint8_t bag = 0;     // the bag it was to go in
    std::uint32_t detail = 0; // the level asked

    friend bool operator==(Refusal const&, Refusal const&) = default;
};
using Checked = cm::expected<void, Refusal>;

// Who carries them, as it is now.
class Wearer
{
public:
    virtual ~Wearer() = default;
    [[nodiscard]] virtual std::uint32_t skill(std::uint32_t line) const = 0; // 0: it does not have it
    [[nodiscard]] virtual bool knows(std::uint32_t spell) const = 0;
    [[nodiscard]] virtual std::uint32_t faction_rank(std::uint32_t faction) const = 0; // 0 hated to 7 exalted

    std::uint8_t class_id = 0;
    std::uint8_t race = 0;
    std::uint8_t team = 0; // 1 the Horde, 2 the Alliance
    std::uint32_t level = 1;
    std::uint32_t honor_rank = 0;
    bool dead = false;
    bool stunned = false; // or logging out
    bool in_combat = false;
    bool busy = false; // a spell being cast
    bool dual_wield = false;
    bool titan_grip = false;
    bool at_bank = false;
    std::uint8_t bank_bag_slots = 0; // bought
};

struct Held
{
    static constexpr std::uint32_t none = 0xFFFFFFFF;

    std::uint64_t id = 0; // its durable id; 0: born of the request, to be drawn
    ItemKind const* kind = nullptr;
    std::uint32_t count = 1; // 0: gone
    Place place;
    bool placed = true;  // false: its row is out of every place its version has (kept as it is)
    bool bound = false;
    bool single = false; // unlike another of its kind (a text, a random property, an enchantment): never merged
    bool fixed = false;  // rows hang on it that are in no place, or it is not its to move: stays in its own slots
    bool shown = false;  // to another player, in the window of a trade: nothing is put on it, it is not used; that it stays is the caller's
    std::uint32_t split_from = none; // born of a split: the item it left
    std::uint32_t gained = none;     // born of gain(): its number
};

class Holdings
{
public:
    explicit Holdings(link::Expansion expansion) noexcept;

    // Before any request: an item it has. Two at one place: the second is kept out of every place.
    void add(Held item);
    [[nodiscard]] std::span<const Held> items() const noexcept { return m_items; }
    [[nodiscard]] Held const* at(Place place) const noexcept;
    // Whether the version has that place, the bag it is in being there.
    [[nodiscard]] bool valid(Place place) const noexcept;
    // Its own slot is one for a bag that is open: what is in the bag has its places there.
    [[nodiscard]] bool takes_bag(std::uint8_t slot) const noexcept { return bag_number(slot) >= 0; }
    [[nodiscard]] std::uint32_t count_of(std::uint32_t entry) const noexcept;

    // The requests of the client. After one is refused, the Holdings are not to be used any more.
    Checked swap(Place from, Place to, Wearer const& who);
    Checked equip(Place from, Wearer const& who); // where it goes by itself
    // In a bag, or anywhere (Place::anywhere).
    Checked store(Place from, std::uint8_t bag, Wearer const& who);
    Checked split(Place from, Place to, std::uint32_t count, Wearer const& who);
    Checked destroy(Place from, std::uint32_t count, Wearer const& who); // count 0: all of it
    // What is there may be used, as far as the item says: worn if it is one to wear.
    [[nodiscard]] Checked may_use(Place from, Wearer const& who) const;
    // The ammunition it is to use: whether it may (0 is the caller's).
    [[nodiscard]] Checked may_use_ammo(std::uint32_t entry, Wearer const& who) const;

    // What the server gives and takes.
    // `count` of a kind, in as many stacks as it needs, first on those it has: `like` says the rest of each new one.
    Checked gain(Held const& like, std::uint32_t count, std::uint32_t number);
    // One stack that is never shared out, as the letters give them: all of it on one that has room for all, else in a free place.
    Checked gain_whole(Held const& like, std::uint32_t count, std::uint32_t number);
    // The same as gain(), one stack of it at a place (a purchase dropped there): on what is there if it is alike, or worn; what
    // does not fit there, anywhere.
    Checked gain_at(Held const& like, std::uint32_t count, std::uint32_t number, Place to, Wearer const& who);
    // One of the things a new character has, put on if there is a free place to wear it (that it may is the caller's), else anywhere. How many
    // found no room: they are not given.
    std::uint32_t begin_with(Held const& like, std::uint32_t count, std::uint32_t number, Wearer const& who);
    // At a bank: from what it carries to the bank; from the bank to what it carries.
    Checked deposit(Place from, Wearer const& who);
    Checked withdraw(Place from, Wearer const& who);
    Checked lose(std::uint64_t id, std::uint32_t count); // 0: all of it

    // Nothing in two places, nothing in a bag that is not there, a count its stack holds. What the door asks of every
    // result before it writes it.
    [[nodiscard]] bool sound() const noexcept;
    // A place of the bank, or of a bag of the bank.
    [[nodiscard]] bool of_bank(Place place) const noexcept;

private:
    static constexpr std::int16_t empty = -1;
    static constexpr std::size_t own_places = 150;
    static constexpr std::size_t bag_places = 36;
    static constexpr std::size_t bag_slots = 11; // the four, then the bank's

    // The first and the end of each range of the character's own slots.
    struct Range
    {
        std::uint8_t first = 0;
        std::uint8_t end = 0;
        [[nodiscard]] constexpr bool has(std::uint8_t slot) const noexcept { return slot >= first && slot < end; }
    };

    [[nodiscard]] std::int16_t* cell(Place place) noexcept;
    [[nodiscard]] std::int16_t const* cell(Place place) const noexcept;
    [[nodiscard]] std::int16_t index_at(Place place) const noexcept;
    [[nodiscard]] int bag_number(std::uint8_t slot) const noexcept; // -1: no bag goes there
    [[nodiscard]] bool bag_slot(Place place) const noexcept;
    [[nodiscard]] bool worn(Place place) const noexcept; // the equipment and the bags in their slots
    [[nodiscard]] bool filled(Held const& item) const noexcept; // a bag with something in it
    [[nodiscard]] bool two_handed_in_main(Wearer const& who) const noexcept;

    void lift(std::size_t i) noexcept;
    void put(std::size_t i, Place place) noexcept;
    void merge(std::size_t from, std::size_t into, std::uint32_t count) noexcept;
    [[nodiscard]] bool merges(Held const& from, Held const& into) const noexcept;

    [[nodiscard]] Checked may_name(Place from, Place to, Wearer const& who) const;
    [[nodiscard]] Checked may_leave(Held const& item, Wearer const& who) const;
    [[nodiscard]] Checked may_wear(ItemKind const& kind, Wearer const& who) const;
    // `i`, lifted, may be worn at `slot`; `freeing`: the off hand is emptied by who asks.
    [[nodiscard]] Checked may_equip(std::size_t i, std::uint8_t slot, Wearer const& who, bool freeing) const;
    [[nodiscard]] Checked fits(ItemKind const& kind, Place place) const;
    Checked place_at(std::size_t i, Place to, Wearer const& who); // empty; worn or not
    // `i`, lifted, on others of its kind then in a free place. `apart`: not on that one.
    Checked store_in(std::size_t i, std::uint8_t bag, std::uint32_t apart = Held::none);
    Checked store_anywhere(std::size_t i, std::uint32_t apart = Held::none);
    // The bags of those slots that take the kind, the ones made for it first; how many of those.
    struct Bags
    {
        std::array<std::uint8_t, 7> slots{};
        std::size_t special = 0;
        std::size_t count = 0;
    };
    [[nodiscard]] Bags bags_for(ItemKind const& kind, Range slots) const noexcept;
    [[nodiscard]] bool free_bag(Bags const& bags, std::size_t from, std::size_t to, Place& found) const noexcept;
    [[nodiscard]] Checked may_gain(ItemKind const& kind, std::uint32_t count) const;
    std::size_t birth(Held const& like, std::uint32_t count, std::uint32_t number);
    void fill(std::size_t i, std::uint8_t bag, Range slots, std::uint32_t apart) noexcept;
    void fill_own(std::size_t i, std::uint32_t apart) noexcept; // the keys, the tokens, the backpack
    [[nodiscard]] bool free_in(std::uint8_t bag, Range slots, Place& found) const noexcept;
    [[nodiscard]] bool free_ring(ItemKind const& kind, Place& found) const noexcept; // the keys', the tokens'
    // What is in one bag goes in the other, both lifted, from its first place on.
    Checked exchange(std::size_t full, std::size_t with);
    [[nodiscard]] ItemKind const* bag_kind(std::uint8_t bag) const noexcept; // null: no bag there

    link::Expansion m_expansion;
    Range m_bank;
    Range m_bank_bags;
    Range m_keys;
    Range m_tokens; // 3.3.5a's
    std::vector<Held> m_items;
    std::array<std::int16_t, own_places> m_own{};
    using Contents = std::array<std::int16_t, bag_places>;
    std::array<Contents, bag_slots> m_in{};
    struct Carried // what is in a bag that is lifted
    {
        std::size_t bag = 0;
        Contents contents{};
    };
    std::vector<Carried> m_carried;
};

// The slots an item may be worn in, for its class (a relic): the first free one is taken, else the first.
struct WornSlots
{
    std::array<std::uint8_t, 4> slots{};
    std::uint8_t count = 0;
};
[[nodiscard]] WornSlots worn_slots(ItemKind const& kind, std::uint8_t class_id, bool dual_wield,
                                   bool titan_grip) noexcept;
// Whether the bag takes the item, by their kinds.
[[nodiscard]] bool goes_in_bag(ItemKind const& kind, ItemKind const& bag) noexcept;

} // namespace cm::items
