// SPDX-License-Identifier: MIT
// What repeats itself with the ranged weapon: a hunter's shot, a wand's. On small tables; and those of the clients, with CM_REAL_CLIENT_DATA.
#include "map/tests/SwordPlay.h"

#include "extract/manifest/Manifest.h"
#include "gamedata/ItemCards.h"
#include "map/world/Aboard.h"
#include "map/world/Charges.h"
#include "map/world/Recoveries.h"
#include "map/world/Shots.h"
#include "map/world/Transports.h"
#include "rules/Game.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::int32_t bow = 106;
constexpr std::int32_t fire_wand = 109;
constexpr std::uint32_t steps = client::move_flag::forward;

// 1 shoots, twenty yards from 2, that it fights; 3 looks on.
class Shooting : public Swordplay
{
public:
    explicit Shooting(Expansion given, bool wand = false, std::int32_t arrows = 50)
        : Swordplay(given, {{ranged_slot, wand ? fire_wand : bow}, {in_the_bag, arrow}}), spell(wand ? id::wand : id::shoots)
    {
        auto& rows = here().registry().get<Character>(entity(1)).rows.item;
        BOOST_REQUIRE(rows.size() == 2U);
        give(arrows);
        face(1, home_x, 0);
        face(2, home_x + 20, half_turn);
        turn(3);
        told.clear();
    }
    void give(std::int32_t count)
    {
        world::Deal deal;
        deal.gains.push_back(*world::fresh(here(), static_cast<std::uint32_t>(arrow), static_cast<std::uint32_t>(count)));
        BOOST_REQUIRE(world::settle(here(), entity(1), deal).has_value());
    }
    [[nodiscard]] std::int32_t arrows()
    {
        std::int32_t out = 0;
        for (auto const& row : here().registry().get<Character>(entity(1)).rows.item)
            out += row.entry == arrow ? row.stack_count : 0;
        return out;
    }
    void ask(std::uint8_t count = 7) { cast(1, spell, 2, count); }
    void end() { say(1, Opcode::CMSG_CANCEL_AUTO_REPEAT_SPELL); }
    [[nodiscard]] bool shoots() { return world::shooting_of(here(), entity(1)) != nullptr; }
    [[nodiscard]] std::uint32_t aims_ms() const { return version == Expansion::wotlk && spell == id::shoots ? 0 : 500; }

    // What `who` is told of shots from now on, by tenths of a second from now: S begins, G goes, F is cut, O the same for all, Rn refused for that, X is over.
    [[nodiscard]] std::string tale(Guid who, std::chrono::milliseconds time)
    {
        std::string out;
        for (int at = 0; at <= time / 100ms; ++at)
        {
            if (at != 0)
                turn();
            for (auto const& one : told)
            {
                if (one.session != 100 + who)
                    continue;
                std::string word;
                switch (one.opcode)
                {
                case Opcode::SMSG_SPELL_START: word = client::read_spell_start(one.body).value().head.spell == spell ? "S" : "s"; break;
                case Opcode::SMSG_SPELL_GO: word = client::read_spell_go(one.body).value().head.spell == spell ? "G" : "g"; break;
                case Opcode::SMSG_SPELL_FAILURE: word = "F"; break;
                case Opcode::SMSG_SPELL_FAILED_OTHER: word = "O"; break;
                case Opcode::SMSG_CANCEL_AUTO_REPEAT: word = "X"; break;
                case Opcode::SMSG_CAST_RESULT:
                    if (version != Expansion::classic || one.body.at(4) != 0)
                        word = "R:" + name(one.body.at(version == Expansion::classic ? 5 : version == Expansion::tbc ? 4 : 5));
                    break;
                default: break;
                }
                if (!word.empty())
                    out += (out.empty() ? "" : " ") + std::to_string(at) + word;
            }
            told.clear();
        }
        return out;
    }
    [[nodiscard]] std::string name(int code) const
    {
        for (auto const& one : spells::detail::cast_results)
            if (one.numbers.at(static_cast<std::size_t>(version)) == code)
                return std::string{one.name};
        return "?";
    }

    std::uint32_t spell;
};

} // namespace

