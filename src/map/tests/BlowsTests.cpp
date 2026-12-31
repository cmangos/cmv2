// SPDX-License-Identifier: MIT
// The one door by which a player loses health: a duel won by a blow, what a blow breaks and puts back, how long two are in combat.
#include "map/tests/DuelPlay.h"

#include "game/client/packets/Combat.h"
#include "map/world/Blows.h"
#include "map/world/Death.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using world::Hit;

namespace cm::map::test
{

class Fight : public Two
{
public:
    explicit Fight(Expansion given) : Two(given)
    {
        for (Guid const one : {1, 2})
            for (auto const spell : {id::sleep, id::mud_too, id::lesser_heal, id::hearthstone, id::evocation, id::bandage, id::with_blood, id::steady})
                world::learn(map(one), entity(one), spell);
        fight();
        set_health(1, 1000);
        set_health(2, 1000);
        turn();
        told.clear();
    }
    void set_health(Guid who, std::uint32_t health) { map(who).set(entity(who), Field::UNIT_FIELD_HEALTH, health, {}); }
    [[nodiscard]] std::uint32_t health(Guid who) { return field(who, Field::UNIT_FIELD_HEALTH); }
    [[nodiscard]] bool in_combat(Guid who) { return world::in_combat(map(who), entity(who)); }
    static Hit fire(std::uint32_t damage) { return {.kind = Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = damage}; }
    static Hit tick(std::uint32_t damage) { return {.kind = Hit::Kind::tick, .spell = id::renew, .schools = 4, .damage = damage}; }
    world::Taken strike(Guid by, Guid on, Hit const& hit, world::Journal const& journal = {})
    {
        return world::strike(map(on), {.by = by == 0 ? entt::entity{entt::null} : entity(by), .on = entity(on), .hit = hit}, journal);
    }
    [[nodiscard]] std::vector<client::SpellDamage> damages(Guid who) const
    {
        std::vector<client::SpellDamage> out;
        for (auto const& body : heard(who, Opcode::SMSG_SPELLNONMELEEDAMAGELOG))
            out.push_back(client::read_spell_damage(body).value());
        return out;
    }
    // What it was told, in its order: of these only. "health 1": an update that says so of 2.
    [[nodiscard]] std::string story(Guid who) const
    {
        std::string out;
        auto const position = client::slot(Field::UNIT_FIELD_HEALTH)->position;
        for (auto const& one : told)
        {
            if (one.session != 100 + who)
                continue;
            std::string word;
            if (one.opcode == Opcode::SMSG_UPDATE_OBJECT)
            {
                if (auto const update = client::read_values_update(one.body); update && update->guid == 2 && position < update->set.size() && update->set[position])
                    word = std::format("health {}", update->values[position]);
            }
            else if (one.opcode == Opcode::SMSG_DUEL_COMPLETE || one.opcode == Opcode::SMSG_CANCEL_COMBAT || one.opcode == Opcode::SMSG_SPELL_GO ||
                     one.opcode == Opcode::SMSG_SPELLNONMELEEDAMAGELOG || one.opcode == Opcode::SMSG_GAMEOBJECT_DESPAWN_ANIM || one.opcode == Opcode::SMSG_DUEL_WINNER ||
                     one.opcode == Opcode::SMSG_SPELLBREAKLOG || one.opcode == Opcode::SMSG_AURA_UPDATE || one.opcode == Opcode::SMSG_SPELL_DELAYED)
                word = client::to_string(one.opcode).substr(5);
            if (!word.empty())
                out += (out.empty() ? "" : ", ") + word;
        }
        return out;
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(blows)

BOOST_DATA_TEST_CASE(a_duel_is_won_by_a_blow, each_version, version)
{
    Fight play{version};
    bool const wotlk = version == Expansion::wotlk;
    play.cast(1, id::mud_too, 2);
    play.turn();
    BOOST_TEST_REQUIRE(world::has_aura(play.map(2), play.entity(2), id::mud_too));
    play.set_health(2, 677);
    play.turn();
    play.told.clear();
    auto hit = play.fire(1292);
    hit.critical = true;
    auto const taken = play.strike(1, 2, hit);
    BOOST_TEST(taken.lost_the_duel);
    BOOST_TEST(!taken.died);
    BOOST_TEST(taken.lost == 676U);
    BOOST_TEST(taken.too_much == 616U); // the point it keeps counts, as an official duel says
    BOOST_TEST(play.health(2) == 1U);
    play.turn();

    // It is over; the harm goes; it begs; then the blow, the flag, the winner; and its health last.
    std::string const harm = wotlk ? "AURA_UPDATE, " : "";
    std::string const begs = wotlk ? "AURA_UPDATE, SPELL_GO, " : "SPELL_GO, ";
    std::string const end = "SPELLNONMELEEDAMAGELOG, GAMEOBJECT_DESPAWN_ANIM, DUEL_WINNER, health 1";
    BOOST_TEST(play.story(1) == "DUEL_COMPLETE, " + harm + "CANCEL_COMBAT, " + begs + end);
    BOOST_TEST(play.story(2) == "DUEL_COMPLETE, " + harm + "CANCEL_COMBAT, " + begs + end);
    BOOST_TEST(play.story(3) == harm + begs + end);
    for (Guid const one : {1, 2, 3})
    {
        auto const all = play.damages(one);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        BOOST_TEST(all[0].damage == 1292U); // the whole of it
        BOOST_TEST(all[0].overkill == (wotlk ? 616U : 0U));
        BOOST_TEST(all[0].caster == 1U);
        BOOST_TEST(all[0].target == 2U);
        BOOST_TEST(all[0].spell == id::fireball);
        BOOST_TEST(all[0].flags == client::spell_damage_flag::critical);
        BOOST_TEST((play.heard(one, Opcode::SMSG_DUEL_WINNER).at(0) == client::write_duel_winner(false, play.state(1).identity.name, play.state(2).identity.name)));
    }
    BOOST_TEST(play.is_over());
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::mud_too));
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::begs));
    BOOST_TEST((world::life_of(play.map(2), play.entity(2)) == world::Life::alive));
    // The winner is out of combat at once, the other one when its time is over.
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(play.in_combat(2));
    play.wait(4800ms);
    BOOST_TEST(play.in_combat(2));
    play.wait(2300ms);
    BOOST_TEST(!play.in_combat(2));
    // Nobody strikes it any more.
    play.told.clear();
    BOOST_TEST(!play.strike(1, 2, play.fire(10)).landed);
    BOOST_TEST(play.damages(2).empty());
}

