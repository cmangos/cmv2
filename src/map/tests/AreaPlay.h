// SPDX-License-Identifier: MIT
// One that casts on several at once: three enemies, and one that looks on. Not in duels, that are for two: the world is told who may strike whom.
#pragma once

#include "map/tests/WallPlay.h"

#include "game/client/packets/Combat.h"
#include "game/client/packets/Vitals.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Shared.h"
#include "rules/Rules.h"

namespace cm::map::test
{

namespace id
{
inline constexpr std::uint32_t nova = 61100;      // around who casts, 10 yards: 20, then slower
inline constexpr std::uint32_t cone = 61101;      // in front, 10 yards: slower, then 20
inline constexpr std::uint32_t clap = 61102;      // as a nova, on two of them
inline constexpr std::uint32_t lightning = 61103; // 100, and half at each of two jumps
inline constexpr std::uint32_t cleave = 61104;    // 100, and as much to another one in front
inline constexpr std::uint32_t chain_heal = 61105; // 100, and half at each of two jumps
inline constexpr std::uint32_t flames = 61106;    // where it is aimed, 5 yards: 20, then 5 every 2 s for 8 s
inline constexpr std::uint32_t holy_ground = 61107; // under who casts, 8 yards: 10 every second for 8 s
inline constexpr std::uint32_t blizzard = 61108;  // a channel of 8 s, 8 yards: before 2.4.3 its ground harms, since then it casts the next one
inline constexpr std::uint32_t of_a_blizzard = 61109; // 20
inline constexpr std::uint32_t whirl = 61110;     // around: 20, and the next one
inline constexpr std::uint32_t of_a_whirl = 61111; // around: 7
inline constexpr std::uint32_t nova_through_walls = 61112;
inline constexpr std::uint32_t around_it = 61113; // the unit it is cast on
inline constexpr std::uint32_t mind = 61114;      // a channel that casts another around its target, which leaves it out: no row says it
inline constexpr std::uint32_t of_a_mind = 61115;
inline constexpr std::uint32_t mud_there = 61116; // on the ground, slower
inline constexpr std::uint32_t holy_power = 61117; // a passive: 100 more
inline constexpr std::uint32_t for_ever = 61118;  // casts itself
} // namespace id

inline Magic with_area_spells(Expansion version)
{
    bool const wotlk = version == Expansion::wotlk;
    auto magic = small_magic(version);
    auto const before = magic.spells.client.rows();
    std::vector<gamedata::Spell> all{before.begin(), before.end()};
    all.reserve(all.size() + 32);
    constexpr std::uint16_t five = 8;
    constexpr std::uint16_t eight = 14;
    constexpr std::uint16_t ten = 13;
    struct Around
    {
        Effect effect;
        std::uint8_t second = 0;
        std::uint16_t radius = 0;
    };
    auto const make = [&](std::uint32_t number, std::string_view name, std::initializer_list<Around> effects) -> gamedata::Spell& {
        BOOST_REQUIRE(!std::ranges::contains(all, number, &gamedata::Spell::id));
        auto& out = all.emplace_back(spell(number, name));
        for (std::size_t i = 0; auto const& one : effects)
        {
            add(out, one.effect);
            out.implicit_target_b.at(i) = one.second;
            out.effect_radius_index.at(i++) = one.radius;
        }
        out.range_index = 5;
        out.defense_type = 1;
        out.duration_index = 31;
        out.start_recovery_time = 0;
        out.start_recovery_category = 0;
        return out;
    };
    Effect const harms{.effect = 2, .target = 22, .amount = 20};
    Effect const slows{.effect = 6, .target = 22, .amount = -40, .aura = 33};
    make(id::nova, "Nova", {{harms, 15, ten}, {slows, 15, ten}});
    make(id::clap, "Clap", {{harms, 15, ten}, {slows, 15, ten}}).max_targets = 2;
    make(id::nova_through_walls, "Nova", {{harms, 15, ten}}).attributes_ex_b = 4;
    std::uint8_t const ahead = wotlk ? 104 : 24;
    make(id::cone, "Cone", {{{.effect = 6, .target = ahead, .amount = -40, .aura = 33}, 0, ten}, {{.effect = 2, .target = ahead, .amount = 20}, 0, ten}});
    auto& lightning = make(id::lightning, "Lightning", {{{.effect = 2, .target = 6, .amount = 100}}});
    auto& cleave = make(id::cleave, "Cleave", {{{.effect = 2, .target = 6, .amount = 100}}});
    auto& heal = make(id::chain_heal, "Chain Heal", {{{.effect = 10, .target = 45, .amount = 100}}});
    lightning.effect_chain_targets[0] = heal.effect_chain_targets[0] = 3;
    lightning.effect_chain_amplitude[0] = heal.effect_chain_amplitude[0] = 0.5F;
    cleave.effect_chain_targets[0] = 2;
    cleave.effect_chain_amplitude[0] = 1;
    cleave.attributes_ex_b = 0x1000;
    make(id::flames, "Flames", {{{.effect = 2, .target = 16, .amount = 20}, 0, five}, {{.effect = 27, .target = 28, .amount = 5, .aura = 3, .period = 2000}, 0, five}}).targets = 0x40;
    make(id::holy_ground, "Holy Ground", {{{.effect = 27, .target = 18, .amount = 10, .aura = 3, .period = 1000}, 16, eight}}).effect_bonus_coefficient[0] = 0.04F;
    auto& blizzard = version == Expansion::classic
                         ? make(id::blizzard, "Blizzard", {{{.effect = 27, .target = 28, .amount = 20, .aura = 3, .period = 1000}, 0, eight}})
                         : make(id::blizzard, "Blizzard", {{{.effect = 27, .target = 28, .aura = 4}, 0, eight}, {{.effect = 6, .target = 1, .aura = 23, .period = 1000, .trigger = id::of_a_blizzard}}});
    blizzard.targets = 0x40;
    blizzard.attributes_ex = 4;
    blizzard.channel_interrupt_flags = 0x4000 | 8;
    make(id::of_a_blizzard, "Blizzard", {{{.effect = 2, .target = 76, .amount = 20}, 16, eight}}).duration_index = 0;
    make(id::whirl, "Whirl", {{harms, 15, ten}, {{.effect = 64, .target = 22, .trigger = id::of_a_whirl}}});
    make(id::of_a_whirl, "Whirl", {{{.effect = 2, .target = 22, .amount = 7}, 15, ten}});
    make(id::around_it, "Around It", {{{.effect = 2, .target = 6, .amount = 100}}, {{.effect = 2, .target = 53, .amount = 20}, 16, five}});
    auto& mind = make(id::mind, "Mind", {{{.effect = 6, .target = 6, .aura = 23, .period = 1000, .trigger = id::of_a_mind}}});
    mind.attributes_ex = 4;
    make(id::of_a_mind, "Mind", {{{.effect = 2, .target = 76, .amount = 20}, 16, eight}});
    make(id::mud_there, "Mud There", {{{.effect = 27, .target = 28, .amount = -30, .aura = 33}, 0, five}}).targets = 0x40;
    make(id::holy_power, "Holy Power", {{{.effect = 6, .target = 1, .amount = 100, .aura = 13, .misc = 2}}}).attributes = 0x40;
    make(id::for_ever, "For Ever", {{{.effect = 64, .target = 22, .trigger = id::for_ever}}});
    if (version == Expansion::classic)
        for (auto& one : all)
            if (one.school_mask != 0)
            {
                one.school = 1;
                one.school_mask = 0;
            }
    magic.spells.client = gamedata::Table<gamedata::Spell>{std::move(all)};
    magic.spells.radii =
        gamedata::Table<gamedata::SpellRadius>{{{.id = five, .base = 5, .most = 5}, {.id = ten, .base = 10, .most = 10}, {.id = eight, .base = 8, .most = 8}}};
    magic.spells.index();
    return magic;
}

// 1, a priest who casts; 2, 3 and 4, its enemies, 2, 4 and 6 yards ahead of it; 5, its friend, looks on 8 yards behind. All with 1000 of health, of 2000.
class Crowd : public Play
{
public:
    using Guids = std::vector<Guid>;

