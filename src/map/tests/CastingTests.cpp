// SPDX-License-Identifier: MIT
// Casting: what is asked, answered, told to those around, paid, begun again; on oneself and on another player, in the three versions.
#include "map/tests/SpellsPlay.h"

#include "map/world/Book.h"
#include "map/world/Travel.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using spells::CastResult;
namespace f = client::move_flag;

namespace cm::map::test
{

// A priest, 1, and another player beside it, 2, hurt.
struct Two : Play
{
    explicit Two(Expansion given, std::vector<std::uint32_t> const& known = {id::lesser_heal, id::fortitude, id::renew, id::sprint, id::hearthstone, id::fireball,
                                      id::evocation, id::teaches, id::gives_mana, id::curse, id::once_only, id::drains})
        : Play(given)
    {
        enter(1, priest, known);
        enter(2, warrior, {}, 10, home_x + 5);
        turn(2);
        map(2).set(entity(2), Field::UNIT_FIELD_HEALTH, 40, {});
        told.clear();
    }
    [[nodiscard]] std::uint32_t mana() { return field(1, Field::UNIT_FIELD_POWER1); }
};

inline std::string const no_field; // of names()

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(casting)

BOOST_DATA_TEST_CASE(a_heal_on_another, each_version, version)
{
    Two play{version};
    auto const mana = play.mana();
    play.cast(1, id::lesser_heal, 2, 7);
    BOOST_TEST(play.names(1) == "SMSG_SPELL_START");
    BOOST_TEST(play.names(2) == "SMSG_SPELL_START");
    auto const start = client::read_spell_start(play.heard(2, Opcode::SMSG_SPELL_START).at(0)).value();
    BOOST_TEST(start.head.caster == 1U);
    BOOST_TEST(start.head.source == 1U);
    BOOST_TEST(start.head.spell == id::lesser_heal);
    BOOST_TEST(int{start.head.count} == (version == Expansion::classic ? 0 : 7));
    BOOST_TEST(start.cast_ms == 1500U);
    BOOST_TEST(start.targets.object == 2U);
    BOOST_TEST(play.mana() == mana); // paid at its end
    play.wait(1400ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) < 90U);
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELLHEALLOG).empty()); // on another, at the next turn
    play.turn();
    // 1.12.1's answer comes at its end, before anything else; since 2.4.3 there is none.
    BOOST_TEST(play.names(1) == (version == Expansion::classic ? "SMSG_SPELL_START SMSG_CAST_RESULT SMSG_SPELL_GO SMSG_SPELLHEALLOG"
                                                               : "SMSG_SPELL_START SMSG_SPELL_GO SMSG_SPELLHEALLOG"));
    BOOST_TEST(play.names(2) == "SMSG_SPELL_START SMSG_SPELL_GO SMSG_SPELLHEALLOG");
    auto const go = client::read_spell_go(play.heard(2, Opcode::SMSG_SPELL_GO).at(0)).value();
    BOOST_TEST(go.hits == std::vector<std::uint64_t>{2}, boost::test_tools::per_element());
    BOOST_TEST(int{go.head.count} == (version == Expansion::wotlk ? 7 : 0));
    BOOST_TEST(go.power_left.has_value() == (version == Expansion::wotlk));
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_HEALTH) >= 90U);
    BOOST_TEST(play.mana() == mana - 30);
    if (version == Expansion::wotlk)
        BOOST_TEST(go.power_left.value() == mana - 30);
    BOOST_TEST(play.heard(1, Opcode::SMSG_POWER_UPDATE).empty()); // the end of the cast says it
}

