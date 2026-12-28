// SPDX-License-Identifier: MIT
// The card of an item: what the client shows of it (its icon, its name, its tooltip) and knows of its use. A client asks
// it for each item its cache (WDB/itemcache.wdb) lacks, once: until it has the answer, the item has neither name nor icon.
//
//   CMSG_ITEM_QUERY_SINGLE           u32 item (1.12.1: a u64 GUID follows, not read)
//   SMSG_ITEM_QUERY_SINGLE_RESPONSE  the card, in the order below; an item that is not: u32 item | 0x80000000, alone
//                                    (the official servers', 2.3.0)
//   CMSG_ITEM_NAME_QUERY             u32 item, u64 GUID (0): the items another player wears
//   SMSG_ITEM_NAME_QUERY_RESPONSE    u32 item, its name, u32 inventory type; 1.12.1 has no type; an item that is not: u32
//                                    item | 0x80000000, alone (write_no_item)
//
// Both are always answered: the client asks once, 1.12.1's never again before it is started anew.
//
// What differs:
//   1.12.1   the name four times (2.x and later: once, then three empty ones); no sound subclass, suffix, totem, socket,
//            gem, disenchanting, armour damage, duration; the subclass 0 for what its ItemSubClass.dbc lacks (every
//            consumable; the trade goods above 3); the bag family by its number, not as a mask
//   3.3.5a   a second word of flags, the number of its stats, then those only, the scaling stats, 2 damages instead of 5,
//            the limit category, the holiday; "no limit" (-1) of a stack or a count is the greatest number
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

// The numbers of a card, by the client's meanings; only 32-bit members.
struct ItemNumbers
{
    struct Stat
    {
        std::int32_t type = -1; // none
        std::int32_t value = 0;
    };
    struct Damage
    {
        float min = 0;
        float max = 0;
        std::uint32_t school = 0;
    };
    struct Spell
    {
        std::uint32_t spell = 0;
        std::uint32_t trigger = 0;
        std::int32_t charges = 0;
        std::int32_t cooldown_ms = -1; // -1: the spell's own
        std::uint32_t category = 0;
        std::int32_t category_cooldown_ms = -1;
    };

    std::uint32_t item_class = 0;
    std::uint32_t item_subclass = 0;
    std::int32_t sound_override_subclass = -1; // none
    std::uint32_t display_id = 0;
    std::uint32_t quality = 0;
    std::uint32_t flags = 0;
    std::uint32_t flags_2 = 0;
    std::uint32_t buy_price = 0;
    std::uint32_t sell_price = 0;
    std::uint32_t inventory_type = 0;
    std::int32_t class_mask = -1; // every class
    std::int32_t race_mask = -1;  // every race
    std::uint32_t item_level = 0;
    std::uint32_t required_level = 0;
    std::uint32_t required_skill = 0;
    std::uint32_t required_skill_rank = 0;
    std::uint32_t required_spell = 0;
    std::uint32_t required_honor_rank = 0;
    std::uint32_t required_city_rank = 0;
    std::uint32_t required_reputation_faction = 0;
    std::uint32_t required_reputation_rank = 0;
    std::int32_t max_count = 0; // -1: no limit
    std::int32_t stackable = 0; // -1: no limit
    std::uint32_t container_slots = 0;
    std::uint32_t stats_count = 0; // 3.3.5a
    std::array<Stat, 10> stats{};
    std::uint32_t scaling_stat_distribution = 0;
    std::uint32_t scaling_stat_value = 0;
    std::array<Damage, 5> damages{};
    std::int32_t armor = 0;
    std::array<std::int32_t, 6> resistances{}; // holy, fire, nature, frost, shadow, arcane
    std::uint32_t delay_ms = 0;
    std::uint32_t ammo_type = 0;
    float ranged_mod_range = 0;
    std::array<Spell, 5> spells{};
    std::uint32_t bonding = 0;
    std::uint32_t page_text = 0;
    std::uint32_t language = 0;
    std::uint32_t page_material = 0;
    std::uint32_t start_quest = 0;
    std::uint32_t lock = 0;
    std::int32_t material = 0;
    std::uint32_t sheath = 0;
    std::uint32_t random_property = 0;
    std::uint32_t random_suffix = 0;
    std::uint32_t block = 0;
    std::uint32_t item_set = 0;
    std::uint32_t max_durability = 0;
    std::uint32_t area = 0;
    std::uint32_t map = 0;
    std::uint32_t bag_family = 0; // a mask: the bit of a family is its number less one
    std::uint32_t totem_category = 0;
    std::array<std::uint32_t, 3> sockets{}; // their colours
    std::uint32_t socket_bonus = 0;
    std::uint32_t gem_properties = 0;
    std::int32_t required_disenchant_skill = -1; // none
    float armor_damage_modifier = 0;
    std::uint32_t duration_s = 0;
    std::uint32_t limit_category = 0;
    std::uint32_t holiday = 0;
};

struct ItemCard
{
    std::uint32_t entry = 0;
    std::string_view name;
    std::string_view description;
    ItemNumbers numbers;
};

// The item asked.
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_item_query(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_item_name_query(std::span<const std::uint8_t> body);

// Its texts cut to what the client holds (Texts.h); 10 stats at most, whatever stats_count says.
[[nodiscard]] std::vector<std::uint8_t> write_item_card(ItemCard const& card);
[[nodiscard]] std::vector<std::uint8_t> write_no_item(std::uint32_t entry);
[[nodiscard]] std::vector<std::uint8_t> write_item_name(std::uint32_t entry, std::string_view name,
                                                        std::uint32_t inventory_type);

} // namespace cm::client
