// SPDX-License-Identifier: MIT
// A character with its items in a world, as its client plays it: the items of the tests, the requests, what its client holds from the updates
// it gets, and whether all of it agrees.
#pragma once

#include "map/World.h"
#include "map/world/Items.h"
#include "map/world/Shared.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/link/msg/RowOps.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace cm::map::test
{

using namespace std::chrono_literals;
using client::Field;
using client::Opcode;
using link::Expansion;
using Refused = items::InventoryError;
namespace gen = link::msg::gen;

inline constexpr std::uint8_t own = 255;
inline constexpr std::int32_t shirt = 38;
inline constexpr std::int32_t sword = 25;      // main hand
inline constexpr std::int32_t shield = 2362;   // binds when equipped
inline constexpr std::int32_t arrow = 2512;    // 1 000 a stack
inline constexpr std::int32_t quiver = 2101;   // 6 places
inline constexpr std::int32_t chest = 60200;   // 200 armour, 10 stamina, 5 strength
inline constexpr std::int32_t bag6 = 61001;
inline constexpr std::int32_t bag4 = 61002;
inline constexpr std::int32_t herb_bag = 61003;
inline constexpr std::int32_t herb = 61004;    // 20 a stack
inline constexpr std::int32_t a_key = 61005;
inline constexpr std::int32_t claymore = 61006; // two hands
inline constexpr std::int32_t blade = 61007;    // one hand, either
inline constexpr std::int32_t orb = 61008;      // held in the off hand
inline constexpr std::int32_t ring_level = 61009;
inline constexpr std::int32_t ring_mage = 61010;
inline constexpr std::int32_t ring_unique = 61011;
inline constexpr std::int32_t totem = 61012;    // its player may not destroy it
inline constexpr std::int32_t relic_one = 61013; // one at most, bound when picked up
inline constexpr std::int32_t cloth = 61014;    // 5 a stack
inline constexpr std::int32_t ring_boe = 61015;
inline constexpr std::int32_t ring_exalted = 61017;
inline constexpr std::int32_t ring_smith = 61018;
inline constexpr std::int32_t ring_spell = 61019;
inline constexpr std::int32_t pouch = 61020;
inline constexpr std::int32_t trinket = 61022;    // an aura its wearer shows: 100 of health
inline constexpr std::int32_t plate_helm = 61021; // a skill it does not have

// 25 a sword, 38 a shirt... as they are in the game; from 61001 on, made up here.
inline constexpr char const* cards = R"(# entry, name, description, numbers
25	Worn Shortsword		item_class=2 item_subclass=7 display_id=1542 inventory_type=21 stackable=1 max_durability=20 delay_ms=1900 damage_min_1=1 damage_max_1=3
38	Recruit's Shirt		item_class=4 display_id=9891 inventory_type=4 stackable=1
39	Recruit's Pants		item_class=4 item_subclass=1 display_id=9892 inventory_type=7 stackable=1 max_durability=25
117	Tough Jerky		item_subclass=5 display_id=2473 stackable=20 buy_count=5 spell_1=433 spell_charges_1=-1 spell_category_1=11
159	Refreshing Spring Water		display_id=18084 stackable=20 buy_count=5 spell_1=430 spell_charges_1=-1 spell_category_1=59
2101	Light Quiver		item_class=11 item_subclass=2 display_id=21328 inventory_type=18 stackable=1 container_slots=6
2362	Worn Wooden Shield		item_class=4 item_subclass=6 display_id=18730 inventory_type=14 stackable=1 max_durability=20 bonding=2 armor=5 block=1
2512	Rough Arrow		item_class=6 item_subclass=2 display_id=5996 inventory_type=24 stackable=1000 buy_count=200 bag_family=1
6948	Hearthstone		item_class=15 display_id=6418 stackable=1 max_count=1 bonding=1 spell_1=8690
60200	A chest of plate		item_class=4 item_subclass=4 display_id=1 inventory_type=5 stackable=1 max_durability=100 armor=200 stat_type_1=7 stat_value_1=10 stat_type_2=4 stat_value_2=5
61001	A bag of six		item_class=1 display_id=11 inventory_type=18 stackable=1 container_slots=6
61002	A bag of four		item_class=1 display_id=12 inventory_type=18 stackable=1 container_slots=4
61003	A bag for herbs		item_class=1 item_subclass=2 display_id=13 inventory_type=18 stackable=1 container_slots=6
61004	A herb		item_class=7 display_id=14 stackable=20 bag_family=32
61005	A key		item_class=13 display_id=15 stackable=1 bag_family=256
61006	A claymore		item_class=2 item_subclass=8 display_id=16 inventory_type=17 stackable=1 max_durability=40
61007	A blade		item_class=2 item_subclass=7 display_id=17 inventory_type=13 stackable=1 max_durability=30
61008	An orb		item_class=4 display_id=18 inventory_type=23 stackable=1
61009	A ring of level 10		item_class=4 display_id=19 inventory_type=11 stackable=1 required_level=10
61010	A ring of a mage		item_class=4 display_id=20 inventory_type=11 stackable=1 class_mask=128
61011	A ring worn once		item_class=4 display_id=21 inventory_type=11 stackable=1 flags=524288
61012	A totem		item_class=15 display_id=22 stackable=1 flags=32
61013	A relic		item_class=15 display_id=23 stackable=1 max_count=1 bonding=1
61014	Some cloth		item_class=7 display_id=24 stackable=5
61015	A ring that binds		item_class=4 display_id=25 inventory_type=11 stackable=1 bonding=2
61017	A ring for the exalted		item_class=4 display_id=26 inventory_type=11 stackable=1 required_reputation_faction=72 required_reputation_rank=7
61018	A ring of a smith		item_class=4 display_id=27 inventory_type=11 stackable=1 required_skill=43 required_skill_rank=200
61019	A ring of a spell		item_class=4 display_id=28 inventory_type=11 stackable=1 required_spell=99999
61020	A pouch		item_class=11 item_subclass=3 display_id=29 inventory_type=18 stackable=1 container_slots=4 bag_family=2
61021	A helm of plate		item_class=4 item_subclass=4 display_id=30 inventory_type=1 stackable=1
61022	A trinket		item_class=4 display_id=31 inventory_type=12 stackable=1 spell_1=60106 spell_trigger_1=1
)";

