// SPDX-License-Identifier: MIT
// Spells that strike with a weapon, cast in a duel: what becomes of them, what they do, what is given back, the points of combo; the shields and the immunities, for
// the strikes too; and what stops a cast.
#include "map/tests/SwordPlay.h"

#include "game/combat/Damage.h"
#include "map/world/ComboPoints.h"
#include "map/world/Resisting.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::Miss;
using combat::Outcome;

namespace cm::map::test
{

class Fencers : public Swordplay
{
public:
    explicit Fencers(Expansion given, Held const& first = {{main_hand, 100}}, Held const& second = {{main_hand, 101}}) : Swordplay(given, first, second)
    {
        for (Guid const one : {1, 2})
        {
            world::learn(map(one), entity(one), id::nimble); // our tables alone give no chance of their own to those of 2.4.3 and 3.3.5a
            set_health(one, 5000);
            set_rage(one, 1000);
        }
        // What goes away of it by itself is looked at elsewhere.
        BOOST_TEST_REQUIRE(world::shared_of(*world).game.set(rules::Rule::power_rage_loss, 0));
        turn();
        told.clear();
    }
    void set_rage(Guid who, std::uint32_t rage)
    {
        map(who).set(entity(who), Field::UNIT_FIELD_MAXPOWER2, 1000, {});
        map(who).set(entity(who), Field::UNIT_FIELD_POWER2, rage, {});
    }
    [[nodiscard]] std::uint32_t rage(Guid who) { return field(who, Field::UNIT_FIELD_POWER2); }
    [[nodiscard]] std::uint32_t health(Guid who) { return field(who, Field::UNIT_FIELD_HEALTH); }
    [[nodiscard]] int points() { return world::combo_points(here(), entity(1)); }
    // Cast by 1 on 2, landed, with these rolls: 0.999 after them.
    void use(std::uint32_t spell, std::deque<float> next = {})
    {
        set_rage(1, 1000);
        told.clear();
        rolls = std::move(next);
        cast(1, spell, 2);
        BOOST_TEST_REQUIRE(refused(1) == -1);
        turn();
        rolls.clear();
    }
    [[nodiscard]] client::SpellGo go() const { return client::read_spell_go(heard(3, Opcode::SMSG_SPELL_GO).at(0)).value(); }
    [[nodiscard]] client::SpellDamage damage() const
    {
        auto const all = heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return client::read_spell_damage(all[0]).value();
    }
    // The roll that gives it, by the chances of this spell.
    [[nodiscard]] float roll_for(std::uint32_t spell, Outcome wanted)
    {
        spells::Caster const how;
        auto const table = world::chances_of(here(), {.spell = *world::spell_of(here(), spell), .by = entity(1), .on = entity(2), .how = how});
        BOOST_TEST_REQUIRE(table[wanted] > 0.5);
        double before = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(wanted); ++i)
            before += table.chances.at(i);
        return static_cast<float>((before + (table[wanted] / 2)) / 100);
    }
    // What is left of it after the armour of 2, that a player of level 60 strikes.
    [[nodiscard]] double after_armor(double amount)
    {
        return amount * (1 - combat::armor_share(version, static_cast<double>(field(2, Field::UNIT_FIELD_RESISTANCES)), 60));
    }
    [[nodiscard]] double attack_power()
    {
        auto const mods = field(1, Field::UNIT_FIELD_ATTACK_POWER_MODS);
        return static_cast<double>(field(1, Field::UNIT_FIELD_ATTACK_POWER)) + static_cast<std::int16_t>(mods & 0xFFFFU) + static_cast<std::int16_t>(mods >> 16U);
    }
    // Of the points and the cast alone.
    [[nodiscard]] std::string order(Guid who) const
    {
        std::string out;
        for (auto const& one : told)
        {
            if (one.session != 100 + who)
                continue;
            std::string word;
            switch (one.opcode)
            {
            case Opcode::SMSG_UPDATE_COMBO_POINTS: word = std::format("points {}", int{one.body.back()}); break;
            case Opcode::SMSG_SPELL_START: word = "start"; break;
            case Opcode::SMSG_SPELL_GO: word = "go"; break;
            case Opcode::SMSG_SPELLNONMELEEDAMAGELOG: word = "damage"; break;
            case Opcode::SMSG_SPELLLOGEXECUTE: word = "stopped"; break;
            case Opcode::SMSG_SPELL_FAILURE: word = "failure"; break;
            case Opcode::SMSG_CAST_RESULT: word = version == Expansion::classic && one.body.at(4) == 0 ? "" : "refused"; break;
            case Opcode::SMSG_SPELL_FAILED_OTHER: word = "failed"; break;
            case Opcode::SMSG_SPELL_COOLDOWN: word = "closed"; break;
            default: break;
            }
            if (!word.empty())
                out += (out.empty() ? "" : ", ") + word;
        }
        return out;
    }
    void put_on(Guid who, std::uint32_t aura)
    {
        cast(who, aura);
        turn();
        told.clear();
    }
    client::Strike strike(std::deque<float> next = {plainly, plainly})
    {
        told.clear();
        rolls = std::move(next);
        world::strike_with_weapon(here(), entity(1), entity(2), world::Hit::Hand::main);
        rolls.clear();
        auto const all = strikes(3, 1);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return all[0];
    }
};

