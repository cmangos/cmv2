// SPDX-License-Identifier: MIT
// Two that fight a duel face to face, 1 and 2, with a sword, a shield and a bow, and all that takes the control of a player away; a third one looks on.
#pragma once

#include "map/tests/SpellsPlay.h"

#include "game/client/packets/Combat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Objects.h"
#include "gamedata/ItemCards.h"
#include "map/world/Blows.h"
#include "map/world/Controls.h"
#include "map/world/Fighting.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Swings.h"
#include "rules/Rules.h"
#include "terrain/Terrains.h"

#include <numbers>

namespace cm::map::test
{

namespace f = client::move_flag;

namespace id
{
inline constexpr std::uint32_t stun = 60700;       // 15 s
inline constexpr std::uint32_t short_stun = 60701; // 8 s, of the same group
inline constexpr std::uint32_t roots = 60702;      // of frost; damage breaks them
inline constexpr std::uint32_t silence = 60703;
inline constexpr std::uint32_t both = 60704;       // pacified and silenced
inline constexpr std::uint32_t pacifies = 60705;
inline constexpr std::uint32_t disarms = 60706;    // in 3.3.5a, what shoots too
inline constexpr std::uint32_t prayer = 60707;     // a cast that a silence stops
inline constexpr std::uint32_t whistle = 60708;    // one that it does not
inline constexpr std::uint32_t litany = 60709;     // a channel that it stops
inline constexpr std::uint32_t takes_shield = 60710;
inline constexpr std::uint32_t swordsman = 60711;  // a passive that asks for a sword: more strength
inline constexpr std::uint32_t slow_roots = 60712; // roots, that harm too, as they come and later
inline constexpr std::uint32_t fear = 60713;       // 15 s
inline constexpr std::uint32_t blind = 60714;      // 15 s: it wanders
inline constexpr std::uint32_t sheep = 60715;      // likewise, in this shape
inline constexpr std::uint32_t parade = 60716;     // asks for a sword in hand
inline constexpr std::uint32_t last_of_these = parade;
} // namespace id

namespace unit
{
inline constexpr std::uint32_t silenced = 0x2000;
inline constexpr std::uint32_t pacified = 0x20000;
inline constexpr std::uint32_t stunned = 0x40000;
inline constexpr std::uint32_t disarmed = 0x200000;
inline constexpr std::uint32_t all = silenced | pacified | stunned | disarmed;
} // namespace unit

inline Magic with_controls(Expansion version)
{
    constexpr std::uint8_t itself = 1;
    constexpr std::uint8_t an_enemy = 6;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    auto const make = [&](std::uint32_t number, std::initializer_list<Effect> effects) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto& out = all.emplace_back(spell(number, "Of The Test"));
        out.name = {};
        for (auto const& one : effects)
            add(out, one);
        out.range_index = 5;
        out.duration_index = 8;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    all.reserve(all.size() + 32);
    make(id::stun, {{.effect = 6, .target = an_enemy, .aura = 12}}).mechanic = 12;
    auto& brief = make(id::short_stun, {{.effect = 6, .target = an_enemy, .aura = 12}});
    brief.mechanic = 12;
    brief.duration_index = 31;
    auto& roots = make(id::roots, {{.effect = 6, .target = an_enemy, .aura = 26}});
    auto& slow = make(id::slow_roots, {{.effect = 6, .target = an_enemy, .aura = 26}, {.effect = 2, .target = an_enemy, .amount = 500}});
    slow.defense_type = 1;
    for (auto* const one : {&roots, &slow})
    {
        one->school_mask = 16;
        one->mechanic = 7;
        one->proc_type_mask = 0x000A02A8;
    }
    auto& fear = make(id::fear, {{.effect = 6, .target = an_enemy, .aura = 7}});
    fear.mechanic = 5;
    fear.proc_type_mask = 0x000A02A8;
    make(id::blind, {{.effect = 6, .target = an_enemy, .aura = 5}});
    make(id::sheep, {{.effect = 6, .target = an_enemy, .aura = 5}, {.effect = 6, .target = an_enemy, .aura = 56, .misc = 16372}});
    auto& parade = make(id::parade, {{.effect = 10, .target = itself, .amount = 5}});
    parade.equipped_item_class = 2;
    parade.equipped_item_subclass = 1 << 7;
    make(id::silence, {{.effect = 6, .target = an_enemy, .aura = 27}}).mechanic = 9;
    make(id::both, {{.effect = 6, .target = an_enemy, .aura = 60}});
    make(id::pacifies, {{.effect = 6, .target = an_enemy, .aura = 25}});
    if (version == Expansion::wotlk)
        make(id::disarms, {{.effect = 6, .target = an_enemy, .aura = 67}, {.effect = 6, .target = an_enemy, .aura = 278}}).mechanic = 3;
    else
        make(id::disarms, {{.effect = 6, .target = an_enemy, .aura = 67}}).mechanic = 3;
    make(id::takes_shield, {{.effect = 6, .target = an_enemy, .aura = 254}});
    for (auto const number : {id::prayer, id::whistle})
    {
        auto& one = make(number, {{.effect = 10, .target = itself, .amount = 5}});
        one.casting_time_index = 7;
        one.prevention_type = number == id::prayer ? 1 : 0;
    }
    auto& litany = make(id::litany, {{.effect = 6, .target = itself, .amount = 5, .aura = 24, .misc = 0, .period = 2000}});
    litany.attributes_ex = 4;
    litany.prevention_type = 1;
    auto& sword = make(id::swordsman, {{.effect = 6, .target = itself, .amount = 7, .aura = 29, .misc = 0}});
    sword.attributes = 0x40;
    sword.equipped_item_class = 2;
    sword.equipped_item_subclass = 1 << 7;
    if (version == Expansion::classic)
        for (auto& one : all)
            if (one.id >= id::stun && one.id <= id::last_of_these)
            {
                one.school = one.school_mask == 16 ? 4 : 1;
                one.school_mask = 0;
            }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.index();
    return magic;
}

inline constexpr char const* arms = "100\tA sword\t\titem_class=2 item_subclass=7 inventory_type=21 delay_ms=3500 damage_min_1=500 damage_max_1=500 max_durability=20\n"
                             "105\tA shield\t\titem_class=4 item_subclass=6 inventory_type=14 block=30 max_durability=20\n"
                             "106\tA bow\t\titem_class=2 item_subclass=2 inventory_type=15 delay_ms=2500 damage_min_1=50 damage_max_1=50 max_durability=20\n";

// Face to face, three yards apart.
class Held : public Play
{
public:
    explicit Held(Expansion given, terrain::Terrains ground = {}) : Play(given)
    {
        if (ground.maps() != 0)
            shared_tables->set_terrain(version, std::move(ground));
        shared_tables->set_magic(version, with_controls(version));
        shared_tables->set_item_cards(given, gamedata::ItemCards::parse(arms).value());
        open();
        for (Guid const one : {1, 2, 3})
        {
            auto who = character(one, warrior, {id::duel, id::defends, id::swordsman}, 60, home_x + (one == 3 ? 20.0F : one == 2 ? 3.0F : 0.0F));
            for (auto number = id::stun; number <= id::last_of_these; ++number)
                if (number != id::swordsman)
                    who.rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(number), .active = true, .disabled = false});
            who.rows.character_sheet->outfit_given = true;
            for (auto const skill : {43, 162})
                who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
            for (auto const& [slot, entry] : {std::pair{15, 100}, std::pair{16, 105}, std::pair{17, 106}})
            {
                link::msg::gen::ItemRow row;
                row.item_id = static_cast<std::int64_t>(1000 * one) + std::ssize(who.rows.item);
                row.slot = static_cast<std::uint8_t>(slot);
                row.entry = entry;
                row.durability = 20;
                who.rows.item.push_back(row);
            }
            enter(std::move(who));
        }
        turn();
        duel();
        told.clear();
    }
    void duel()
    {
        cast(1, id::duel, 2);
        turn();
        auto const flag = field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
        wait(3100ms);
        for (Guid const one : {1, 2})
        {
            map(one).set(entity(one), Field::UNIT_FIELD_MAXHEALTH, 90'000, {});
            map(one).set(entity(one), Field::UNIT_FIELD_HEALTH, 90'000, {});
        }
        look(2, std::numbers::pi_v<float>);
        turn();
        BOOST_TEST_REQUIRE(world::may_strike(map(1), entity(1), entity(2)));
    }
    void put(Guid by, std::uint32_t spell, Guid on)
    {
        cast(by, spell, on);
        turn();
    }
    // The server's own, whatever its caster may do.
    void lay(std::uint32_t spell, Guid on)
    {
        world::put_by_itself(map(on), entity(on), spell);
        world::settle(map(on), entity(on));
    }
    void take(std::uint32_t spell, Guid from)
    {
        world::remove_auras_of(map(from), entity(from), spell);
        world::settle(map(from), entity(from));
    }
    [[nodiscard]] bool has(Guid who, std::uint32_t spell) { return world::has_aura(map(who), entity(who), spell); }
    [[nodiscard]] std::uint32_t flags(Guid who) { return field(who, Field::UNIT_FIELD_FLAGS) & unit::all; }
    [[nodiscard]] std::size_t roots() const { return heard(2, Opcode::SMSG_FORCE_MOVE_ROOT).size(); }
    [[nodiscard]] std::size_t unroots() const { return heard(2, Opcode::SMSG_FORCE_MOVE_UNROOT).size(); }
    void look(Guid who, float orientation, float x = home_x + 3, std::uint32_t flags = 0, Opcode opcode = Opcode::MSG_MOVE_SET_FACING)
    {
        say(who, opcode, client::write_movement(here(orientation, x, flags), who));
    }
    [[nodiscard]] client::MovementInfo here(float orientation, float x, std::uint32_t flags) const
    {
        client::MovementInfo info;
        info.flags = flags;
        info.time = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
        info.x = x;
        info.y = home_y;
        info.z = home_z;
        info.orientation = orientation;
        return info;
    }
    // Its client obeys the last order of the kind.
    void obey(bool root, float x = home_x + 3)
    {
        auto const orders = heard(2, root ? Opcode::SMSG_FORCE_MOVE_ROOT : Opcode::SMSG_FORCE_MOVE_UNROOT);
        BOOST_TEST_REQUIRE(!orders.empty());
        say(2, root ? Opcode::CMSG_FORCE_MOVE_ROOT_ACK : Opcode::CMSG_FORCE_MOVE_UNROOT_ACK,
            client::write_move_order_ack({.guid = 2, .counter = client::read_move_order(orders.back()).value().counter, .movement = here(std::numbers::pi_v<float>, x, root ? f::root : 0U)}));
    }
    world::Taken burn(std::uint32_t damage, std::uint32_t by = id::fireball, world::Hit::Kind kind = world::Hit::Kind::magic, std::uint32_t absorbed = 0)
    {
        map(2).set(entity(2), Field::UNIT_FIELD_HEALTH, 90'000, {}); // it does not lose its duel
        return world::strike(map(2), {.by = entity(1), .on = entity(2), .hit = {.kind = kind, .spell = by, .schools = 4, .damage = damage, .absorbed = absorbed}});
    }
    [[nodiscard]] std::uint32_t bears(std::uint32_t spell)
    {
        auto const& all = map(2).registry().get<world::Auras>(entity(2)).all;
        auto const at = std::ranges::find(all, spell, &world::Aura::spell);
        BOOST_TEST_REQUIRE((at != all.end()));
        return at->bears;
    }
};

} // namespace cm::map::test