BOOST_AUTO_TEST_SUITE(shots)

BOOST_DATA_TEST_CASE(at_the_speed_of_the_bow, each_version, version)
{
    Shooting play{version};
    bool const wotlk = version == Expansion::wotlk;
    play.ask();
    BOOST_TEST(play.tale(1, 6s) == (wotlk ? "0S 0G 25S 25G 50S 50G" : "0S 5G 25S 30G 50S 55G"));
    BOOST_TEST(play.arrows() == 49); // it had two more
    // Stopped, only the time of the weapon goes on.
    play.end();
    BOOST_TEST(!play.shoots());
    BOOST_TEST(play.tale(1, 500ms) == (wotlk ? "0X" : ""));
    play.told.clear();
    play.ask();
    BOOST_TEST(play.tale(1, 1500ms) == (wotlk ? "0R:dont_report 5R:dont_report 10S 10G" : "0R:dont_report 5R:dont_report 10S 15G"));
}

BOOST_DATA_TEST_CASE(what_its_packets_say, each_version, version)
{
    Shooting play{version};
    play.ask(7);
    play.wait(3200ms);
    auto const starts = play.heard(1, Opcode::SMSG_SPELL_START);
    auto const goes = play.heard(3, Opcode::SMSG_SPELL_GO);
    BOOST_TEST_REQUIRE(starts.size() == 2U);
    BOOST_TEST_REQUIRE(goes.size() == 2U);
    bool const wotlk = version == Expansion::wotlk;
    for (std::size_t i = 0; i < 2; ++i)
    {
        auto const start = client::read_spell_start(starts[i]).value();
        auto const go = client::read_spell_go(goes[i]).value();
        // Only the first of 3.3.5a names its request, and says that no global cooldown began.
        std::uint32_t const more = wotlk && i == 0 ? 0x40000U : 0U;
        BOOST_TEST(start.head.count == (wotlk && i == 0 ? 7 : 0));
        BOOST_TEST(start.head.flags == (0x22U | more));
        BOOST_TEST(start.cast_ms == play.aims_ms());
        BOOST_TEST(go.head.flags == (0x120U | more));
        BOOST_TEST(go.hits.size() == 1U);
        BOOST_TEST_REQUIRE(go.ammunition.has_value());
        BOOST_TEST(go.ammunition->display == 5996U);
    }
    auto const damage = play.heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
    BOOST_TEST_REQUIRE(damage.size() == (wotlk ? 2U : 1U)); // that of the second flies still
    BOOST_TEST(client::read_spell_damage(damage[0]).value().spell == id::shoots);
    // Another cast of it counts for nothing in what the spell itself has to wait.
    BOOST_TEST(world::cooldowns_of(play.here(), play.entity(1)).left(*world::spell_of(play.here(), id::shoots), 0, 0, 0) == 0);
}

BOOST_DATA_TEST_CASE(a_step, each_version, version)
{
    Shooting play{version};
    bool const wotlk = version == Expansion::wotlk;
    play.ask();
    play.wait(2300ms);
    play.told.clear();
    // While it walks, it is tried twice a second, and nothing is said but to it.
    play.face(1, home_x, 0, steps);
    BOOST_TEST(play.tale(1, 1200ms) == "2R:dont_report 7R:dont_report 12R:dont_report");
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_FAILED_OTHER).empty());
    play.face(1, home_x, 0);
    BOOST_TEST(play.tale(1, 1s) == (wotlk ? "5S 5G" : "5S 10G"));
    if (wotlk)
        return;
    // While it aims.
    play.told.clear();
    play.wait(1700ms);
    play.told.clear();
    BOOST_TEST(play.tale(1, 300ms) == "3S");
    play.turn();
    play.face(1, home_x + 0.5F, 0);
    BOOST_TEST(play.tale(1, 1s) == "1F 1R:interrupted 1O 4S 9G");
    BOOST_TEST(play.shoots());
}