bool near(double a, double b)
{
    return std::abs(a - b) <= 1.01;
}

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(abilities)

BOOST_DATA_TEST_CASE(points_then_a_finishing_move, each_version, version)
{
    bool const classic = version == Expansion::classic;
    Fencers play{version};
    play.cast(1, id::eviscerate, 2); // none yet
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::caster_aurastate)); // so a warrior reads it
    auto const before = play.health(2);
    play.use(id::sinister);
    // The weapon for a normal speed of 2.4 seconds, not its own of 2.0.
    auto const expected = play.after_armor(100 + (play.attack_power() / 14 * 2.4) + 68);
    BOOST_TEST(near(play.damage().damage, expected), play.damage().damage << " for " << expected);
    BOOST_TEST(before - play.health(2) == play.damage().damage);
    BOOST_TEST(play.damage().flags == 0U);
    BOOST_TEST(int{play.damage().schools} == 1);
    BOOST_TEST(play.rage(1) == 900U); // it costs, and gives none
    BOOST_TEST(play.points() == 1);
    // As official servers: the points before the start of the spell that gives them, and to who has them alone.
    BOOST_TEST(play.order(1) == (classic ? "start, go, damage" : "points 1, start, go, damage"));
    BOOST_TEST(play.order(2) == "start, go, damage");
    if (!classic)
        BOOST_TEST((play.heard(1, Opcode::SMSG_UPDATE_COMBO_POINTS)[0] == Bytes{0x01, 0x02, 0x01}));
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_COMBO_TARGET) == (classic ? 2U : 0U));
    BOOST_TEST((play.field(1, Field::PLAYER_FIELD_BYTES) >> 8U & 0xFFU) == (classic ? 1U : 0U));

    play.use(id::sinister);
    play.use(id::sinister);
    BOOST_TEST(play.points() == 3);
    auto const* const spell = world::spell_of(play.here(), id::eviscerate);
    play.use(id::eviscerate);
    BOOST_TEST(near(play.damage().damage, play.after_armor(54 + (3 * 170))));
    BOOST_TEST(play.points() == 0);
    BOOST_TEST(play.order(1) == (classic ? "start, go, damage" : "start, go, points 0, damage"));
    if (!classic)
        BOOST_TEST((play.heard(1, Opcode::SMSG_UPDATE_COMBO_POINTS)[0] == Bytes{0x00, 0x00}));
    BOOST_TEST(play.field(1, Field::PLAYER_FIELD_COMBO_TARGET) == 0U);
    BOOST_TEST((play.field(1, Field::PLAYER_FIELD_BYTES) >> 8U & 0xFFU) == 0U);
    BOOST_TEST((play.go().hits == std::vector<std::uint64_t>{1, 2}));
    BOOST_TEST(spell->effect[1] == 3);

    for (int i = 0; i < 7; ++i) // five at most
        play.use(id::sinister, {});
    BOOST_TEST(play.points() == 5);
    play.use(id::slice); // on oneself: 6 seconds, 21 with all the points
    BOOST_TEST(play.points() == 0);
    auto const& auras = play.here().registry().get<world::Auras>(play.entity(1)).all;
    BOOST_TEST_REQUIRE(auras.back().spell == id::slice);
    BOOST_TEST(auras.back().lasts->count() == 21'000);
}

