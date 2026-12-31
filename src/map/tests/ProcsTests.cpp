// SPDX-License-Identifier: MIT
// What the auras and the talents of two that fight set off, when, how it is told, what it does.
#include "map/tests/SwordPlay.h"

#include "map/world/Procs.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t set_off = 0x105; // SMSG_SPELL_GO of what an aura sets off

class Avengers : public Swordplay
{
public:
    explicit Avengers(Expansion given, std::vector<std::uint32_t> const& talents = {}) : Swordplay(given)
    {
        for (auto const one : talents)
            learn(1, one);
        for (Guid const one : {1, 2})
            set_health(one, 5000);
        turn();
        told.clear();
    }
    void learn(Guid who, std::uint32_t spell)
    {
        world::learn(map(who), entity(who), spell);
        turn();
        told.clear();
    }
    // Put on `on` by `who`, whatever it may cast.
    void put(Guid who, Guid on, std::uint32_t spell, std::array<std::int32_t, 3> const& amounts = {})
    {
        world::put_aura(map(on), entity(on), {.spell = *world::spell_of(map(on), spell), .caster = who, .level = 60, .effects = 1, .harmful = who != on, .amounts = amounts, .lasts = 1800s});
        world::settle(map(on), entity(on));
        turn();
        told.clear();
    }
    void hit(Guid who = 1, Guid on = 2, bool critical = false)
    {
        world::strike(here(), {.by = entity(who), .on = entity(on), .hit = {.kind = world::Hit::Kind::weapon, .critical = critical, .damage = 10}},
            [&](world::MapCopy& m, world::Taken const&) { m.send(entity(3), Opcode::SMSG_ATTACKERSTATEUPDATE, {}); });
    }
    void set_power(Guid who, Field most, Field now_field, std::uint32_t value)
    {
        map(who).set(entity(who), most, 1000, {});
        map(who).set(entity(who), now_field, value, {});
    }
    [[nodiscard]] std::uint32_t rage() { return field(1, Field::UNIT_FIELD_POWER2); }
    [[nodiscard]] std::uint32_t health(Guid who) { return field(who, Field::UNIT_FIELD_HEALTH); }
    [[nodiscard]] bool has(Guid who, std::uint32_t spell) { return world::has_aura(map(who), entity(who), spell); }
    [[nodiscard]] std::vector<client::SpellGo> gone(std::uint32_t spell) const
    {
        std::vector<client::SpellGo> out;
        for (auto const& body : heard(3, Opcode::SMSG_SPELL_GO))
            if (auto one = client::read_spell_go(body).value(); one.head.spell == spell)
                out.push_back(std::move(one));
        return out;
    }
    // How many turns from now until it goes; 0: it went already; -1: never.
    [[nodiscard]] int turns_until(std::uint32_t spell)
    {
        for (int at = 0; at < 30; ++at)
        {
            if (!gone(spell).empty())
                return at;
            turn();
        }
        return -1;
    }
    [[nodiscard]] std::string order() const
    {
        std::string out;
        for (auto const& one : told)
            if (one.session == 103)
                switch (one.opcode)
                {
                case Opcode::SMSG_SPELL_START: out += "start "; break;
                case Opcode::SMSG_SPELL_GO: out += "go "; break;
                case Opcode::SMSG_ATTACKERSTATEUPDATE: out += "blow "; break;
                default: break;
                }
        return out;
    }
    [[nodiscard]] std::uint16_t charges(Guid who, std::uint32_t spell)
    {
        for (auto const& aura : map(who).registry().get<world::Auras>(entity(who)).all)
            if (aura.spell == spell)
                return aura.charges;
        return 0;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(what_auras_set_off)

BOOST_DATA_TEST_CASE(with_the_blow, each_version, version)
{
    Avengers play{version, {id::avenges}};
    play.hit();
    play.wait(2s);
    BOOST_TEST(!play.has(1, id::avenged)); // it was not critical
    play.told.clear();
    play.hit(1, 2, true);
    BOOST_TEST(play.has(1, id::avenged)); // there already
    play.turn();
    BOOST_TEST(play.order() == "go blow ");
    BOOST_TEST_REQUIRE(play.gone(id::avenged).size() == 1U);
    auto const go = play.gone(id::avenged)[0];
    BOOST_TEST(go.head.flags == set_off);
    BOOST_TEST(int{go.head.count} == 0);
    BOOST_TEST(go.head.caster == 1U);
    BOOST_TEST(go.hits == std::vector<std::uint64_t>{1}, boost::test_tools::per_element());
    BOOST_TEST(play.heard(1, Opcode::SMSG_CAST_RESULT).empty()); // nobody asked for it
}

BOOST_DATA_TEST_CASE(at_the_next_batch, each_version, version)
{
    Avengers play{version, {id::unbridled}};
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER2, Field::UNIT_FIELD_POWER2, 0);
    play.rolls = {0, 0.5F}; // it is set off, 0.6 s after the blow
    play.hit();
    BOOST_TEST(play.rage() == 0U);
    BOOST_TEST(play.turns_until(id::gives_rage) == 6);
    BOOST_TEST(play.rage() == 100U);
    BOOST_TEST(play.order() == "blow go ");
    BOOST_TEST(play.gone(id::gives_rage)[0].head.flags == set_off);

    rules::Rules strict;
    BOOST_TEST(strict.set(rules::Rule::proc_delay, 0));
    world::shared_of(*play.world).game = strict;
    play.told.clear();
    play.hit();
    BOOST_TEST(play.gone(id::gives_rage).empty());
    BOOST_TEST(play.turns_until(id::gives_rage) == 1);
}

BOOST_DATA_TEST_CASE(one_that_misses_sets_nothing_off, each_version, version)
{
    Avengers play{version, {id::unbridled}};
    world::strike(play.here(), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::weapon, .missed = client::Miss::dodged}});
    BOOST_TEST(play.turns_until(id::gives_rage) == -1);
    play.learn(1, id::retorts); // but for those that wait for it
    play.hit();
    BOOST_TEST(play.turns_until(id::gives_rage) == 8);
    play.told.clear();
    world::unlearn(play.here(), play.entity(1), id::unbridled);
    play.hit();
    BOOST_TEST(play.turns_until(id::gives_rage) == -1);
    world::strike(play.here(), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::weapon, .missed = client::Miss::dodged}});
    BOOST_TEST(play.turns_until(id::gives_rage) == 8);
}

