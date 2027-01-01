// SPDX-License-Identifier: MIT
// What a spell lays on the ground: told, who has its aura, its ticks, its end. In the three versions.
#include "map/tests/AreaPlay.h"
#include "map/tests/Partings.h"

#include "game/client/packets/Update.h"
#include "map/world/Ground.h"
#include "map/world/Speeds.h"
#include "map/world/Travel.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using Guids = Crowd::Guids;

namespace
{

// Those that this one was told of, as they came.
std::vector<client::CreatedObject> grounds(Crowd const& play, Guid who)
{
    std::vector<client::CreatedObject> out;
    for (auto const& body : play.heard(who, Opcode::SMSG_UPDATE_OBJECT))
        if (auto const blocks = client::read_update_blocks(body))
            for (auto const& one : blocks->created)
                if (one.type_id == 6)
                    out.push_back(one);
    return out;
}
std::vector<std::uint64_t> gone_from_sight(Crowd const& play, Guid who)
{
    std::vector<std::uint64_t> out;
    for (auto const& body : play.heard(who, Opcode::SMSG_UPDATE_OBJECT))
        if (auto const blocks = client::read_update_blocks(body))
            out.insert(out.end(), blocks->out_of_range.begin(), blocks->out_of_range.end());
    for (auto const& body : play.heard(who, Opcode::SMSG_DESTROY_OBJECT))
        out.push_back(destroyed(body));
    return out;
}
std::uint32_t value(client::CreatedObject const& object, Field field, std::size_t offset = 0)
{
    auto const slot = client::slot(field);
    return slot && slot->position + offset < object.values.size() ? object.values[slot->position + offset] : 0;
}
std::vector<std::uint32_t> ticks(Crowd const& play, Guid on)
{
    std::vector<std::uint32_t> out;
    for (auto const& body : play.heard(5, Opcode::SMSG_PERIODICAURALOG))
        if (auto const one = client::read_periodic_damage_log(body).value(); one.damage.target == on)
            out.push_back(one.damage.damage);
    return out;
}
std::size_t how_many(Crowd& play)
{
    return play.map(1).registry().view<world::Ground>().size();
}

} // namespace

BOOST_AUTO_TEST_SUITE(on_the_ground)

BOOST_DATA_TEST_CASE(it_is_told, each_version, version)
{
    Crowd play{version};
    play.aim(id::flames, 20, 3);
    play.turn();
    for (Guid const who : {1U, 2U, 5U})
    {
        auto const all = grounds(play, who);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        auto const& one = all[0];
        BOOST_TEST(one.guid >> 48U == 0xF100U);
        BOOST_TEST(one.movement.x == home_x + 20);
        BOOST_TEST(one.movement.y == home_y + 3);
        BOOST_TEST(one.movement.z == home_z);
        BOOST_TEST(value(one, Field::OBJECT_FIELD_GUID) == static_cast<std::uint32_t>(one.guid));
        BOOST_TEST(value(one, Field::OBJECT_FIELD_TYPE) == 0x41U);
        BOOST_TEST(value(one, Field::OBJECT_FIELD_ENTRY) == id::flames);
        BOOST_TEST(std::bit_cast<float>(value(one, Field::OBJECT_FIELD_SCALE_X)) == 1);
        BOOST_TEST(value(one, Field::DYNAMICOBJECT_CASTER) == 1U);
        BOOST_TEST(value(one, Field::DYNAMICOBJECT_BYTES) == 1U);
        BOOST_TEST(value(one, Field::DYNAMICOBJECT_SPELLID) == id::flames);
        BOOST_TEST(std::bit_cast<float>(value(one, Field::DYNAMICOBJECT_RADIUS)) == 5);
        if (version != Expansion::classic) // the same number in both, or the client shows it too early
            BOOST_TEST(value(one, Field::DYNAMICOBJECT_CASTTIME) == play.gone(id::flames).at(0).server_ms);
        if (version != Expansion::wotlk)
            BOOST_TEST(std::bit_cast<float>(value(one, Field::DYNAMICOBJECT_POS_X)) == home_x + 20);
    }
    auto const guid = grounds(play, 5).at(0).guid;
    play.told.clear();
    play.wait(7900ms);
    BOOST_TEST(gone_from_sight(play, 5) == std::vector{guid}, boost::test_tools::per_element());
    BOOST_TEST(how_many(play) == 0U);
}

// The time that is told is that when it was begun, not that when it goes.
BOOST_DATA_TEST_CASE(the_time_it_was_begun, each_version, version)
{
    Crowd play{version};
    auto const begun = play.map(1).now_ms();
    play.cast(1, id::lesser_heal, 5);
    play.wait(1600ms);
    auto const all = play.gone(id::lesser_heal);
    BOOST_TEST_REQUIRE(all.size() == 1U);
    BOOST_TEST(all[0].server_ms == (version == Expansion::classic ? 0U : begun)); // 1.12.1 has none
}