BOOST_DATA_TEST_CASE(it_misses, each_version, version)
{
    Fencers play{version};
    play.use(id::sinister);
    for (auto const& [outcome, why] : {std::pair{Outcome::missed, Miss::missed}, std::pair{Outcome::dodged, Miss::dodged}, std::pair{Outcome::parried, Miss::parried}})
    {
        auto const before = play.health(2);
        play.use(id::sinister, {play.roll_for(id::sinister, outcome)});
        BOOST_TEST_REQUIRE(play.go().misses.size() == 1U);
        BOOST_TEST((play.go().misses[0].why == why));
        BOOST_TEST(play.go().hits.empty());
        BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG).empty());
        BOOST_TEST(play.health(2) == before);
        BOOST_TEST(play.rage(1) == 980U); // four fifths of 100 are given back
        if (version == Expansion::wotlk)
            BOOST_TEST(play.go().power_left.value_or(0) == 980U);
        if (outcome != Outcome::dodged)
            BOOST_TEST(play.points() == 1);
    }
    // A strike of a warrior that is dodged leaves it one point, for five seconds. It lost nothing of the others by missing.
    play.use(id::sinister);
    play.use(id::sinister);
    auto const had = play.points();
    play.use(id::eviscerate, {play.roll_for(id::eviscerate, Outcome::missed)});
    BOOST_TEST(play.rage(1) == 900U); // nothing is given back
    BOOST_TEST(play.points() == had);
    BOOST_TEST(world::in_combat(play.here(), play.entity(2)));
}

BOOST_DATA_TEST_CASE(what_may_not_be_avoided, each_version, version)
{
    Fencers play{version};
    spells::Caster const how;
    auto const chances = [&](std::uint32_t spell) {
        return world::chances_of(play.here(), {.spell = *world::spell_of(play.here(), spell), .by = play.entity(1), .on = play.entity(2), .how = how});
    };
    BOOST_TEST(chances(id::sinister)[Outcome::missed] == 5.0);
    BOOST_TEST(chances(id::sinister)[Outcome::dodged] > 0.0);
    BOOST_TEST(chances(id::sinister)[Outcome::parried] > 0.0);
    BOOST_TEST(chances(id::overpower)[Outcome::missed] == 5.0);
    BOOST_TEST(chances(id::overpower)[Outcome::dodged] == 0.0);
    BOOST_TEST(chances(id::overpower)[Outcome::parried] == 0.0);
    BOOST_TEST(chances(id::hammer)[Outcome::missed] == 5.0); // of no weapon: by its level
    BOOST_TEST(chances(id::hammer)[Outcome::dodged] == 0.0);
    BOOST_TEST(chances(id::hammer)[Outcome::parried] == 0.0);
    // Holy, and near: parried all the same.
    auto holy = *world::spell_of(play.here(), id::sinister);
    holy.school_mask = 2;
    BOOST_TEST(world::chances_of(play.here(), {.spell = holy, .by = play.entity(1), .on = play.entity(2), .how = how})[Outcome::parried] > 0.0);
    // From behind.
    play.face(2, home_x + 3, 0);
    BOOST_TEST(chances(id::sinister)[Outcome::dodged] == 0.0);
    BOOST_TEST(chances(id::sinister)[Outcome::parried] == 0.0);
}