// As the official servers: what it did first, then its beginning and its end.
BOOST_DATA_TEST_CASE(the_order_of_what_is_told_of_one_at_once, each_version, version)
{
    Two play{version};
    play.cast(1, id::fortitude, 2);
    play.turn();
    BOOST_TEST(play.names(1) == (version == Expansion::classic ? "SMSG_SPELL_START SMSG_CAST_RESULT SMSG_SPELL_GO"
                                 : version == Expansion::tbc   ? "SMSG_SPELL_START SMSG_SPELL_GO SMSG_SET_EXTRA_AURA_INFO"
                                                               : "SMSG_SPELL_START SMSG_SPELL_GO SMSG_AURA_UPDATE"));
    BOOST_TEST(play.names(2) == (version == Expansion::wotlk ? "SMSG_SPELL_START SMSG_SPELL_GO SMSG_AURA_UPDATE"
                                                             : "SMSG_SPELL_START SMSG_SPELL_GO SMSG_UPDATE_AURA_DURATION"));
    auto const start = client::read_spell_start(play.heard(1, Opcode::SMSG_SPELL_START).at(0)).value();
    auto const go = client::read_spell_go(play.heard(1, Opcode::SMSG_SPELL_GO).at(0)).value();
    BOOST_TEST(start.head.flags == (version == Expansion::wotlk ? 0x40002U : 0x2U));
    BOOST_TEST(go.head.flags == (version == Expansion::wotlk ? 0x40900U : 0x100U));
    play.told.clear();
    play.wait(1500ms);
    play.cast(1, id::evocation);
    auto const told = play.names(1);
    BOOST_TEST(told.starts_with("MSG_CHANNEL_START"));
    BOOST_TEST(told.ends_with("SMSG_SPELL_GO"));
}

BOOST_DATA_TEST_CASE(every_request_has_one_answer, each_version, version)
{
    Two play{version};
    auto const refused = [&](std::uint32_t what, Guid on = 0) {
        play.told.clear();
        play.cast(1, what, on, 9);
        BOOST_TEST(play.names(1) == "SMSG_CAST_RESULT");
        BOOST_TEST(play.names(2) == no_field);
        if (version == Expansion::wotlk)
            BOOST_TEST(int{play.heard(1, Opcode::SMSG_CAST_RESULT).at(0).at(0)} == 9);
        return play.refused(1);
    };
    BOOST_TEST(refused(4242) == play.number(CastResult::not_known));
    BOOST_TEST(refused(id::fortitude_2) == play.number(CastResult::not_known));
    BOOST_TEST(refused(id::lesser_heal) == play.number(CastResult::bad_implicit_targets));
    BOOST_TEST(refused(id::lesser_heal, 77) == play.number(CastResult::bad_targets));
    play.cast(1, id::lesser_heal, 2);
    BOOST_TEST(refused(id::fortitude, 2) == play.number(CastResult::spell_in_progress));
    play.wait(1600ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U); // the first went on

    // Too far; nothing left to pay with; sitting; dead.
    play.move(2, home_x + 60);
    play.turn(3);
    BOOST_TEST(refused(id::lesser_heal, 2) == play.number(CastResult::out_of_range));
    play.move(2, home_x + 5, 0, Opcode::MSG_MOVE_STOP);
    play.turn();
    auto const mana = play.mana();
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 29, {});
    BOOST_TEST(refused(id::lesser_heal, 2) == play.number(CastResult::no_power));
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, mana, {});
    play.say(1, Opcode::CMSG_STANDSTATECHANGE, {1, 0, 0, 0});
    BOOST_TEST(refused(id::lesser_heal, 2) == play.number(CastResult::not_standing));
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_HEALTH, 0, {});
    BOOST_TEST(refused(id::lesser_heal, 2) == play.number(CastResult::caster_dead));
}

BOOST_DATA_TEST_CASE(nothing_is_done_by_halves, each_version, version)
{
    std::string log;
    Two play{version};
    play.log.add_function({.call = [&](cm::log::Level, std::string_view line) { log += line; }});
    for (int i = 0; i < 3; ++i)
    {
        play.cast(1, id::drains, 2);
        BOOST_TEST(play.refused(1) == play.number(CastResult::spell_unavailable));
    }
    play.cast(1, id::once_only);
    BOOST_TEST(play.refused(1) == play.number(CastResult::spell_unavailable));
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_START).empty());
    // One that should cast something and names nothing: what else it does is done, and nothing comes of that. Alone, or with an amount, a script does it.
    for (auto const spell : {id::names_none_alone, id::names_none_but_holds})
    {
        world::learn(play.map(1), play.entity(1), spell);
        play.cast(1, spell);
        BOOST_TEST(play.refused(1) == play.number(CastResult::spell_unavailable), spell);
    }
    world::learn(play.map(1), play.entity(1), id::names_none);
    play.told.clear();
    play.cast(1, id::names_none);
    BOOST_TEST(play.refused(1) == -1);
    BOOST_TEST_REQUIRE(world::has_aura(play.map(1), play.entity(1), id::names_none));
    BOOST_TEST(play.map(1).registry().get<world::Auras>(play.entity(1)).all.back().periods == (std::array<std::uint32_t, 3>{}), boost::test_tools::per_element());
    BOOST_TEST(int{play.map(1).registry().get<world::Auras>(play.entity(1)).all.back().laid} == 3);
    play.log.flush(); // the last line is written: another thread does it
    auto const drains = log.find("60020 (Drains) is refused: nothing does its effect 9");
    BOOST_TEST(drains != std::string::npos);
    BOOST_TEST(log.find("60020 (Drains)", drains + 5) == std::string::npos); // said once
    BOOST_TEST(log.contains("60009 (Presence) is refused: nothing counts its charges"));
}