// Neither without a place, nor too far.
BOOST_DATA_TEST_CASE(it_asks_for_a_place, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::flames);
    BOOST_TEST(play.refusal() == play.number(spells::CastResult::bad_targets));
    play.told.clear();
    play.aim(id::flames, 41);
    BOOST_TEST(play.refusal() == play.number(spells::CastResult::out_of_range));
    BOOST_TEST(how_many(play) == 0U);
}

BOOST_DATA_TEST_CASE(who_stands_in_it, each_version, version)
{
    Crowd play{version};
    play.stand(2, 20);
    play.stand(3, 25);
    play.stand(4, 26);
    play.aim(id::flames, 20);
    BOOST_TEST(play.hits(id::flames) == (Guids{2, 3}), boost::test_tools::per_element()); // what is done at once
    play.turn();
    BOOST_TEST(play.with_aura(id::flames) == (Guids{2, 3}), boost::test_tools::per_element());
    auto const& aura = play.map(2).registry().get<world::Auras>(play.entity(2)).all.back();
    BOOST_TEST(!aura.lasts.has_value()); // its time is told to nobody
    BOOST_TEST(aura.harmful);
    play.stand(4, 24); // comes in
    play.stand(3, 26); // goes out
    play.wait(500ms);
    BOOST_TEST(play.with_aura(id::flames) == (Guids{2, 4}), boost::test_tools::per_element());
    play.wait(7500ms);
    BOOST_TEST(play.with_aura(id::flames).empty());
    // Every two seconds, the last one at the end, all at the same time: who came in half a second late lost nothing.
    BOOST_TEST(ticks(play, 2) == (std::vector<std::uint32_t>{5, 5, 5, 5}), boost::test_tools::per_element());
    BOOST_TEST(ticks(play, 3).empty());
    BOOST_TEST(ticks(play, 4) == (std::vector<std::uint32_t>{5, 5, 5, 5}), boost::test_tools::per_element());
    BOOST_TEST(play.health(2) == 960U);
    BOOST_TEST(play.health(5) == 1000U);
}

// Its amount is made anew at each tick, with the power its caster has by then.
BOOST_DATA_TEST_CASE(under_who_casts, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::holy_ground);
    auto const go = play.gone(id::holy_ground).at(0);
    BOOST_TEST(go.hits.size() == 3U); // named, though nothing is done to them yet
    BOOST_TEST((go.targets.mask & client::target_flag::to_place) != 0U);
    BOOST_TEST(go.targets.to.x == home_x);
    play.stand(1, 30); // it stays
    play.wait(2100ms);
    world::learn(play.map(1), play.entity(1), id::holy_power);
    play.wait(2000ms);
    auto const more = version == Expansion::wotlk ? 14U : 10U; // the share is in the client's row in 3.3.5a alone
    BOOST_TEST(ticks(play, 2) == (std::vector<std::uint32_t>{10, 10, more, more}), boost::test_tools::per_element());
    // Not shared between them, however many.
    BOOST_TEST_REQUIRE(world::shared_of(*play.world).game.set(rules::Rule::cast_area_targets, 1));
    play.told.clear();
    play.wait(1000ms);
    BOOST_TEST(ticks(play, 4) == std::vector{more}, boost::test_tools::per_element());
}

// Two of the same: the aura is there once, until the last one is over.
BOOST_DATA_TEST_CASE(two_of_them, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::holy_ground);
    play.wait(4100ms); // so that they do not look around at the same time
    play.cast(1, id::holy_ground);
    for (int i = 0; i < 45; ++i) // the first one is over meanwhile
    {
        play.turn();
        BOOST_TEST(play.with_aura(id::holy_ground) == (Guids{2, 3, 4}), boost::test_tools::per_element());
    }
    BOOST_TEST(how_many(play) == 1U);
    play.wait(4000ms);
    BOOST_TEST(play.with_aura(id::holy_ground).empty());
}

BOOST_DATA_TEST_CASE(a_channel_keeps_it, each_version, version)
{
    bool const classic = version == Expansion::classic;
    Crowd play{version};
    play.stand(2, 20);
    play.stand(3, 27);
    play.stand(4, 29);
    play.aim(id::blizzard, 20);
    play.turn();
    BOOST_TEST_REQUIRE(how_many(play) == 1U);
    auto const guid = grounds(play, 5).at(0).guid;
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_CHANNEL_OBJECT) == static_cast<std::uint32_t>(guid));
    BOOST_TEST(play.word(1, Field::UNIT_FIELD_CHANNEL_OBJECT, 1) == static_cast<std::uint32_t>(guid >> 32U));
    BOOST_TEST(play.channel(1) == id::blizzard);
    BOOST_TEST(play.with_aura(id::blizzard) == (classic ? Guids{2, 3} : Guids{1, 2, 3}), boost::test_tools::per_element());
    play.wait(8100ms);
    BOOST_TEST(play.health(2) == 840U); // eight times
    BOOST_TEST(play.health(3) == 840U);
    BOOST_TEST(play.health(4) == 1000U);
    if (!classic)
    {
        auto const all = play.gone(id::of_a_blizzard);
        BOOST_TEST(all.size() == 8U);
        BOOST_TEST(all.at(0).targets.to.x == home_x + 20); // where it strikes is told
    }
    else
        BOOST_TEST(ticks(play, 2).size() == 8U);
    BOOST_TEST(play.with_aura(id::blizzard).empty());
    BOOST_TEST(how_many(play) == 0U);
    BOOST_TEST(play.channel(1) == 0U);
}