BOOST_DATA_TEST_CASE(another_spell, each_version, version)
{
    Shooting play{version};
    bool const wotlk = version == Expansion::wotlk;
    play.ask();
    play.wait(700ms);
    play.told.clear();
    // One that is cast between two shots changes nothing.
    play.cast(1, id::shock, 2);
    BOOST_TEST(play.tale(1, 2300ms) == (wotlk ? "0s 0g 18S 18G" : "0s 0g 18S 23G"));
    // One that takes its time: the shot waits, half a second each time.
    play.wait(1500ms);
    play.told.clear();
    play.cast(1, id::fireball, 2);
    BOOST_TEST(play.tale(1, 2s) == (wotlk ? "0s 5R:dont_report 10R:dont_report 15g 15S 15G" : "0s 5R:dont_report 10R:dont_report 15g 15S 20G"));
    if (wotlk)
        return;
    // One in the time it aims cuts it, before it is told; it is tried again, half a second after it began.
    play.wait(2s);
    play.told.clear();
    play.turn();
    play.told.clear();
    BOOST_TEST_REQUIRE(world::is_aiming(play.here(), play.entity(1)));
    play.cast(1, id::shock, 2);
    BOOST_TEST(play.tale(1, 1s) == "0F 0R:dont_report 0O 0s 0g 4S 9G");
    BOOST_TEST(play.shoots());
}

BOOST_DATA_TEST_CASE(why_it_ends, each_version, version)
{
    using namespace std::string_literals;
    for (auto const& [x, why] : {std::pair{home_x + 60, "out_of_range"s}, std::pair{home_x + 2, "too_close"s}})
    {
        Shooting play{version};
        play.ask();
        play.wait(1s);
        play.face(2, x, half_turn);
        play.told.clear();
        BOOST_TEST(play.tale(1, 3s) == "15R:" + why + " 15X");
        BOOST_TEST(!play.shoots());
        // Asked again.
        play.ask();
        BOOST_TEST(play.tale(1, 1s) == "0R:" + why + " 0X");
    }
    // Turned away: said once, then tried until it looks.
    Shooting play{version};
    play.ask();
    play.wait(1s);
    play.face(1, home_x, half_turn);
    play.told.clear();
    BOOST_TEST(play.tale(1, 2600ms) == "15R:unit_not_infront 20R:dont_report 25R:dont_report");
    play.face(1, home_x, 0);
    BOOST_TEST(play.tale(1, 400ms).starts_with("4S"));
    // The other one dies.
    play.type(2, ".die");
    play.wait(3s);
    BOOST_TEST(!play.shoots());
    BOOST_TEST(play.heard(1, Opcode::SMSG_CANCEL_AUTO_REPEAT).size() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_CANCEL_AUTO_REPEAT).size() == (version == Expansion::wotlk ? 1U : 0U));
}

BOOST_DATA_TEST_CASE(nothing_left_to_shoot, each_version, version)
{
    Shooting play{version, false, 1};
    play.ask();
    play.wait(7s);
    BOOST_TEST(play.arrows() == 0);
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).size() == 3U);
    BOOST_TEST(play.shoots());
    play.told.clear();
    auto const last = play.tale(1, 2s);
    BOOST_TEST(last.contains("R:no_ammo"), last);
    BOOST_TEST(last.ends_with("X"), last);
    BOOST_TEST(!play.shoots());
}