BOOST_DATA_TEST_CASE(a_shield_stops_it, each_version, version)
{
    Fencers play{version, {{main_hand, 100}}, {{main_hand, 100}, {off_hand, 105}}};
    play.use(id::sinister);
    auto const plain = play.damage().damage;
    // In part: missed, its two amounts, the weapon, the critical, then the shield.
    play.use(id::sinister, {plainly, 0, 0, 0, plainly, 0});
    auto const its = world::stats_of(play.here(), play.entity(2))->block_value;
    BOOST_TEST_REQUIRE(its >= 30U);
    BOOST_TEST(play.damage().blocked == its);
    BOOST_TEST(play.damage().damage == plain - its);
    BOOST_TEST(play.go().misses.empty());
    // Whole, for the spells that say so.
    play.use(id::hamstring, {play.roll_for(id::hamstring, Outcome::blocked)});
    BOOST_TEST_REQUIRE(play.go().misses.size() == 1U);
    BOOST_TEST((play.go().misses[0].why == Miss::blocked));
    BOOST_TEST(play.rage(1) == 980U);
    // And never in part then; nor what no defense stops.
    play.use(id::hamstring, {plainly, 0, plainly, 0});
    BOOST_TEST(play.damage().blocked == 0U);
    play.use(id::sinister);
    play.use(id::overpower, {plainly, 0, 0, plainly, 0});
    BOOST_TEST(play.damage().blocked == 0U);
}

BOOST_DATA_TEST_CASE(what_it_does, each_version, version)
{
    Fencers play{version, {{main_hand, 100}, {off_hand, 103}}};
    auto const power = play.attack_power();
    // "150 % of the weapon, and 225": what was added before the part is made greater with it.
    play.use(id::backstab);
    auto const expected = play.after_armor(((100 + (power / 14 * 2.4)) * 1.5) + 225);
    BOOST_TEST(near(play.damage().damage, expected), play.damage().damage << " for " << expected);
    BOOST_TEST(play.points() == 1);
    // Critical: twice as much.
    play.use(id::backstab, {plainly, 0, 0, 0, 0, 0});
    BOOST_TEST(near(play.damage().damage, 2 * expected));
    BOOST_TEST(play.damage().flags == client::spell_damage_flag::critical);
    // The other hand: half of all, and its own speed when the spell does not say a normal one.
    play.use(id::off_handed);
    auto const other = play.after_armor((100 + (std::floor(power / 2) * 2 / 14 * 1.8) + 20) / 2);
    BOOST_TEST(near(play.damage().damage, other), play.damage().damage << " for " << other);
    // A hammer of light goes through armour, and strikes twice as hard when it is critical.
    play.use(id::hammer);
    BOOST_TEST(play.damage().damage == 200U);
    BOOST_TEST(int{play.damage().schools} == 2);
    // Who takes more.
    play.put_on(2, id::takes_more);
    play.use(id::hammer);
    BOOST_TEST(play.damage().damage == 300U);
    play.use(id::backstab);
    BOOST_TEST(near(play.damage().damage, 1.5 * expected));
    // Seated: critical, and it neither dodges nor parries.
    play.say(2, Opcode::CMSG_STANDSTATECHANGE, Bytes{1, 0, 0, 0});
    BOOST_TEST_REQUIRE(world::stand_state(play.here(), play.entity(2)) == 1);
    play.use(id::backstab);
    BOOST_TEST(play.damage().flags == client::spell_damage_flag::critical);
    BOOST_TEST(world::stand_state(play.here(), play.entity(2)) == 0);
}