BOOST_DATA_TEST_CASE(how_little_ends_a_duel, each_version, version)
{
    {
        Fight play{version};
        play.set_health(2, 100);
        BOOST_TEST(!play.strike(1, 2, play.fire(98)).lost_the_duel);
        BOOST_TEST(play.health(2) == 2U);
        auto const last = play.strike(2, 1, play.tick(999)); // a tick too, and it leaves just the one
        BOOST_TEST(last.lost_the_duel);
        BOOST_TEST(last.too_much == 0U);
        BOOST_TEST(play.health(1) == 1U);
        play.turn();
        BOOST_TEST(play.is_over());
    }
    Fight play{version};
    play.set_health(2, 1); // by something else
    BOOST_TEST(!play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::fireball, .absorbed = 50}).lost_the_duel);
    auto const taken = play.strike(1, 2, play.fire(1));
    BOOST_TEST(taken.lost_the_duel);
    BOOST_TEST(taken.lost == 0U);
    BOOST_TEST(taken.too_much == 1U);
    BOOST_TEST(play.health(2) == 1U);
}

BOOST_DATA_TEST_CASE(what_is_no_blow_of_the_other_one_kills, each_version, version)
{
    Fight play{version};
    play.set_health(2, 100);
    int told = 0;
    auto const taken = play.strike(0, 2, {.kind = Hit::Kind::world, .damage = 130}, [&](world::MapCopy&, world::Taken const& it) {
        ++told;
        BOOST_TEST(it.died);
        BOOST_TEST(it.too_much == 30U);
        BOOST_TEST(play.health(2) == 100U); // told before
    });
    BOOST_TEST(told == 1);
    BOOST_TEST(taken.died);
    BOOST_TEST((world::life_of(play.map(2), play.entity(2)) == world::Life::dead));
    BOOST_TEST(!play.strike(1, 2, play.fire(10)).landed); // nor is it struck again
    play.wait(1100ms);
    BOOST_TEST(play.is_over());
}