BOOST_DATA_TEST_CASE(a_step_stops_it, each_version, version)
{
    Two play{version};
    auto const mana = play.mana();
    play.cast(1, id::lesser_heal, 2);
    play.turn(3);
    play.told.clear();
    play.move(1, home_x + 0.5F);
    play.turn();
    BOOST_TEST(play.names(1) == "SMSG_SPELL_FAILURE SMSG_CAST_RESULT SMSG_SPELL_FAILED_OTHER");
    BOOST_TEST(play.names(2) == "MSG_MOVE_HEARTBEAT SMSG_SPELL_FAILURE SMSG_SPELL_FAILED_OTHER");
    BOOST_TEST(play.refused(1) == play.number(CastResult::interrupted));
    play.move(1, home_x + 0.5F, 0, Opcode::MSG_MOVE_STOP);
    play.wait(2000ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
    BOOST_TEST(play.mana() == mana);
    // Nor does it begin while it walks.
    play.move(1, home_x + 1, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.cast(1, id::lesser_heal, 2);
    BOOST_TEST(play.refused(1) == play.number(CastResult::moving));
    // What takes no time does.
    play.cast(1, id::fortitude, 2);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(its_player_gives_it_up_and_begins_another_at_once, each_version, version)
{
    Two play{version};
    play.cast(1, id::lesser_heal, 2);
    play.turn(2);
    auto const cancel = [&](std::uint32_t what) { play.say(1, Opcode::CMSG_CANCEL_CAST, client::write_cancel_cast({.spell = what, .count = 1})); };
    cancel(id::fortitude); // not the one it casts: nothing
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_FAILURE).empty());
    cancel(id::lesser_heal);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_FAILURE).size() == 1U);
    BOOST_TEST(play.refused(1) == play.number(CastResult::interrupted));
    cancel(id::lesser_heal); // no more: nothing to answer
    BOOST_TEST(play.heard(1, Opcode::SMSG_CAST_RESULT).size() == 1U);
    play.cast(1, id::lesser_heal, 2); // the global cooldown was given back
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_START).size() == 2U);
    play.wait(1500ms); // and the first one's end is not the second's
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(it_waits_before_it_casts_again, each_version, version)
{
    Two play{version};
    play.cast(1, id::fortitude, 2);
    play.cast(1, id::renew, 2);
    BOOST_TEST(play.refused(1) == play.number(CastResult::not_ready)); // the global one
    play.cast(1, id::sprint); // which does not hold this one back
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 2U);
    play.wait(1500ms);
    play.cast(1, id::renew, 2);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 3U);
    play.wait(200s);
    play.told.clear();
    play.cast(1, id::sprint);
    BOOST_TEST(play.refused(1) == play.number(CastResult::not_ready));

    // Kept while it is away, and told with its book.
    auto const kept = play.state(1);
    BOOST_TEST_REQUIRE(kept.rows.character_spell_cooldown.size() == 1U);
    BOOST_TEST(kept.rows.character_spell_cooldown[0].remaining_ms == 98'500);
    play.told.clear();
    play.enter(kept);
    auto const book = play.heard(1, Opcode::SMSG_INITIAL_SPELLS).at(0);
    std::size_t const one = version == Expansion::wotlk ? 16 : 14;
    BOOST_TEST(int{book.at(book.size() - one - 2)} == 1);
    play.cast(1, id::sprint);
    BOOST_TEST(play.refused(1) == play.number(CastResult::not_ready));
    play.wait(99s);
    play.told.clear();
    play.cast(1, id::sprint);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
}

// Its target leaves, or goes too far, while it casts.
BOOST_DATA_TEST_CASE(it_is_checked_again_at_its_end, each_version, version)
{
    Two play{version};
    auto const mana = play.mana();
    play.cast(1, id::lesser_heal, 2);
    play.move(2, home_x + 50);
    play.wait(1500ms);
    BOOST_TEST(play.refused(1) == play.number(CastResult::out_of_range));
    play.move(2, home_x + 5, 0, Opcode::MSG_MOVE_STOP);
    play.turn(20);
    play.cast(1, id::lesser_heal, 2);
    play.turn();
    play.world->remove(2);
    play.told.clear();
    play.wait(1500ms);
    BOOST_TEST(play.refused(1) == play.number(CastResult::bad_targets));
    BOOST_TEST(play.mana() == mana);
}