BOOST_DATA_TEST_CASE(who_is_struck_gets_angry, each_version, version)
{
    Fencers play{version};
    play.set_rage(2, 0);
    play.use(id::backstab);
    BOOST_TEST(play.rage(2) > 0U);
    auto const by_a_blow = play.rage(2);
    play.set_rage(2, 0);
    play.use(id::hammer); // not of magic
    BOOST_TEST(play.rage(2) == 0U);
    play.strike();
    BOOST_TEST(play.rage(2) > 0U);
    BOOST_TEST(play.rage(2) < by_a_blow);
}

// The shields, what it takes more, what it is immune to: one way for the strikes and for the spells.
BOOST_DATA_TEST_CASE(the_strikes_too, each_version, version)
{
    Fencers play{version, {{main_hand, 104}}};
    auto const plain = play.strike({plainly, 0, 0, plainly, plainly});
    BOOST_TEST_REQUIRE(plain.lines.size() == 2U);
    BOOST_TEST(plain.lines[1].damage == 40U);
    play.put_on(2, id::barrier); // 15, of all schools
    auto const before = play.health(2);
    auto const held = play.strike();
    BOOST_TEST(held.lines[0].absorbed == 15U);
    BOOST_TEST(held.lines[0].damage == plain.lines[0].damage);
    BOOST_TEST(held.total == plain.total - 15U);
    BOOST_TEST(play.health(2) == before - held.total);
    BOOST_TEST((held.flags & flag::reaches) != 0U);
    BOOST_TEST(((held.flags & flag::partly_absorbed) != 0U) == (version == Expansion::wotlk));
    BOOST_TEST(!world::has_aura(play.here(), play.entity(2), id::barrier)); // it is empty
    BOOST_TEST(play.strike().total == plain.total);

    play.put_on(2, id::takes_more);
    auto const more = play.strike();
    BOOST_TEST(more.lines[1].damage == 60U);
    BOOST_TEST(near(more.lines[0].damage, 1.5 * plain.lines[0].damage));

    play.put_on(2, id::untouchable);
    auto const fire = play.strike(); // what burns of the sword still does
    BOOST_TEST((fire.state == VictimState::struck));
    BOOST_TEST(fire.total == 60U);
    Fencers other{version};
    other.put_on(2, id::untouchable);
    auto const whole = other.health(2);
    auto const nothing = other.strike();
    BOOST_TEST((nothing.state == VictimState::immune));
    BOOST_TEST(nothing.total == 0U);
    BOOST_TEST(nothing.flags == (flag::both_players));
    BOOST_TEST(other.health(2) == whole);
    other.use(id::sinister);
    BOOST_TEST_REQUIRE(other.go().misses.size() == 1U);
    BOOST_TEST((other.go().misses[0].why == Miss::immune));
    BOOST_TEST(other.rage(1) == 980U); // given back then too
    BOOST_TEST(other.points() == 0);
}