// Two aboard the same ship: to be carried is no step.
BOOST_DATA_TEST_CASE(a_wand_aboard_a_ship, each_version, version)
{
    Shooting play{version, true};
    std::vector<movement::ShipNode> nodes;
    for (float const x : {-30.0F, -10.0F, 100.0F, 200.0F, 300.0F})
        nodes.push_back({.map = 0, .at = {home_x + x, home_y, home_z - 5}});
    play.shared_tables->set_transports(version, gamedata::Transports{{{90, std::move(nodes)}}});
    auto game = std::make_shared<rules::Game>(rules::original_game(version));
    game->ships = {{900, {.path = 90, .speed = 2, .acceleration = 1, .display = 3015, .rocks = 0, .name = "Ship"}}};
    play.world->set_game(std::move(game));
    play.turn(12);
    auto const& ship = *world::fleet_of(world::shared_of(*play.world)).ships.at(0);
    while (ship.path.period_ms() - (world::MapCopy::ms_at(play.now) % ship.path.period_ms()) < 10'000) // not where its way begins again
        play.turn();
    for (Guid const who : {1U, 2U})
    {
        world::Place const on{.x = who == 1 ? 0.0F : 20.0F, .y = 0, .z = 5, .orientation = who == 1 ? 0.0F : half_turn};
        client::MovementInfo info;
        info.flags = client::move_flag::on_transport;
        info.time = world::MapCopy::ms_at(play.now);
        info.transport = {.guid = ship.guid, .x = on.x, .y = on.y, .z = on.z, .orientation = on.orientation, .time = 0};
        play.say(who, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, who));
        BOOST_REQUIRE(world::is_aboard(play.map(who), play.entity(who)));
    }
    play.turn();
    play.told.clear();
    auto const from = play.map(1).place(play.entity(1)).x;
    play.ask();
    BOOST_TEST(play.tale(1, 2s) == "0S 5G 15S 20G");
    BOOST_TEST(play.map(1).place(play.entity(1)).x > from + 2);
}

BOOST_DATA_TEST_CASE(a_wand, each_version, version)
{
    Shooting play{version, true};
    play.ask();
    BOOST_TEST(play.tale(1, 2s) == "0S 5G 15S 20G");
    play.wait(1s);
    auto const damage = play.heard(1, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
    BOOST_TEST_REQUIRE(!damage.empty());
    auto const one = client::read_spell_damage(damage[0]).value();
    BOOST_TEST(int{one.schools} == 4); // fire
    BOOST_TEST(one.damage == 60U);
    BOOST_TEST(play.arrows() == 52);
    // Its player gives it up while it aims: that one goes, and is the last.
    play.end();
    play.wait(1s);
    play.ask();
    play.wait(2200ms);
    BOOST_TEST_REQUIRE(world::is_aiming(play.here(), play.entity(1)));
    play.end();
    play.told.clear();
    BOOST_TEST(play.tale(3, 3s).ends_with("G"));
    BOOST_TEST(!play.shoots());
    // But if it gives up the cast too.
    play.ask();
    play.turn();
    play.told.clear();
    play.end();
    play.say(1, Opcode::CMSG_CANCEL_CAST, client::write_cancel_cast({.spell = id::wand}));
    BOOST_TEST(play.tale(3, 3s) == (version == Expansion::wotlk ? "0X 0F 0O" : "0F 0O"));
    // A step ends it.
    play.ask();
    play.turn();
    play.told.clear();
    play.face(1, home_x + 0.5F, 0, steps);
    BOOST_TEST(play.tale(1, 2s) == "1F 1R:interrupted 1O 1X");
    BOOST_TEST(!play.shoots());
    play.ask();
    BOOST_TEST(play.tale(1, 1s) == "0R:moving 0X");
    play.face(1, home_x + 0.5F, 0);
    // So does another spell.
    play.ask();
    play.wait(700ms);
    play.told.clear();
    play.cast(1, id::shock, 2);
    BOOST_TEST(play.tale(1, 2s) == "0X 0s 0g");
    BOOST_TEST(!play.shoots());
    // A blow puts it back.
    play.ask();
    play.turn(2);
    play.told.clear();
    BOOST_TEST_REQUIRE(world::is_aiming(play.here(), play.entity(1)));
    static_cast<void>(world::strike(play.here(), {.by = play.entity(2), .on = play.entity(1), .hit = {.kind = world::Hit::Kind::magic, .spell = id::fireball, .schools = 4, .damage = 5}}));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_DELAYED).size() == 1U);
    BOOST_TEST(play.tale(3, 600ms).ends_with("5G"));
}

namespace
{

constexpr std::uint8_t hunter = 3;
constexpr std::uint8_t mage = 8;
constexpr std::uint32_t auto_shot = 75;
constexpr std::uint32_t shoot = 5019;
constexpr std::uint32_t rapid_fire = 3045;    // 40 % faster
constexpr std::uint32_t rapid_killing = 35098; // the next shot of some does more; since 2.4.3

} // namespace