inline gen::ItemRow& put(gen::CharacterRows& rows, std::uint8_t slot, std::int32_t entry, std::int32_t count = 1, std::int64_t container = 0)
{
    gen::ItemRow row;
    row.item_id = 1000 + std::ssize(rows.item);
    row.container = container;
    row.slot = slot;
    row.entry = entry;
    row.stack_count = count;
    row.durability = 20;
    rows.item.push_back(row);
    return rows.item.back();
}

// A human warrior of level 1 with the skills to wear mail, a shield, swords of one and two hands.
inline Character character(Guid guid = 1)
{
    Character out;
    out.identity.guid = guid;
    out.identity.name = "Player";
    out.identity.race = 1;
    out.identity.class_id = 1;
    out.place.zone_id = 12;
    out.place.pos_z = 10;
    out.progress.money = 100;
    out.progress.health = 60;
    out.rows.character_sheet.emplace().outfit_given = true;
    for (auto const skill : {43, 55, 433, 415})
        out.rows.character_skill.push_back({.skill_id = static_cast<decltype(gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 1, .skill_max = 5});
    return out;
}

struct Sent
{
    std::vector<std::uint64_t> to;
    Opcode opcode{};
    Bytes body;
};

// What a client holds: the values of each object, as the updates made them.
struct Client
{
    std::map<std::uint64_t, std::map<std::uint32_t, std::uint32_t>> objects;
    std::vector<std::string> blocks; // of the last update: "values <guid>", "create <guid>"
    std::vector<client::InventoryFailure> failures;
    std::vector<std::uint64_t> destroyed;

    static std::uint64_t packed(bytes::Reader& r)
    {
        auto const mask = r.u8();
        std::uint64_t guid = 0;
        for (unsigned i = 0; i < 8; ++i)
            if ((mask >> i & 1) != 0)
                guid |= std::uint64_t{r.u8()} << (8 * i);
        return guid;
    }
    void values(bytes::Reader& r, std::uint64_t guid)
    {
        std::vector<std::uint32_t> mask(r.u8());
        for (auto& word : mask)
            word = r.u32();
        for (std::uint32_t i = 0; i < 32 * mask.size(); ++i)
            if ((mask[i / 32] >> (i % 32) & 1) != 0)
                objects[guid][i] = r.u32();
    }
    void update(Bytes const& body)
    {
        blocks.clear();
        bytes::Reader r{body};
        auto const count = r.u32();
        if (client::before(Expansion::wotlk))
            r.u8();
        for (std::uint32_t n = 0; n < count && r.ok(); ++n)
        {
            auto const kind = r.u8();
            auto const guid = packed(r);
            if (kind != 0)
            {
                // Read whole by the client package; here, only the items' blocks (no movement).
                auto const type = r.u8();
                if (type != 1 && type != 2)
                    return; // another player, a creature: not an item
                BOOST_TEST(kind == 3U); // born while it is in the world
                if (client::since(Expansion::wotlk))
                {
                    r.u16();
                    r.u32();
                }
                else
                {
                    r.u8();
                    r.u32();
                    if (client::since(Expansion::tbc))
                        r.u32();
                }
                BOOST_TEST(!objects.contains(guid));
                blocks.push_back("create " + std::to_string(guid));
            }
            else if (guid < world::items_guid && !objects.contains(guid))
            {
                values(r, guid); // another player: its items are not told
                objects.erase(guid);
                continue;
            }
            else
            {
                BOOST_TEST(objects.contains(guid));
                blocks.push_back("values " + std::to_string(guid));
            }
            values(r, guid);
        }
        BOOST_TEST(r.at_end());
    }
    // Everything sent to its session, in order.
    void read(std::vector<Sent> const& all_sent, std::uint64_t session)
    {
        for (auto const& s : all_sent)
        {
            if (std::ranges::find(s.to, session) == s.to.end())
                continue;
            if (s.opcode == Opcode::SMSG_UPDATE_OBJECT)
            {
                if (objects.empty())
                {
                    auto const made = client::read_create_objects(s.body);
                    BOOST_TEST_REQUIRE(made.has_value(), (made ? std::string{} : made.error()));
                    for (auto const& o : *made)
                    {
                        auto& mine = objects[o.guid];
                        for (std::uint32_t i = 0; i < o.set.size(); ++i)
                            if (o.set[i])
                                mine[i] = o.values[i];
                    }
                }
                else
                    update(s.body);
            }
            else if (s.opcode == Opcode::SMSG_DESTROY_OBJECT)
            {
                bytes::Reader r{s.body};
                auto const guid = r.u64();
                if (guid < world::items_guid)
                    continue; // another player
                BOOST_TEST(objects.erase(guid) == 1U);
                destroyed.push_back(guid);
            }
            else if (s.opcode == Opcode::SMSG_INVENTORY_CHANGE_FAILURE)
            {
                bytes::Reader r{s.body};
                client::InventoryFailure f;
                f.error = r.u8();
                if (f.error == 1 && client::before(Expansion::tbc))
                    f.detail = r.u32();
                f.item = r.u64();
                f.other = r.u64();
                f.bag = r.u8();
                if (f.error == 1 && client::since(Expansion::tbc))
                    f.detail = r.u32();
                BOOST_TEST(r.at_end());
                failures.push_back(f);
            }
        }
    }
    [[nodiscard]] std::uint32_t word(std::uint64_t guid, Field name, std::uint32_t offset = 0) const
    {
        auto const object = objects.find(guid);
        if (object == objects.end() || !client::present(name))
            return 0;
        auto const it = object->second.find(client::slot(name).value().position + offset);
        return it == object->second.end() ? 0 : it->second;
    }
    [[nodiscard]] std::uint64_t guid(std::uint64_t of, Field name, std::uint32_t offset = 0) const
    {
        return word(of, name, offset) | std::uint64_t{word(of, name, offset + 1)} << 32;
    }
    // The item it sees there, 0: none.
    [[nodiscard]] std::uint64_t at(std::uint32_t player, std::uint8_t bag, std::uint8_t slot) const
    {
        if (bag == own)
        {
            auto const place = world::slot_field(slot).value();
            return guid(player, place.name, place.offset);
        }
        return guid(at(player, own, bag), Field::CONTAINER_FIELD_SLOT_1, 2U * slot);
    }
};

struct Play
{
    client::VersionOf scope;
    Expansion expansion;
    std::vector<std::string> notes; // warnings and errors; written by the log's thread, until it ends
    cm::log::Log log;
    std::shared_ptr<Tables> tables = std::make_shared<Tables>(gamedata::StartStats::parse("* * 1 60 0 400\n* * * 50 120 400").value());
    std::unique_ptr<World> world;
    Clock::time_point now{1000h};
    Client client; // of the character 1, whose session is 101
    std::vector<Sent> sent; // by the last request, its turn too
    std::vector<Sent> held;

    explicit Play(Expansion e, Character who, std::uint64_t first_id = 5000) : scope{e}, expansion{e}
    {
        log.add_function({.level = cm::log::Level::warning, .pattern = "%v", .channels = {}, .call = [this](cm::log::Level, std::string_view line) { notes.emplace_back(line); }});
        tables->set_item_cards(e, gamedata::ItemCards::parse(cards).value());
        start();
        if (first_id != 0)
            world->give_item_ids(first_id, 1'000'000);
        enter(std::move(who));
        tick();
        client.failures.clear();
    }
    void start()
    {
        world.reset();
        held.clear();
        world = std::make_unique<World>(expansion, tables, log,
            World::Handlers{.send =
                                [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    if (client::present(opcode))
                                        held.push_back({{to.begin(), to.end()}, opcode, body});
                                },
                .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}});
    }
    void enter(Character who)
    {
        auto const guid = who.identity.guid;
        BOOST_REQUIRE(world->enter(100 + guid, std::move(who), {.security = 2}, now));
    }
    void tick()
    {
        now += 100ms;
        world->turn(now);
        sent = std::exchange(held, {});
        client.read(sent, 101);
    }
    void post(Opcode opcode, Bytes const& body, Guid guid = 1) { world->packet(guid, client::wire(opcode).value(), body, now); }
    [[nodiscard]] world::Shared& shared() const { return world::shared_of(*world); }
    [[nodiscard]] world::MapCopy& m(Guid guid = 1) const { return *shared().players.at(guid); }
    [[nodiscard]] entt::entity e(Guid guid = 1) const { return m(guid).find(guid); }
    [[nodiscard]] std::uint64_t ids_left() const { return world->item_ids_left(); }
    void set(Field name, std::uint32_t value) const { m().set(e(), name, value, m().by(e())); }
    void knows(std::int32_t spell) const { rows().character_spell.push_back({.spell_id = spell}); }
    [[nodiscard]] cm::expected<std::vector<world::Got>, items::Refusal> settle(world::Deal const& deal) const { return world::settle(m(), e(), deal); }
    [[nodiscard]] world::Deal::Gain gain(std::int32_t entry, std::uint32_t count) const { return world::fresh(m(), static_cast<std::uint32_t>(entry), count).value(); }
    // One request, played: the code it is refused with, 0 taken.
    int ask(Opcode opcode, Bytes const& body)
    {
        client.failures.clear();
        client.destroyed.clear();
        client.blocks.clear();
        post(opcode, body);
        tick();
        BOOST_TEST_REQUIRE(client.failures.size() <= 1U);
        return client.failures.empty() ? 0 : client.failures.front().error;
    }
    // As typed in its chat, played.
    void command(std::string const& line)
    {
        post(Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = line}).value());
        tick();
    }
    int swap(std::uint8_t to_bag, std::uint8_t to, std::uint8_t from_bag, std::uint8_t from)
    {
        return ask(Opcode::CMSG_SWAP_ITEM, {to_bag, to, from_bag, from});
    }
    int swap_own(std::uint8_t from, std::uint8_t to)
    {
        return ask(Opcode::CMSG_SWAP_INV_ITEM, expansion == Expansion::wotlk ? Bytes{to, from} : Bytes{from, to});
    }
    int equip(std::uint8_t bag, std::uint8_t slot) { return ask(Opcode::CMSG_AUTOEQUIP_ITEM, {bag, slot}); }
    int store(std::uint8_t bag, std::uint8_t slot, std::uint8_t to)
    {
        return ask(Opcode::CMSG_AUTOSTORE_BAG_ITEM, {bag, slot, to});
    }
    [[nodiscard]] Bytes counted(Bytes body, std::uint32_t count, bool padded) const
    {
        body.push_back(static_cast<std::uint8_t>(count));
        if (expansion == Expansion::wotlk || padded)
            for (unsigned i = 1; i < 4; ++i)
                body.push_back(expansion == Expansion::wotlk ? static_cast<std::uint8_t>(count >> (8 * i)) : std::uint8_t{0});
        return body;
    }
    int split(std::uint8_t from_bag, std::uint8_t from, std::uint8_t to_bag, std::uint8_t to, std::uint32_t count)
    {
        return ask(Opcode::CMSG_SPLIT_ITEM, counted({from_bag, from, to_bag, to}, count, false));
    }
    int destroy(std::uint8_t bag, std::uint8_t slot, std::uint32_t count = 0)
    {
        return ask(Opcode::CMSG_DESTROYITEM, counted({bag, slot}, count, true));
    }

    [[nodiscard]] gen::CharacterRows& rows() const { return m().registry().get<Character>(e()).rows; }
    [[nodiscard]] gen::ItemRow const* at(std::uint8_t bag, std::uint8_t slot) const
    {
        std::int64_t container = 0;
        if (bag != own)
        {
            auto const* in = at(own, bag);
            if (!in)
                return nullptr;
            container = in->item_id;
        }
        for (auto const& row : rows().item)
            if (row.container == container && row.slot == slot)
                return &row;
        return nullptr;
    }
    [[nodiscard]] std::int32_t entry(std::uint8_t bag, std::uint8_t slot) const
    {
        auto const* row = at(bag, slot);
        return row ? row->entry : 0;
    }
    [[nodiscard]] std::int32_t count(std::uint8_t bag, std::uint8_t slot) const
    {
        auto const* row = at(bag, slot);
        return row ? row->stack_count : 0;
    }
    [[nodiscard]] std::uint32_t field(Field name, std::uint16_t word = 0) const
    {
        return m().get(e(), name, word);
    }
    // The rows, the items of the world, what its client holds: the same.
    void check() const
    {
        auto const& inventory = m().registry().get<world::Inventory>(e());
        BOOST_TEST(inventory.items.size() == rows().item.size());
        std::set<std::pair<std::int64_t, int>> places;
        std::set<std::int64_t> seen;
        for (auto const& row : rows().item)
        {
            BOOST_TEST(places.emplace(row.container, row.slot).second);
            BOOST_TEST(seen.insert(row.item_id).second);
            auto const item = std::ranges::find(inventory.items, static_cast<std::uint64_t>(row.item_id), &world::OwnItem::id);
            BOOST_TEST_REQUIRE((item != inventory.items.end()));
            BOOST_TEST(item->slot == row.slot);
            auto const bag = item->bag == 0 ? own : item->bag;
            BOOST_TEST((at(bag, item->slot) == &row));
            auto const guid = item->guid;
            BOOST_TEST(client.at(1, bag, item->slot) == guid);
            BOOST_TEST(client.word(guid, Field::OBJECT_FIELD_ENTRY) == static_cast<std::uint32_t>(row.entry));
            BOOST_TEST(client.word(guid, Field::ITEM_FIELD_STACK_COUNT) == static_cast<std::uint32_t>(row.stack_count));
            BOOST_TEST(client.word(guid, Field::ITEM_FIELD_FLAGS) == static_cast<std::uint32_t>(row.flags));
            BOOST_TEST(client.guid(guid, Field::ITEM_FIELD_CONTAINED) == (bag == own ? 1U : client.at(1, own, bag)));
        }
        // Nothing more for its client, and what it sees named is there.
        BOOST_TEST(std::ranges::count_if(client.objects, [](auto const& one) { return one.first == 1 || one.first >= world::items_guid; }) == std::ssize(rows().item) + 1);
        for (int s = 0; s < 150; ++s)
            if (auto const slot = static_cast<std::uint8_t>(s); world::slot_field(slot))
                if (auto const guid = client.at(1, own, slot); guid != 0)
                    BOOST_TEST(client.objects.contains(guid));
        // What is seen of it, and what the screen of its characters shows, are what a new entry would make of its rows.
        auto const first = client::slot(client::since(Expansion::wotlk) ? Field::PLAYER_VISIBLE_ITEM_1_ENTRYID : Field::PLAYER_VISIBLE_ITEM_1_CREATOR).value().position;
        auto const end = client::slot(Field::PLAYER_FIELD_INV_SLOT_HEAD).value().position;
        auto const worn = [&](world::MapCopy const& of, entt::entity who) {
            std::map<std::uint16_t, std::uint32_t> out;
            for (auto const& one : of.fields(who).all(false))
                if (one.index >= first && one.index < end)
                    out[one.index] = one.value;
            return out;
        };
        World anew{expansion, tables, silent(), World::Handlers{.send = [](std::span<const std::uint64_t>, Opcode, Bytes const&) {}, .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}}};
        BOOST_REQUIRE(anew.enter(101, *world->state(1, now), {}, now));
        auto& there = *world::shared_of(anew).players.at(1);
        BOOST_TEST((worn(there, there.find(1)) == worn(m(), e())));
        std::map<int, std::uint32_t> shown;
        for (auto const& row : rows().character_outfit)
            BOOST_TEST(shown.emplace(row.equip_slot, static_cast<std::uint32_t>(row.display_id)).second);
        for (auto const& row : rows().item)
            if (row.container == 0 && row.slot < 23 && shown.contains(row.slot))
                BOOST_TEST(shown.at(row.slot) == tables->item_cards(expansion)->find(static_cast<std::uint32_t>(row.entry))->numbers.display_id);
        for (auto const& [slot, display] : shown)
            BOOST_TEST((at(own, static_cast<std::uint8_t>(slot)) != nullptr));
    }
    static cm::log::Log& silent()
    {
        static cm::log::Log log;
        return log;
    }
};