BOOST_DATA_TEST_CASE(points_come_and_go, each_version, version)
{
    { // a strike that is dodged gives a warrior one, for five seconds
        Fencers play{version};
        play.strike({play.roll_for(id::sinister, Outcome::dodged)});
        play.turn();
        BOOST_TEST(play.points() == 1);
        play.use(id::overpower);
        BOOST_TEST(play.points() == 0);
        play.strike({play.roll_for(id::sinister, Outcome::dodged)});
        play.wait(4900ms);
        BOOST_TEST(play.points() == 1);
        play.told.clear();
        play.wait(200ms);
        BOOST_TEST(play.points() == 0);
        BOOST_TEST(play.order(1) == (version == Expansion::classic ? "" : "points 0"));
    }
    { // those given for a time
        Fencers play{version};
        play.use(id::sinister);
        play.use(id::premeditation);
        BOOST_TEST(play.points() == 3);
        play.wait(8s);
        BOOST_TEST(play.points() == 1);
        play.use(id::premeditation);
        play.use(id::sinister); // now they stay
        BOOST_TEST(!world::has_aura(play.here(), play.entity(1), id::premeditation));
        play.wait(9s);
        BOOST_TEST(play.points() == 4);
        play.use(id::premeditation);
        play.use(id::eviscerate); // spent, there is nothing to take back later
        BOOST_TEST(!world::has_aura(play.here(), play.entity(1), id::premeditation));
    }
    { // who they are on dies
        Fencers play{version};
        play.use(id::sinister);
        play.type(2, ".die");
        play.turn();
        BOOST_TEST(play.points() == 0);
    }
    { // or goes
        Fencers play{version};
        play.use(id::sinister);
        play.type(2, ".go 0 0 0 1");
        play.turn();
        BOOST_TEST(play.points() == 0);
        BOOST_TEST(play.field(1, Field::PLAYER_FIELD_COMBO_TARGET) == 0U);
    }
    { // the end of the duel
        Fencers play{version};
        play.use(id::sinister);
        play.set_health(2, 50);
        play.use(id::sinister);
        BOOST_TEST(!world::may_strike(play.here(), play.entity(1), play.entity(2)));
        BOOST_TEST(play.points() == 0);
    }
    { // on another one, they begin again; on none, they are those it has
        Fencers play{version};
        play.use(id::sinister);
        auto const& spell = *world::spell_of(play.here(), id::sinister);
        BOOST_TEST(int{world::combo_points(play.here(), play.entity(1), play.entity(2))} == 1);
        BOOST_TEST(int{world::combo_points(play.here(), play.entity(1), play.entity(3))} == 0);
        world::win_combo_points(play.here(), play.entity(1), play.entity(3), 2, spell);
        BOOST_TEST(int{world::combo_points(play.here(), play.entity(1), play.entity(3))} == 2);
        BOOST_TEST(int{world::combo_points(play.here(), play.entity(1), play.entity(2))} == 0);
        play.cast(1, id::eviscerate, 2);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::caster_aurastate));
    }
}

BOOST_DATA_TEST_CASE(a_cast_is_stopped, each_version, version)
{
    Fencers play{version};
    auto const mana = [&] {
        play.here().set(play.entity(2), Field::UNIT_FIELD_MAXPOWER1, 1000, {});
        play.here().set(play.entity(2), Field::UNIT_FIELD_POWER1, 1000, {});
    };
    mana();
    play.use(id::bash); // it casts nothing
    BOOST_TEST(play.order(2) == "start, go, damage");
    play.cast(2, id::lesser_heal, 2);
    BOOST_TEST_REQUIRE(world::is_casting(play.here(), play.entity(2)));
    play.use(id::bash);
    BOOST_TEST(!world::is_casting(play.here(), play.entity(2)));
    BOOST_TEST(play.order(2).starts_with("start, go, stopped, failure"));
    BOOST_TEST(play.order(2).ends_with("closed, damage"));
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::dont_report));
    auto const closed = play.heard(2, Opcode::SMSG_SPELL_COOLDOWN);
    BOOST_TEST_REQUIRE(closed.size() == 1U);
    BOOST_TEST((closed[0] == client::write_spell_cooldowns(2, 2, std::vector<client::SpellCooldown>{{.spell = id::lesser_heal, .ms = 6000}})));
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_COOLDOWN).empty());
    BOOST_TEST((play.heard(3, Opcode::SMSG_SPELLLOGEXECUTE).at(0) ==
        client::write_interruption({.target = 2, .caster = 1, .spell = id::bash, .stopped = id::lesser_heal})));
    // Of its school none, of another one yes; for six seconds.
    play.cast(2, id::lesser_heal, 2);
    BOOST_TEST(!world::is_casting(play.here(), play.entity(2)));
    play.cast(2, id::fireball, 1);
    BOOST_TEST(world::is_casting(play.here(), play.entity(2)));
    play.wait(6100ms);
    mana();
    play.cast(2, id::lesser_heal, 2);
    BOOST_TEST(world::is_casting(play.here(), play.entity(2)));
}