// Two for one blow, and an aura of its enemy.
BOOST_DATA_TEST_CASE(several_for_one_blow, each_version, version)
{
    Avengers play{version, {id::unbridled, id::avenges}};
    play.put(1, 2, id::enlightens);
    play.hit(1, 2, true);
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1, 0); // a warrior has none by itself: its new aura made its characteristics again
    play.wait(1s);
    BOOST_TEST(play.gone(id::avenged).size() == 1U);
    BOOST_TEST(play.gone(id::gives_rage).size() == 1U);
    BOOST_TEST_REQUIRE(play.gone(id::enlightened).size() == 1U);
    auto const go = play.gone(id::enlightened)[0]; // cast by who struck, on itself; the client does not know it: with its start
    BOOST_TEST(go.head.caster == 1U);
    BOOST_TEST(go.head.flags == 0x109U);
    auto const starts = play.heard(3, Opcode::SMSG_SPELL_START);
    BOOST_TEST_REQUIRE(starts.size() == 1U); // of that one alone
    auto const start = client::read_spell_start(starts[0]).value();
    BOOST_TEST(start.head.spell == id::enlightened);
    BOOST_TEST(start.head.flags == 0xBU);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_POWER1) == 25U);
}

BOOST_DATA_TEST_CASE(what_is_set_off_sets_nothing_off, each_version, version)
{
    Avengers play{version, {id::sparks, id::arcane_mind}};
    auto const before = play.health(2);
    play.hit();
    play.wait(2s);
    BOOST_TEST(play.gone(id::spark).size() == 1U);
    BOOST_TEST(play.health(2) == before - 15);
    BOOST_TEST(!play.has(1, id::arcane_power));
    play.told.clear();
    world::strike(play.here(), {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 5}});
    BOOST_TEST(play.turns_until(id::arcane_power) == 4); // a spell: at the next batch
}