inline int code(Refused error)
{
    return static_cast<int>(error);
}

template <class F>
void in_every_version(F&& f)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(link::to_string(expansion))
            f(expansion);
}

// Who keeps the character of a game at random: what cm_store does with what the map writes.
class Keeper
{
public:
    virtual ~Keeper() = default;
    // The character as it is first, ids of its own given to its items; and ids for those to come.
    virtual void begin(Character& who, items::Ids& ids) = 0;
    virtual void write(gen::CharacterChanges const& changes) = 0;
    // As it is kept, by the last write.
    virtual gen::CharacterRows kept() = 0;
    // The map fell: another one loads it, with ids of its own.
    virtual gen::CharacterRows fall(items::Ids& ids) = 0;
};

// In memory, as the contract says cm_store applies a difference.
class Memory final : public Keeper
{
public:
    void begin(Character& who, items::Ids& ids) override
    {
        link::msg::rows::sort(who.rows);
        m_rows = who.rows;
        ids.add(5000, 1'000'000);
    }
    void write(gen::CharacterChanges const& changes) override { link::msg::rows::apply(m_rows, changes); }
    gen::CharacterRows kept() override { return m_rows; }
    gen::CharacterRows fall(items::Ids& /*ids*/) override { return m_rows; }

private:
    gen::CharacterRows m_rows;
};