BOOST_DATA_TEST_CASE(a_shot, each_version, version)
{
    Fencers play{version, {{main_hand, 100}, {ranged_slot, 106}, {in_the_bag, arrow}}};
    auto const arrows = [&] {
        int all = 0;
        for (auto const& row : play.state(1).rows.item)
            all += row.entry == arrow ? row.stack_count : 0;
        return all;
    };
    BOOST_TEST_REQUIRE(arrows() == 2);
    play.use(id::shot);
    auto const& bow = world::stats_of(play.here(), play.entity(1))->attacks[2];
    BOOST_TEST(near(play.damage().damage, play.after_armor(static_cast<double>(bow.min) + 50)));
    BOOST_TEST((play.go().ammunition == std::optional{client::Ammunition{.display = 5996, .inventory_type = 24}}));
    BOOST_TEST((client::read_spell_start(play.heard(3, Opcode::SMSG_SPELL_START).at(0)).value().ammunition == play.go().ammunition));
    BOOST_TEST(arrows() == 1);
    play.wait(2500ms); // it waits as long as a shot of the bow does
    // It is shown its last one too, then has none; one that misses is gone all the same.
    play.use(id::shot, {play.roll_for(id::shot, Outcome::missed)});
    BOOST_TEST(play.go().misses.size() == 1U);
    BOOST_TEST(play.go().ammunition.has_value());
    BOOST_TEST(arrows() == 0);
    play.wait(2500ms);
    play.told.clear();
    play.cast(1, id::shot, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::no_ammo));
}

BOOST_DATA_TEST_CASE(in_place_of_a_swing, each_version, version)
{
    Fencers play{version};
    play.attack(1, 2);
    BOOST_TEST(play.rhythm(1, 100ms) == "1");
    play.set_rage(1, 1000);
    play.told.clear();
    play.cast(1, id::heroic, 2);
    BOOST_TEST(play.refused(1) == -1);
    BOOST_TEST(play.order(3) == "start");
    BOOST_TEST(play.rage(1) == 1000U); // not paid yet
    BOOST_TEST(play.rhythm(1, 2s).empty()); // no strike of its own then
    play.turn();
    auto const expected = play.after_armor(100 + (play.attack_power() / 14 * 2) + 30);
    BOOST_TEST(near(play.damage().damage, expected), play.damage().damage << " for " << expected);
    BOOST_TEST(play.order(3) == "start, go, damage");
    BOOST_TEST(play.rage(1) == 900U);
    BOOST_TEST(play.rhythm(1, 2s) == "18"); // and the next is a strike again
    // Missed: most of it is given back.
    play.set_rage(1, 1000);
    play.told.clear();
    play.cast(1, id::heroic, 2);
    play.rolls = {play.roll_for(id::heroic, Outcome::missed)};
    play.wait(2s);
    BOOST_TEST_REQUIRE(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.go().misses.size() == 1U);
    BOOST_TEST(play.rage(1) == 980U);
}

// By what the row of the spell says, in the three versions.
BOOST_DATA_TEST_CASE(what_is_given_back, each_version, version)
{
    gamedata::Spell spell;
    spells::Caster how;
    BOOST_TEST(world::given_back(version, spell, how, 450) == 0U);
    spell.attributes_ex = 0x08000000;
    BOOST_TEST(world::given_back(version, spell, how, 450) == 360U);
    spell.attributes_ex = 0x00100000;
    BOOST_TEST(world::given_back(version, spell, how, 350) == 0U);
    spells::Modifiers modifiers{version, 7}; // a talent of 3.3.5a: 80 % less of it is lost
    spell.spell_class_set = 7;
    spell.spell_class_mask = {1, 0, 0};
    modifiers.add(static_cast<spells::Op>(30), true, {1, 0, 0}, -80);
    how.modifiers = &modifiers;
    BOOST_TEST(world::given_back(version, spell, how, 350) == (version == Expansion::wotlk ? 280U : 0U));
}

BOOST_AUTO_TEST_SUITE_END()