BOOST_DATA_TEST_CASE(an_aura_with_charges, each_version, version)
{
    Avengers play{version};
    play.learn(2, id::burns_back);
    play.cast(2, id::burns_back);
    play.turn();
    BOOST_TEST(int{play.charges(2, id::burns_back)} == 2);
    auto const kept = play.state(2);
    BOOST_TEST_REQUIRE(kept.rows.character_aura.size() == 1U);
    BOOST_TEST(int{kept.rows.character_aura[0].charges} == 2);
    auto const before = play.health(1);
    play.hit();
    play.wait(1s);
    BOOST_TEST(play.health(1) == before - 30);
    BOOST_TEST(int{play.charges(2, id::burns_back)} == 1);
    BOOST_TEST(int{play.state(2).rows.character_aura[0].charges} == 1);
    // Three blows before the next batch: the charge is spent once, and the aura stays until then.
    play.told.clear();
    for (int i = 0; i < 3; ++i)
    {
        play.hit();
        for (auto& aura : play.here().registry().get<world::Auras>(play.entity(2)).all) // it may change meanwhile
            aura.amounts[0] += aura.spell == id::burns_back ? 1 : 0;
        world::its_auras_changed(play.here(), play.entity(2));
    }
    BOOST_TEST(play.has(2, id::burns_back));
    play.wait(1s);
    BOOST_TEST(play.health(1) == before - 60);
    BOOST_TEST(!play.has(2, id::burns_back));
    // Cast again, it is whole.
    play.cast(2, id::burns_back);
    play.turn();
    play.hit();
    play.cast(2, id::burns_back);
    play.wait(1s);
    BOOST_TEST(int{play.charges(2, id::burns_back)} == 2);
    // The door for the others.
    auto const id = play.map(2).registry().get<world::Auras>(play.entity(2)).all.back().id;
    BOOST_TEST(world::spend_a_charge(play.map(2), play.entity(2), id));
    BOOST_TEST(world::spend_a_charge(play.map(2), play.entity(2), id));
    BOOST_TEST(!world::spend_a_charge(play.map(2), play.entity(2), id));
    BOOST_TEST(!play.has(2, id::burns_back));
}

BOOST_DATA_TEST_CASE(charges_that_were_kept, each_version, version)
{
    Avengers play{version};
    for (auto const& [guid, kept, has] : {std::tuple{Guid{4}, 1, 1}, std::tuple{Guid{5}, 0, 2}}) // nothing was written of the second one: it is whole
    {
        auto who = Play::character(guid, priest, {}, 60, home_x + 25);
        who.rows.character_aura.push_back({.aura_index = 0, .spell_id = static_cast<std::int32_t>(id::burns_back), .caster_guid = guid, .item_id = {}, .stack_count = 1,
            .charges = static_cast<std::int16_t>(kept), .max_duration_ms = 1'800'000, .remaining_ms = 1'000'000});
        who.rows.character_aura_effect.push_back({.aura_index = 0, .effect_index = 0, .base_points = 30, .periodic_time_ms = 0});
        play.enter(std::move(who));
        BOOST_TEST(int{play.charges(guid, id::burns_back)} == has);
    }
}

BOOST_DATA_TEST_CASE(the_duel_ends_meanwhile, each_version, version)
{
    Avengers play{version, {id::sparks, id::unbridled}};
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER2, Field::UNIT_FIELD_POWER2, 0);
    play.set_health(2, 10);
    play.hit();
    BOOST_TEST(!world::are_fighting(play.here(), play.entity(1), play.entity(2)));
    play.wait(2s);
    BOOST_TEST(play.gone(id::spark).empty()); // it may not be struck any more
    BOOST_TEST(play.gone(id::gives_rage).size() == 1U);
}

BOOST_DATA_TEST_CASE(who_has_it_leaves_meanwhile, each_version, version)
{
    Avengers play{version, {id::unbridled}};
    play.hit();
    play.world->remove(1);
    play.wait(2s);
    BOOST_TEST(play.gone(id::gives_rage).empty());
}