BOOST_DATA_TEST_CASE(who_comes_near_sees_it_cast, each_version, version)
{
    Two play{version};
    play.enter(3, priest, {}, 10, home_x + 300);
    play.turn();
    play.told.clear(); // the light around itself
    play.cast(1, id::lesser_heal, 2);
    play.move(3, home_x + 20, 0, Opcode::MSG_MOVE_STOP);
    play.turn(5);
    if (version == Expansion::wotlk)
    {
        auto const bar = play.heard(3, Opcode::SMSG_RESUME_CAST_BAR);
        BOOST_TEST_REQUIRE(bar.size() == 1U);
        BOOST_TEST((bar[0] == Bytes{1, 1, 1, 2, 0x02, 0x08, 0, 0, 0x78, 0x05, 0, 0, 0xDC, 0x05, 0, 0})); // 1,400 ms of 1,500
    }
    else
    {
        auto const start = play.heard(3, Opcode::SMSG_SPELL_START);
        BOOST_TEST_REQUIRE(start.size() == 1U);
        BOOST_TEST(client::read_spell_start(start[0]).value().cast_ms == 1400U);
    }
    // Told of the caster first.
    auto const first = std::ranges::find_if(play.told, [](Told const& one) { return one.session == 103 && one.opcode != Opcode::SMSG_TIME_SYNC_REQ; });
    play.wait(1500ms);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST((first != play.told.end()));
}

BOOST_DATA_TEST_CASE(a_blow_puts_it_back, each_version, version)
{
    Two play{version};
    play.cast(1, id::lesser_heal, 2);
    play.wait(1000ms);
    auto const hit = [&] {
        world::push_back(play.map(1), play.entity(1));
        auto const all = play.heard(1, Opcode::SMSG_SPELL_DELAYED);
        auto const& body = all.back();
        return body.at(body.size() - 4) | body.at(body.size() - 3) << 8;
    };
    BOOST_TEST(hit() == (version == Expansion::wotlk ? 500 : 1000));
    BOOST_TEST(hit() == (version == Expansion::wotlk ? 500 : 0)); // never longer than it was at first
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_DELAYED).size() == 2U);
    play.wait(1400ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
    play.turn();
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    world::push_back(play.map(1), play.entity(1)); // it casts nothing any more
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_DELAYED).size() == 2U);
}

BOOST_DATA_TEST_CASE(a_channel, each_version, version)
{
    Two play{version};
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 0, {});
    play.cast(1, id::evocation);
    BOOST_TEST(play.heard(1, Opcode::MSG_CHANNEL_START).size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::MSG_CHANNEL_START).size() == (version == Expansion::classic ? 0U : 1U)); // which names nobody
    BOOST_TEST(play.channel(1) == id::evocation);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_CHANNEL_OBJECT) == 1U);
    play.wait(4000ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 2U);
    BOOST_TEST(play.mana() >= 200U);
    play.move(1, home_x + 1);
    play.turn();
    BOOST_TEST(play.heard(1, Opcode::MSG_CHANNEL_UPDATE).size() == 1U);
    BOOST_TEST(play.channel(1) == 0U);
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::evocation)); // it goes with it
    play.wait(5000ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_PERIODICAURALOG).size() == 2U);
    // To its end, this time.
    play.move(1, home_x + 1, 0, Opcode::MSG_MOVE_STOP);
    play.told.clear();
    play.cast(1, id::evocation);
    play.wait(8000ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_PERIODICAURALOG).size() == 4U);
    BOOST_TEST(play.heard(1, Opcode::MSG_CHANNEL_UPDATE).size() == 1U);
    // Given up.
    play.cast(1, id::evocation);
    play.cancel(1, Opcode::CMSG_CANCEL_CHANNELLING, id::evocation);
    BOOST_TEST(!world::is_casting(play.map(1), play.entity(1)));
}