BOOST_DATA_TEST_CASE(nobody_strikes_out_of_a_duel, each_version, version)
{
    Fight play{version};
    int told = 0;
    auto const tell = [&](world::MapCopy&, world::Taken const&) { ++told; };
    BOOST_TEST(!play.strike(3, 1, play.fire(10), tell).landed);
    BOOST_TEST(!play.strike(1, 3, play.fire(10), tell).landed);
    BOOST_TEST(told == 0);
    BOOST_TEST(play.health(1) == 1000U);
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(!play.in_combat(3));
    BOOST_TEST(play.strike(1, 1, play.fire(10), tell).landed); // itself, it may: no fight
    BOOST_TEST(play.health(1) == 990U);
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(told == 1);
}

BOOST_DATA_TEST_CASE(they_are_in_combat_for_some_seconds, each_version, version)
{
    Fight play{version};
    BOOST_TEST(!play.in_combat(1));
    // A spell that harms is enough, from its departure on.
    play.cast(1, id::mud_too, 2);
    BOOST_TEST(play.in_combat(1));
    BOOST_TEST(play.in_combat(2));
    BOOST_TEST(!play.in_combat(3));
    play.wait(3s);
    BOOST_TEST(play.strike(2, 1, {.kind = Hit::Kind::weapon, .missed = client::Miss::dodged}).landed == false); // a blow that misses too
    BOOST_TEST(play.health(1) == 1000U);
    play.wait(4900ms);
    BOOST_TEST(play.in_combat(1));
    BOOST_TEST(play.in_combat(2));
    play.strike(1, 2, play.tick(10)); // not a tick
    play.wait(2200ms);
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(!play.in_combat(2));
    play.strike(1, 2, play.tick(10));
    BOOST_TEST(!play.in_combat(2));
    // A server may want it longer.
    rules::Rules longer;
    BOOST_TEST(longer.set(rules::Rule::combat_leave_time, 20));
    play.world->set_rules(longer);
    play.strike(1, 2, play.fire(10));
    play.wait(19900ms);
    BOOST_TEST(play.in_combat(2));
    play.wait(2200ms);
    BOOST_TEST(!play.in_combat(2));
}

BOOST_DATA_TEST_CASE(what_combat_forbids_and_what_ends_it, each_version, version)
{
    {
        Fight play{version};
        play.told.clear();
        play.say(1, Opcode::CMSG_LOGOUT_REQUEST); // in a duel, before any blow
        BOOST_TEST((play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(1, false)));
        play.strike(1, 2, play.fire(10));
        play.answer(1, Opcode::CMSG_DUEL_CANCELLED, play.flag());
        play.turn();
        BOOST_TEST(play.is_over());
        BOOST_TEST(!play.in_combat(2)); // who wins
        BOOST_TEST(play.in_combat(1));  // who gave up
        play.told.clear();
        play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
        BOOST_TEST((play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(1, false)));
        play.type(1, ".die");
        BOOST_TEST(!play.in_combat(1));
    }
    Fight play{version};
    play.strike(1, 2, play.fire(10));
    play.type(1, ".go 0 0 0 1"); // to another map
    play.turn(3);
    BOOST_TEST(play.map(1).key().map == 1U);
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(!play.in_combat(2));
    BOOST_TEST(play.is_over());
}

BOOST_DATA_TEST_CASE(a_blow_breaks_what_damage_ends, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Fight play{version};
    auto const has = [&](std::uint32_t spell) { return world::has_aura(play.map(2), play.entity(2), spell); };
    auto const lay = [&] {
        play.cast(1, id::mud_too, 2);
        play.wait(200ms);
        play.cast(1, id::sleep, 2);
        play.turn();
        BOOST_TEST_REQUIRE(has(id::sleep));
        play.told.clear();
    };
    lay();
    play.strike(1, 2, play.fire(10));
    play.turn();
    BOOST_TEST(!has(id::sleep));
    BOOST_TEST(has(id::mud_too));
    BOOST_TEST(play.story(3) == (wotlk ? "SPELLBREAKLOG, AURA_UPDATE, SPELLNONMELEEDAMAGELOG, health 990" : "SPELLNONMELEEDAMAGELOG, health 990"));
    if (wotlk)
    {
        auto const broken = client::read_broken_auras(play.heard(3, Opcode::SMSG_SPELLBREAKLOG).at(0)).value();
        BOOST_TEST((broken == client::BrokenAuras{.target = 2, .caster = 1, .spell = id::fireball, .auras = {{id::sleep, true}}}));
    }
    // By a tick; by what is absorbed whole. Not by one that is missed, nor by nothing, nor by the spell that put it.
    lay();
    play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::fireball, .missed = client::Miss::resisted});
    play.strike(1, 2, play.fire(0));
    play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::sleep, .damage = 1});
    BOOST_TEST(has(id::sleep));
    play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::fireball, .absorbed = 5});
    BOOST_TEST(!has(id::sleep));
    lay();
    play.strike(1, 2, play.tick(1));
    BOOST_TEST(!has(id::sleep));
}