BOOST_DATA_TEST_CASE(one_that_was_put_out, each_version, version)
{
    Avengers play{version, {id::unbridled}};
    for (auto& aura : play.here().registry().get<world::Auras>(play.entity(1)).all)
        if (aura.spell == id::unbridled)
            aura.effects = 0;
    world::its_auras_changed(play.here(), play.entity(1));
    play.hit();
    BOOST_TEST(play.turns_until(id::gives_rage) == -1);
}

BOOST_DATA_TEST_CASE(it_is_forgotten_with_its_talent, each_version, version)
{
    Avengers play{version, {id::unbridled}};
    world::unlearn(play.here(), play.entity(1), id::unbridled);
    play.rolls = {0.5F};
    play.hit();
    BOOST_TEST(play.rolls.size() == 1U); // nobody threw the dice for it
    BOOST_TEST(play.turns_until(id::gives_rage) == -1);
}

BOOST_DATA_TEST_CASE(a_heal_gives_a_part_of_its_cost, each_version, version)
{
    Avengers play{version, {id::illuminated}};
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1, 500);
    play.cast(1, id::lesser_heal, 1);
    play.wait(1500ms);
    BOOST_TEST_REQUIRE(play.gone(id::lesser_heal).size() == 1U);
    BOOST_TEST(play.turns_until(id::enlightened) == 4);
    BOOST_TEST(play.gone(id::enlightened).at(0).head.flags == (set_off | 0x8U)); // one that goes through walls
    auto const all = play.heard(3, Opcode::SMSG_SPELLENERGIZELOG);
    BOOST_TEST_REQUIRE(all.size() == 1U);
    BOOST_TEST(int{all[0].at(all[0].size() - 4)} == 18); // of the 30 it cost
}

BOOST_DATA_TEST_CASE(a_shock_makes_a_pain_last, each_version, version)
{
    Avengers play{version, {id::suffers, id::slowly}};
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER2, Field::UNIT_FIELD_POWER2, 0);
    play.learn(1, id::pain);
    play.learn(1, id::shock);
    play.set_power(1, Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1, 500);
    play.cast(1, id::pain, 2);
    play.wait(10s);
    BOOST_TEST(play.gone(id::gives_rage).size() == 3U); // one for each tick
    BOOST_TEST(play.has(2, id::pain));
    play.cast(1, id::shock, 2);
    play.wait(10s);
    BOOST_TEST(play.has(2, id::pain)); // it was to end after 15
    play.wait(6s);
    BOOST_TEST(!play.has(2, id::pain));
}

BOOST_DATA_TEST_CASE(every_few_seconds, each_version, version)
{
    Avengers play{version, {id::warms_up}};
    play.wait(11s);
    BOOST_TEST(play.gone(id::gives_rage).size() == 2U);
}

BOOST_DATA_TEST_CASE(what_is_not_done_here, each_version, version)
{
    std::string said; // before the log, that writes in it from another thread until it ends
    Avengers play{version, {id::begins_nothing}};
    play.log.add_function({.pattern = "%v\n", .channels = {}, .call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    for (int i = 0; i < 3; ++i)
    {
        play.hit();
        play.wait(1s);
    }
    play.log.flush();
    BOOST_TEST(play.gone(id::drains).empty());
    auto const at = said.find("set off by an aura, nothing does its effect 9 yet");
    BOOST_TEST(at != std::string::npos, said);
    BOOST_TEST(said.find("set off by an aura", at + 5) == std::string::npos); // once
    // One that would set it off is not cast either; one that sets off what is done here is.
    // Nor one whose events only spend its charge: what it is for is not done.
    for (auto const spell : {id::for_nothing, id::sends_back, id::only_counts})
    {
        play.learn(1, spell);
        play.cast(1, spell);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
    }
    play.learn(1, id::enlightens);
    play.cast(1, id::enlightens, 2);
    BOOST_TEST(play.refused(1) == -1);
    play.turn();
    BOOST_TEST(play.has(2, id::enlightens));
}

BOOST_AUTO_TEST_SUITE_END()