BOOST_DATA_TEST_CASE(the_spells_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    for (bool const wand : {false, true})
    {
        Play play{version};
        auto const tables = std::const_pointer_cast<Tables>(Tables::read(paths::from_utf8(where)));
        BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
        tables->set_item_cards(version, gamedata::ItemCards::parse(weapons).value());
        play.shared_tables = tables;
        play.open();
        auto who = Play::character(1, wand ? mage : hunter, {id::duel, wand ? shoot : auto_shot, rapid_fire}, 60);
        who.rows.character_sheet->outfit_given = true;
        for (auto const skill : {45, 228})
            who.rows.character_skill.push_back({.skill_id = static_cast<decltype(link::msg::gen::CharacterSkillRow::skill_id)>(skill), .skill_value = 300, .skill_max = 300});
        for (auto const& [slot, entry, count] : {std::tuple{ranged_slot, wand ? fire_wand : bow, 1}, std::tuple{in_the_bag, arrow, 200}})
        {
            link::msg::gen::ItemRow row;
            row.item_id = 1000 + slot;
            row.slot = slot;
            row.entry = entry;
            row.stack_count = count;
            row.durability = 20;
            who.rows.item.push_back(row);
        }
        who.rows.character_sheet->ammo_entry = arrow;
        play.enter(std::move(who));
        play.enter(2, priest, {}, 60, home_x + 9);
        play.enter(3, priest, {}, 60, home_x + 10);
        play.turn();
        play.say(2, Opcode::CMSG_COMPLETE_CINEMATIC);
        play.turn();
        play.cast(1, id::duel, 2);
        play.turn();
        auto const flag_guid = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
        play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag_guid));
        play.wait(3100ms);
        play.move(2, home_x + 20, 0, Opcode::MSG_MOVE_STOP);
        play.turn(3);
        play.map(2).set(play.entity(2), Field::UNIT_FIELD_HEALTH, 2000, {});
        play.told.clear();
        play.cast(1, wand ? shoot : auto_shot, 2);
        BOOST_TEST(play.refused(1) == -1);
        play.wait(5100ms);
        auto const starts = play.heard(3, Opcode::SMSG_SPELL_START);
        BOOST_TEST_REQUIRE(starts.size() == (wand ? 4U : 3U)); // every 1.5 s, every 2.5 s
        BOOST_TEST(client::read_spell_start(starts[1]).value().cast_ms == (!wand && version == Expansion::wotlk ? 0U : 500U));
        auto const damage = play.heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
        BOOST_TEST_REQUIRE(damage.size() >= 2U);
        auto const one = client::read_spell_damage(damage[0]).value();
        BOOST_TEST(one.spell == (wand ? shoot : auto_shot));
        BOOST_TEST(one.damage > 0U);
        if (wand)
        {
            BOOST_TEST(int{one.schools} == 4);
            continue;
        }
        auto& m = play.map(1);
        // The time it has begun already goes faster too.
        world::cast_by_itself(m, play.entity(1), rapid_fire);
        play.told.clear();
        play.wait(4s);
        std::vector<std::uint32_t> at;
        for (auto const& body : play.heard(3, Opcode::SMSG_SPELL_GO))
            if (auto const go = client::read_spell_go(body).value(); go.head.spell == auto_shot)
                at.push_back(go.server_ms);
        BOOST_TEST_REQUIRE(at.size() >= 2U);
        BOOST_TEST(client::read_spell_start(play.heard(3, Opcode::SMSG_SPELL_START).back()).value().cast_ms == (version == Expansion::wotlk ? 0U : 357U));
        if (version != Expansion::classic) // which does not write it
            BOOST_TEST(std::abs(static_cast<int>(at[1] - at[0]) - 1786) <= 100);
        // What a shot uses up. By their masks, in 2.4.3 alone it is for this one too.
        if (version == Expansion::classic)
            continue;
        world::cast_by_itself(m, play.entity(1), rapid_killing);
        BOOST_TEST_REQUIRE(world::has_aura(m, play.entity(1), rapid_killing));
        play.wait(2s);
        BOOST_TEST(world::has_aura(m, play.entity(1), rapid_killing) == (version == Expansion::wotlk));
    }
}

BOOST_AUTO_TEST_SUITE_END()