BOOST_DATA_TEST_CASE(a_blow_disturbs_a_cast, each_version, version)
{
    Fight play{version};
    auto const delayed = [&] { return play.heard(3, Opcode::SMSG_SPELL_DELAYED).size(); };
    auto const casting = [&] { return world::is_casting(play.map(2), play.entity(2)); };
    play.cast(2, id::lesser_heal, 2);
    play.turn(8);
    BOOST_TEST(casting());
    play.strike(1, 2, play.tick(10));
    play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::fireball, .absorbed = 10});
    for (auto const spell : {id::like_a_tick, id::quiet})
        play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = spell, .damage = 10});
    BOOST_TEST(delayed() == 0U);
    play.strike(1, 2, play.fire(10));
    BOOST_TEST(delayed() == 1U);
    BOOST_TEST(casting());
    play.wait(3s);
    BOOST_TEST(!casting());
    // The way home is not put back: it is stopped. So is a bandage, by a tick too.
    play.cast(2, id::hearthstone);
    BOOST_TEST_REQUIRE(casting());
    play.turn();
    play.strike(1, 2, play.tick(10));
    BOOST_TEST(casting());
    play.strike(1, 2, {.kind = Hit::Kind::magic, .spell = id::quiet, .damage = 10});
    BOOST_TEST(casting());
    play.told.clear();
    play.strike(1, 2, play.fire(10));
    BOOST_TEST(!casting());
    BOOST_TEST(delayed() == 0U);
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::interrupted_combat));
    play.wait(2s);
    play.cast(2, id::steady);
    play.turn(8);
    BOOST_TEST_REQUIRE(casting());
    play.strike(1, 2, play.fire(10));
    BOOST_TEST(casting());
    BOOST_TEST(delayed() == 0U);
    play.wait(2s);
    play.cast(2, id::bandage);
    BOOST_TEST_REQUIRE(casting());
    play.strike(1, 2, play.tick(10));
    BOOST_TEST(!casting());
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::bandage));
}

BOOST_DATA_TEST_CASE(who_sits_gets_up, each_version, version)
{
    Fight play{version};
    auto const seat = [&] { return int{world::stand_state(play.map(2), play.entity(2))}; };
    play.say(2, Opcode::CMSG_STANDSTATECHANGE, {1, 0, 0, 0});
    BOOST_TEST(seat() == 1);
    play.told.clear();
    play.strike(1, 2, play.tick(10));
    BOOST_TEST(seat() == 1);
    play.strike(1, 2, play.fire(10));
    BOOST_TEST(seat() == 0);
    BOOST_TEST(play.heard(2, Opcode::SMSG_STANDSTATE_UPDATE).size() == 1U);
}

BOOST_DATA_TEST_CASE(the_blows_of_one_turn_are_one_change_of_health, each_version, version)
{
    Fight play{version};
    play.strike(1, 2, play.fire(10));
    play.strike(1, 2, play.fire(20));
    play.turn();
    BOOST_TEST(play.story(3) == "SPELLNONMELEEDAMAGELOG, SPELLNONMELEEDAMAGELOG, health 970");
}

BOOST_DATA_TEST_CASE(a_cast_paid_with_blood, each_version, version)
{
    Fight play{version};
    play.cast(1, id::with_blood);
    BOOST_TEST(play.health(1) == 980U);
    BOOST_TEST(!play.in_combat(1));
    world::spend_health(play.map(1), play.entity(1), 5000);
    BOOST_TEST(play.health(1) == 1U);
}

BOOST_AUTO_TEST_SUITE_END()