// What a character has, by its entry; its money at 0.
using Totals = std::map<std::int32_t, std::int64_t>;
inline Totals totals_of(gen::CharacterRows const& rows, std::int64_t money)
{
    Totals all;
    for (auto const& row : rows.item)
        all[row.entry] += row.stack_count;
    all[0] = money;
    std::erase_if(all, [](auto const& entry) { return entry.second == 0; });
    return all;
}

// `requests` at random, honest and not, on what a warrior carries; written now and then, the map falling now and then.
// After each, its items and money are those it should have; every 25, its rows, its fields and what its client holds
// agree; at each write, what is kept is what it has.
inline void play_at_random(Expansion expansion, Keeper& keeper, int requests, unsigned seed = 20261222)
{
    std::mt19937 random{seed + static_cast<unsigned>(expansion)};
    auto const pick = [&](std::uint32_t below) { return static_cast<std::uint32_t>(random() % below); };
    std::vector<std::int32_t> const kinds{herb,  herb,    cloth,    cloth,       arrow, sword,  blade, shield, claymore,
                                          chest, trinket, ring_boe, ring_unique, bag6,  quiver, orb,   a_key,    herb_bag,
                                          herb,  cloth};
    auto who = character();
    who.rows.character_skill.push_back({.skill_id = 293, .skill_value = 1, .skill_max = 1});
    who.rows.character_spell.push_back({.spell_id = 674}); // two weapons
    put(who.rows, 19, bag6);
    put(who.rows, 20, bag4);
    std::uint8_t slot = 23;
    for (auto const entry : kinds)
    {
        auto const stack = entry == herb ? 20U : entry == cloth ? 5U : entry == arrow ? 300U : 1U;
        bool const inside = slot >= 39;
        put(who.rows, inside ? static_cast<std::uint8_t>(slot - 39) : slot, entry,
            static_cast<std::int32_t>(1 + pick(stack)), inside ? 1000 : 0);
        ++slot;
    }
    items::Ids ids;
    keeper.begin(who, ids);
    Play t{expansion, std::move(who), 0};
    std::swap(t.shared().goods.ids, ids);
    auto const now = [&] { return totals_of(t.rows(), t.world->state(1, t.now)->progress.money); };
    auto total = now();
    auto const write = [&] {
        auto rows = t.world->state(1, t.now)->rows;
        rows.character_progress = t.world->state(1, t.now)->progress;
        keeper.write(link::msg::rows::difference(keeper.kept(), rows));
        auto stored = keeper.kept();
        link::msg::rows::sort(stored);
        link::msg::rows::sort(rows);
        BOOST_TEST((stored.item == rows.item));
        BOOST_TEST((stored.item_enchantment == rows.item_enchantment));
        BOOST_TEST((stored.item_spell_charge == rows.item_spell_charge));
        BOOST_TEST((stored.character_outfit == rows.character_outfit));
        BOOST_TEST((totals_of(stored, stored.character_progress->money) == total));
    };
    auto const place = [&]() -> std::pair<std::uint8_t, std::uint8_t> {
        switch (pick(12))
        {
        case 0: return {static_cast<std::uint8_t>(pick(256)), static_cast<std::uint8_t>(pick(256))};
        case 1:
        case 2: return {own, static_cast<std::uint8_t>(pick(19))};
        case 3: return {own, static_cast<std::uint8_t>(19 + pick(4))};
        case 4:
        case 5:
        case 6:
        case 7: return {static_cast<std::uint8_t>(19 + pick(4)), static_cast<std::uint8_t>(pick(6))};
        default: return {own, static_cast<std::uint8_t>(23 + pick(16))};
        }
    };
    int taken = 0;
    int refused = 0;
    int falls = 0;
    for (int n = 0; n < requests; ++n)
    {
        auto [from_bag, from] = place();
        auto [to_bag, to] = place();
        // Mostly something there.
        if (pick(10) != 0 && !t.rows().item.empty())
        {
            auto const& items = t.m().registry().get<world::Inventory>(t.e()).items;
            auto const& item = items[pick(static_cast<std::uint32_t>(items.size()))];
            from_bag = item.bag == 0 ? own : item.bag;
            from = item.slot;
        }
        auto const* source = t.at(from_bag, from);
        int answer = 0;
        auto const what = pick(100);
        if (what < 45)
            answer = t.swap(to_bag, to, from_bag, from);
        else if (what < 50)
            answer = t.swap_own(from, to);
        else if (what < 65)
            answer = t.equip(from_bag, from);
        else if (what < 75)
            answer = t.store(from_bag, from, to_bag);
        else if (what < 90)
            answer = t.split(from_bag, from, to_bag, pick(5) == 0 ? own : to, pick(12));
        else if (what < 92)
        {
            auto const entry = source ? source->entry : 0;
            auto const all = source ? source->stack_count : 0;
            auto const some = pick(4);
            answer = t.destroy(from_bag, from, some);
            if (answer == 0)
                total[entry] -= some == 0 ? all : std::min<std::int64_t>(all, some);
        }
        else if (what < 98)
        {
            auto const entry = kinds[pick(static_cast<std::uint32_t>(kinds.size()))];
            auto const many = 1 + pick(8);
            auto const money = static_cast<std::int64_t>(pick(40)) - 20;
            world::Deal const deal{.gains = {t.gain(entry, many)}, .money = money};
            if (t.settle(deal))
            {
                total[entry] += many;
                total[0] += money;
            }
            t.tick();
        }
        else if (what < 99)
            write();
        else
        {
            auto back = character();
            back.rows = keeper.fall(ids);
            back.progress = *back.rows.character_progress;
            total = totals_of(back.rows, back.progress.money);
            std::swap(t.shared().goods.ids, ids);
            t.start();
            std::swap(t.shared().goods.ids, ids);
            t.client = {};
            t.enter(std::move(back));
            t.tick();
            ++falls;
        }
        (answer == 0 ? taken : refused) += 1;
        std::erase_if(total, [](auto const& entry) { return entry.second == 0; });
        BOOST_TEST_REQUIRE((now() == total), "after request " << n);
        if (n % 25 == 0)
            t.check();
    }
    write();
    t.check();
    BOOST_TEST(taken > requests / 4);
    BOOST_TEST(refused > requests / 10);
    BOOST_TEST(falls > requests / 1000);
    t.log.flush();
    BOOST_TEST(std::ranges::none_of(t.notes, [](std::string const& line) { return line.contains("hold together"); }));
}

} // namespace cm::map::test
