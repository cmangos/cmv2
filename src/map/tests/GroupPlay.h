// SPDX-License-Identifier: MIT
// A raid whose players cast on it: five spells for several, each as the client of its version has it.
#pragma once

#include "map/tests/WallPlay.h"

#include "map/world/Allies.h"
#include "map/world/Death.h"
#include "map/world/Groups.h"

namespace cm::map::test
{

namespace id
{
inline constexpr std::uint32_t prayer = 60900;        // of fortitude
inline constexpr std::uint32_t gift = 60901;          // of the wild
inline constexpr std::uint32_t shout = 60902;
inline constexpr std::uint32_t heals_them = 60903;    // prayer of healing
inline constexpr std::uint32_t blessing = 60904;      // greater, of might
inline constexpr std::uint32_t heals_the_worst = 60905; // so many of them
inline constexpr std::uint32_t of_an_unknown_number = 60906;
inline constexpr std::uint32_t through_walls = 60907;
inline constexpr std::uint32_t late_gift = 60908;     // of the level 60
inline constexpr std::uint32_t devotion = 61130;      // lent to the party of who has it, to its raid in 3.3.5a
inline constexpr std::uint32_t retribution = 61131;   // likewise
inline constexpr std::uint32_t no_magic = 60909;      // no attack power of a spell stays on it
} // namespace id

inline constexpr float yards_of_a_shout(Expansion version)
{
    return version == Expansion::wotlk ? 30.0F : 20.0F;
}

inline Magic with_group_spells(Expansion version)
{
    bool const wotlk = version == Expansion::wotlk;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    all.reserve(all.size() + 16);
    auto const make = [&](std::uint32_t number, std::string_view name, Effect const& effect, std::uint8_t second, std::uint16_t radius) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto& out = all.emplace_back(spell(number, name));
        add(out, effect);
        out.implicit_target_b[0] = second;
        out.effect_radius_index[0] = radius;
        out.range_index = 5;
        out.duration_index = effect.aura != 0 ? 30 : 0;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    constexpr std::uint16_t hundred = 12;
    constexpr std::uint16_t thirty = 10;
    constexpr std::uint16_t twenty = 9;
    std::uint8_t const for_a_raid = wotlk ? 56 : 37; // a raid around who casts; until 2.4.3, the party of whom it is cast on
    make(id::prayer, "Prayer of Fortitude", {.effect = 6, .target = for_a_raid, .amount = 54, .aura = 29, .misc = 2}, 0, hundred);
    auto& gift = make(id::gift, "Gift of the Wild", {.effect = 6, .target = for_a_raid, .amount = 12, .aura = 29, .misc = 0}, 0, hundred);
    add(gift, {.effect = 6, .target = for_a_raid, .amount = 100, .aura = 22, .misc = 1});
    gift.effect_radius_index[1] = hundred;
    make(id::shout, "Battle Shout", {.effect = 6, .target = static_cast<std::uint8_t>(wotlk ? 56 : 20), .amount = 85, .aura = 99}, 0, wotlk ? thirty : twenty);
    make(id::heals_them, "Prayer of Healing", {.effect = 10, .target = static_cast<std::uint8_t>(wotlk ? 21 : 20), .amount = 50}, wotlk ? 37 : 0, thirty);
    make(id::blessing, "Greater Blessing of Might", {.effect = 6, .target = 61, .amount = 85, .aura = 99}, 0, hundred);
    make(id::heals_the_worst, "Heals The Worst", {.effect = 10, .target = 22, .amount = 50}, 30, thirty).max_targets = 2;
    make(id::of_an_unknown_number, "Circle of Healing", {.effect = 10, .target = 22, .amount = 50}, 30, thirty);
    make(id::through_walls, "Through Walls", {.effect = 10, .target = 22, .amount = 50}, 33, thirty).attributes_ex_b = 4;
    make(id::late_gift, "Gift of the Wild", {.effect = 6, .target = for_a_raid, .amount = 3, .aura = 29, .misc = 4}, 0, hundred).spell_level = 60;
    make(id::no_magic, "No Magic", {.effect = 6, .target = 1, .aura = 38, .misc = 99}, 0, 0);
    for (auto const number : {id::devotion, id::retribution})
    {
        auto& one = make(number, "Aura", {.effect = static_cast<std::uint8_t>(wotlk ? 65 : 35), .target = 1, .amount = number == id::devotion ? 10 : 7, .aura = 29, .misc = number == id::devotion ? 0 : 1}, 0, thirty);
        one.duration_index = 21; // no end
        one.attributes_ex_c = 0x100000; // a dead paladin keeps its own
    }
    for (auto const number : {id::prayer, id::gift})
        std::ranges::find(all, number, &gamedata::Spell::id)->mana_cost = 60;
    if (version == Expansion::classic)
        for (auto& one : all)
            one.school_mask = 0;
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.radii = gamedata::Table<gamedata::SpellRadius>{{{.id = 9, .base = 20, .most = 20}, {.id = 10, .base = 30, .most = 30}, {.id = 12, .base = 100, .most = 100}}};
    magic.spells.index();
    return magic;
}

// Of the raid 21: 1, a priest who casts, and 2, a warrior, in its first party; 3, a warrior, and 4, a priest, in the second. 5, a warrior, is of no group.
class Raid : public Play
{
public:
    explicit Raid(Expansion given) : Play(given)
    {
        shared_tables->set_magic(version, with_group_spells(version));
        BOOST_TEST_REQUIRE(shared_tables->why_not(version) == "");
        open();
        std::vector<std::uint32_t> const known{id::prayer, id::gift, id::shout, id::heals_them, id::blessing, id::heals_the_worst, id::of_an_unknown_number, id::through_walls, id::late_gift, id::duel, id::devotion, id::retribution};
        enter(1, priest, known, 60);
        enter(2, warrior, {id::duel, id::devotion}, 60, home_x + 2);
        enter(3, warrior, {}, 60, home_x + 4);
        enter(4, priest, {}, 60, home_x + 6);
        enter(5, warrior, {}, 60, home_x + 8);
        turn(2);
        together();
        told.clear();
    }
    void together()
    {
        world->set_group(1, 21, 0, true);
        world->set_group(2, 21, 0, false);
        world->set_group(3, 21, 1, false);
        world->set_group(4, 21, 1, false);
        turn();
    }
    void stand(Guid who, float x, float y = 0, float z = 0)
    {
        auto at = map(who).place(entity(who));
        at.x = home_x + x;
        at.y = home_y + y;
        at.z = home_z + z;
        map(who).put(entity(who), at);
    }
};

} // namespace cm::map::test