BOOST_DATA_TEST_CASE(home, each_version, version)
{
    Two play{version};
    play.cast(1, id::hearthstone);
    BOOST_TEST(client::read_spell_start(play.heard(1, Opcode::SMSG_SPELL_START).at(0)).value().cast_ms == 10'000U);
    play.wait(10'000ms);
    BOOST_TEST(play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK).size() == 1U);
    BOOST_TEST(play.state(1).place.pos_x == -8900);
    play.wait(2000ms);
    play.cast(1, id::hearthstone);
    BOOST_TEST(play.refused(1) == play.number(CastResult::not_ready)); // an hour

    // On another map: a loading screen, and it goes on where it was.
    auto who = Play::character(4, priest, {id::hearthstone});
    who.place.map_id = 1;
    play.enter(who);
    play.cast(4, id::hearthstone);
    play.wait(10'100ms);
    BOOST_TEST(play.heard(4, Opcode::SMSG_NEW_WORLD).size() == 1U);
    play.told.clear();
    play.say(4, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.map(4).key().map == 0U);
    BOOST_TEST(play.heard(4, Opcode::SMSG_INITIAL_SPELLS).size() == 1U);
    play.cast(4, id::hearthstone);
    BOOST_TEST(play.refused(4) == play.number(CastResult::not_ready));
}

// Leaving a map in the middle of a cast.
BOOST_DATA_TEST_CASE(it_does_not_go_from_map_to_map, each_version, version)
{
    Two play{version};
    play.cast(1, id::lesser_heal, 2);
    play.type(1, ".go 1 2 3 1");
    play.turn();
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_FAILED_OTHER).size() == 1U);
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.told.clear();
    play.wait(3000ms);
    auto const casts = play.heard(1, Opcode::SMSG_SPELL_GO);
    BOOST_TEST_REQUIRE(casts.size() == 1U);
    BOOST_TEST(client::read_spell_go(casts[0]).value().head.spell == 836U); // the light around who arrives
    BOOST_TEST(!world::is_casting(play.map(1), play.entity(1)));
}

BOOST_DATA_TEST_CASE(other_effects, each_version, version)
{
    Two play{version};
    play.cast(1, id::teaches, 2);
    play.turn();
    BOOST_TEST(world::knows(play.map(2), play.entity(2), id::renew));
    BOOST_TEST(play.heard(2, Opcode::SMSG_LEARNED_SPELL).size() == 1U);
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_POWER1, 10, {});
    play.cast(1, id::gives_mana);
    BOOST_TEST(play.mana() == 35U);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELLENERGIZELOG).size() == 1U);
}

BOOST_DATA_TEST_CASE(a_talent_makes_it_quicker, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::lesser_heal, id::quick_heals});
    // Its client is told what to count with: the bit 10 of its family, the operation 10, half a second less.
    BOOST_TEST((play.heard(1, Opcode::SMSG_SET_FLAT_SPELL_MODIFIER) == std::vector<Bytes>{{10, 10, 0x0C, 0xFE, 0xFF, 0xFF}}));
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(client::read_spell_start(play.heard(1, Opcode::SMSG_SPELL_START).at(0)).value().cast_ms == 1000U);
    play.type(1, ".unlearn 14908");
    BOOST_TEST((play.heard(1, Opcode::SMSG_SET_FLAT_SPELL_MODIFIER).back() == Bytes{10, 10, 0, 0, 0, 0}));
}

BOOST_DATA_TEST_CASE(bytes_of_anyone_break_nothing, each_version, version)
{
    Two play{version};
    std::mt19937 dice{20261230};
    for (int i = 0; i < 20'000; ++i)
    {
        constexpr std::array opcodes{Opcode::CMSG_CAST_SPELL, Opcode::CMSG_CANCEL_CAST, Opcode::CMSG_CANCEL_AURA, Opcode::CMSG_CANCEL_CHANNELLING,
            Opcode::CMSG_SET_ACTION_BUTTON, Opcode::CMSG_FORCE_RUN_SPEED_CHANGE_ACK};
        Bytes body(dice() % 40);
        for (auto& byte : body)
            byte = static_cast<std::uint8_t>(dice() % 4 == 0 ? dice() : dice() % 3);
        play.say(1 + dice() % 2, opcodes.at(dice() % opcodes.size()), body);
        if (i % 50 == 0)
        {
            play.cast(1, std::array{id::lesser_heal, id::renew, id::sprint, id::evocation, id::curse}.at(dice() % 5), 1 + dice() % 2);
            play.turn();
            play.told.clear();
        }
    }
    BOOST_TEST(play.state(1).rows.character_sheet.has_value());
}

BOOST_AUTO_TEST_SUITE_END()