    explicit Crowd(Expansion given) : Play(given)
    {
        shared_tables->set_magic(version, with_area_spells(version));
        BOOST_TEST_REQUIRE(shared_tables->why_not(version) == "");
        open();
        enter(1, priest, {id::nova, id::cone, id::clap, id::lightning, id::cleave, id::chain_heal, id::flames, id::holy_ground, id::blizzard, id::whirl, id::nova_through_walls,
                             id::around_it, id::mind, id::mud_there, id::for_ever, id::lesser_heal}, 60);
        for (Guid const foe : {2U, 3U, 4U})
            enter(foe, warrior, {}, 60, home_x + static_cast<float>(foe - 1) * 2);
        enter(5, warrior, {}, 60, home_x - 8);
        auto& m = map(1);
        m.registry().ctx().emplace<world::Foes>().are = [this, &m](entt::entity who, entt::entity whom) {
            auto const is_foe = [&](entt::entity one) { return std::ranges::contains(foes, static_cast<Guid>(m.ref(one).guid)); };
            return is_foe(who) != is_foe(whom);
        };
        BOOST_TEST_REQUIRE(world::shared_of(*world).game.set(rules::Rule::regen_health, 0)); // nothing but what the spells do
        turn(2);
        for (Guid const who : {1U, 2U, 3U, 4U, 5U})
        {
            map(who).set(entity(who), Field::UNIT_FIELD_MAXHEALTH, 2000, {});
            hurt(who, 1000);
        }
        turn();
        told.clear();
    }
    void hurt(Guid who, std::uint32_t health) { map(who).set(entity(who), Field::UNIT_FIELD_HEALTH, health, {}); }
    [[nodiscard]] std::uint32_t health(Guid who) { return field(who, Field::UNIT_FIELD_HEALTH); }
    void stand(Guid who, float x, float y = 0, float z = 0)
    {
        auto at = map(who).place(entity(who));
        at.x = home_x + x;
        at.y = home_y + y;
        at.z = home_z + z;
        map(who).put(entity(who), at);
    }
    void face(Guid who, float orientation)
    {
        auto at = map(who).place(entity(who));
        at.orientation = orientation;
        map(who).put(entity(who), at);
    }
    // At this place from where 1 began.
    void aim(std::uint32_t what, float x, float y = 0)
    {
        client::CastRequest request;
        request.spell = what;
        request.count = version == Expansion::classic ? std::uint8_t{0} : std::uint8_t{1};
        request.targets.mask = client::target_flag::to_place;
        request.targets.to = {.transport = 0, .x = home_x + x, .y = home_y + y, .z = home_z};
        say(1, Opcode::CMSG_CAST_SPELL, client::write_cast_spell(request));
    }
    [[nodiscard]] std::vector<client::SpellGo> gone(std::uint32_t what) const // as the friend was told
    {
        std::vector<client::SpellGo> out;
        for (auto const& body : heard(5, Opcode::SMSG_SPELL_GO))
            if (auto go = client::read_spell_go(body).value(); go.head.spell == what)
                out.push_back(std::move(go));
        return out;
    }
    // Those of the one that went.
    [[nodiscard]] Guids hits(std::uint32_t what) const
    {
        auto const all = gone(what);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        Guids out;
        for (auto const guid : all[0].hits)
            out.push_back(static_cast<Guid>(guid));
        return out;
    }
    [[nodiscard]] Guids with_aura(std::uint32_t what)
    {
        Guids out;
        for (Guid const who : {1U, 2U, 3U, 4U, 5U})
            if (world::has_aura(map(who), entity(who), what))
                out.push_back(who);
        return out;
    }
    [[nodiscard]] int refusal() { return refused(1); }

    Guids foes{2, 3, 4};
};

} // namespace cm::map::test