BOOST_DATA_TEST_CASE(its_channel_is_cut, each_version, version)
{
    Crowd play{version};
    play.stand(2, 20);
    play.aim(id::blizzard, 20);
    play.wait(3100ms);
    auto const left = play.health(2);
    BOOST_TEST(left == 940U);
    play.move(1, home_x + 1);
    play.turn();
    BOOST_TEST(how_many(play) == 0U);
    BOOST_TEST(play.with_aura(id::blizzard).empty());
    play.wait(3000ms);
    BOOST_TEST(play.health(2) == left);
}

// A blow takes from it what it takes from its channel.
BOOST_DATA_TEST_CASE(its_channel_is_shortened, each_version, version)
{
    Crowd play{version};
    play.aim(id::blizzard, 20);
    play.wait(1000ms);
    world::strike(play.map(1), {.by = play.entity(2), .on = play.entity(1), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 1}});
    auto const less = version == Expansion::wotlk ? 2000ms : 1000ms;
    play.wait(7000ms - less);
    BOOST_TEST(how_many(play) == 0U);
    BOOST_TEST(play.channel(1) == 0U);
}

BOOST_DATA_TEST_CASE(who_laid_it_goes, each_version, version)
{
    for (bool const away : {false, true})
    {
        Crowd play{version};
        play.cast(1, id::holy_ground);
        play.turn();
        BOOST_TEST_REQUIRE(play.with_aura(id::holy_ground) == (Guids{2, 3, 4}), boost::test_tools::per_element());
        if (away)
            BOOST_REQUIRE((world::send_to(play.map(1), play.entity(1), {.map = 1, .place = {5, 6, 7, 0}}) == world::Sent::yes));
        else
            play.world->remove(1);
        play.turn();
        BOOST_TEST(play.map(2).registry().view<world::Ground>().size() == 0U);
        for (Guid const foe : {2U, 3U, 4U})
            BOOST_TEST(!world::has_aura(play.map(foe), play.entity(foe), id::holy_ground));
    }
}

// Dead, it strikes still.
BOOST_DATA_TEST_CASE(who_laid_it_dies, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::holy_ground);
    play.turn();
    world::die(play.map(1), play.entity(1));
    play.wait(1000ms);
    BOOST_TEST(how_many(play) == 1U);
    BOOST_TEST(play.health(2) == 990U);
}

// The aura of who stands in it is neither kept nor taken elsewhere: nothing would end it there.
BOOST_DATA_TEST_CASE(who_stands_in_it_goes, each_version, version)
{
    Crowd play{version};
    play.cast(1, id::holy_ground);
    play.cast(1, id::nova);
    play.turn(2);
    BOOST_TEST_REQUIRE(world::has_aura(play.map(2), play.entity(2), id::holy_ground));
    auto const kept = play.state(2);
    BOOST_TEST_REQUIRE(kept.rows.character_aura.size() == 1U);
    BOOST_TEST(kept.rows.character_aura[0].spell_id == static_cast<std::int32_t>(id::nova));
    BOOST_TEST(kept.rows.character_aura_effect.size() == 1U);
    BOOST_REQUIRE((world::send_to(play.map(2), play.entity(2), {.map = 1, .place = {5, 6, 7, 0}}) == world::Sent::yes));
    play.turn();
    BOOST_TEST(!world::has_aura(play.map(2), play.entity(2), id::holy_ground));
    BOOST_TEST(world::has_aura(play.map(2), play.entity(2), id::nova));
    play.wait(2000ms); // it goes on without it
    BOOST_TEST(play.health(3) == 960U);
}

BOOST_DATA_TEST_CASE(slower_as_long_as_one_is_in_it, each_version, version)
{
    Crowd play{version};
    auto const speed = [&] { return world::speeds_of(play.map(2), play.entity(2))[1]; };
    auto const whole = speed();
    play.aim(id::mud_there, 2);
    play.turn();
    BOOST_TEST(speed() < whole);
    play.stand(2, 20);
    play.wait(400ms);
    BOOST_TEST(speed() == whole);
    BOOST_TEST(ticks(play, 3).empty());
}

BOOST_AUTO_TEST_SUITE_END()
