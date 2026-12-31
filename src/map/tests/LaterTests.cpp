// SPDX-License-Identifier: MIT
// What a spell sends to someone: when it lands, on whom, and when it is lost.
#include "map/tests/DuelPlay.h"

#include "map/world/Blows.h"
#include "map/world/Death.h"
#include "map/world/Later.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using world::SentSpell;

namespace cm::map::test
{

inline std::vector<std::string>& landed()
{
    static std::vector<std::string> all;
    return all;
}
inline void land(world::MapCopy& m, entt::entity from, entt::entity on, SentSpell const& sent)
{
    landed().push_back(std::format("{} on {}: {}{}", m.ref(from).guid, m.ref(on).guid, sent.amounts[0], sent.critical ? "!" : ""));
}
inline void strike(world::MapCopy& m, entt::entity from, entt::entity on, SentSpell const& sent)
{
    land(m, from, on, sent);
    world::strike(m, {.by = from, .on = on, .hit = {.kind = world::Hit::Kind::magic, .spell = sent.spell, .damage = static_cast<std::uint32_t>(sent.amounts[0])}});
}

class Shots : public Two
{
public:
    explicit Shots(Expansion given) : Two(given)
    {
        landed().clear();
        world->give_corpse_numbers(501, 600);
        fight();
    }
    void send(Guid from, Guid on, std::chrono::milliseconds flight, std::int32_t amount, world::Land with = &land, bool harmful = true)
    {
        world::send_later(map(from), entity(from), entity(on), now + flight, {.spell = id::fireball, .effects = 1, .amounts = {amount, 0, 0}, .critical = amount == 7, .harmful = harmful}, with);
    }
    [[nodiscard]] std::size_t waiting(Guid on) { return world::on_their_way_to(map(on), entity(on)); }
};
using Texts = std::vector<std::string>;
inline auto const in_order = boost::test_tools::per_element();

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(later)

BOOST_DATA_TEST_CASE(it_lands_when_its_time_comes, each_version, version)
{
    Shots play{version};
    play.send(1, 2, 0ms, 1);
    play.send(2, 1, 250ms, 7);
    play.send(1, 2, 200ms, 3);
    BOOST_TEST(landed().empty()); // never at once
    BOOST_TEST(play.waiting(2) == 2U);
    play.turn();
    BOOST_TEST(landed() == Texts{"1 on 2: 1"}, in_order);
    play.turn();
    BOOST_TEST(landed().size() == 2U);
    play.turn();
    BOOST_TEST(landed() == (Texts{"1 on 2: 1", "1 on 2: 3", "2 on 1: 7!"}), in_order);
    BOOST_TEST(play.waiting(1) + play.waiting(2) == 0U);
}

// Two that cross: the first to arrive ends the duel, the other one is lost.
BOOST_DATA_TEST_CASE(a_duel_that_ends_meanwhile, each_version, version)
{
    Shots play{version};
    play.send(1, 2, 300ms, 100'000, &strike);
    play.send(2, 1, 300ms, 100'000, &strike);
    play.send(1, 2, 400ms, 50, &strike);
    play.turn(5);
    BOOST_TEST(landed() == Texts{"2 on 1: 100000"}, in_order); // the same time: by GUID of whom it is for
    BOOST_TEST(play.is_over());
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == 1U);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) > 50U);
}

BOOST_DATA_TEST_CASE(who_is_gone_or_dead_meanwhile, each_version, version)
{
    { // who cast it, out of the world
        Shots play{version};
        play.send(1, 2, 300ms, 1);
        play.send(1, 2, 300ms, 2, &land, false);
        play.world->remove(1);
        play.turn(5);
        BOOST_TEST(landed().empty());
        BOOST_TEST(play.waiting(2) == 0U);
    }
    { // whom it is for, out and in again: it is another
        Shots play{version};
        play.send(1, 2, 300ms, 2, &land, false);
        play.world->remove(2);
        play.enter(2, priest, {}, 60, home_x + 10);
        play.turn(5);
        BOOST_TEST(landed().empty());
    }
    { // on another map
        Shots play{version};
        play.send(1, 2, 500ms, 2, &land, false);
        play.type(2, ".go 0 0 0 1");
        play.turn(8);
        BOOST_TEST(landed().empty());
    }
    for (Guid const dead : {1, 2}) // a dead one still strikes, until its duel is over; nothing that harms or helps the living is for the dead
    {
        Shots play{version};
        play.type(dead, ".die");
        play.send(1, 2, 200ms, 9);
        play.turn(3);
        BOOST_TEST(landed().size() == 1U); // sent to who was dead already: its own affair
        landed().clear();
        Shots other{version};
        other.send(1, 2, 200ms, 1);
        other.send(1, 2, 200ms, 2, &land, false);
        other.type(dead, ".die");
        other.turn(3);
        BOOST_TEST(landed().size() == (dead == 1 ? 2U : 0U));
    }
    { // one that raises is for who is dead still
        Shots play{version};
        play.type(2, ".die");
        play.send(1, 2, 200ms, 1, &land, false);
        play.type(2, ".revive");
        play.turn(3);
        BOOST_TEST(landed().empty());
    }
}

BOOST_AUTO_TEST_SUITE_END()
