// SPDX-License-Identifier: MIT
// From the character screen into the world and back, with every service there is: what is seen, what is kept, and what becomes of the
// players when one of the services falls.
#define BOOST_TEST_MODULE map_play
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "Partings.h"
#include "PlayBench.h"

#include "game/client/Languages.h"
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Gossip.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/Trade.h"
#include "game/client/packets/Transfer.h"
#include "game/client/packets/Update.h"
#include "rules/Game.h"

#include <cm/store/Database.h>

#include <map>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
namespace f = client::move_flag;

namespace
{

std::string place_of(float x)
{
    return std::format("{:.2f} {:.2f} {:.2f}", x, PlayBench::start_y, PlayBench::start_z);
}

// It knows nobody else than itself and who comes.
bool sees(Player& player, std::uint64_t guid)
{
    if (player.came_along.erase(guid) != 0)
        return true;
    for (;;)
    {
        auto const body = player.wait_for(Opcode::SMSG_UPDATE_OBJECT, 10s);
        if (!body)
            return false;
        VersionOf const scope{player.version()};
        if (auto const blocks = client::read_update_blocks(*body))
            for (auto const& one : blocks->created)
                if (one.guid == guid)
                    return true;
    }
}

// An enchanted sword, a bag with a potion in it, a clam half emptied, a present; a letter that brings one more thing.
void give_things(std::filesystem::path const& file, std::uint64_t guid)
{
    auto db = store::Database::open(file, {}).value();
    auto const run = [&db](std::string const& sql) {
        auto const done = db.execute_script(sql);
        BOOST_REQUIRE_MESSAGE(done, sql << ": " << (done ? "" : store::describe(done.error())));
    };
    run(std::format("INSERT INTO item_holder (holder_kind, holder_id, realm_id) SELECT 1, {0}, {1} WHERE NOT EXISTS "
                    "(SELECT 1 FROM item_holder WHERE holder_kind = 1 AND holder_id = {0} AND realm_id = {1})", guid, realm_of(Expansion::wotlk)));
    run(std::format("INSERT INTO item_holder (holder_kind, holder_id, realm_id) VALUES (2, 1, {})", realm_of(Expansion::wotlk)));
    auto const item = [&](int kind, std::uint64_t holder, int container, int slot, int id, int entry, int count) {
        run(std::format("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count, flags, durability) "
                        "VALUES ({}, {}, {}, {}, {}, {}, {}, {}, 1, 20)", kind, holder, realm_of(Expansion::wotlk), container, slot, id, entry, count));
    };
    item(1, guid, 0, 15, 1, 25, 1);
    item(1, guid, 0, 19, 2, 4496, 1);
    item(1, guid, 2, 3, 3, 5524, 5);
    item(1, guid, 0, 23, 4, 5043, 1);
    item(2, 1, 0, 0, 5, 2589, 20);
    run("INSERT INTO item_enchantment (item_id, enchant_slot, enchantment_id) VALUES (1, 0, 1900)");
    run("INSERT INTO item_spell_charge (item_id, spell_index, charges) VALUES (3, 0, -1)");
    run("INSERT INTO item_loot (item_id, loot_index, entry, stack_count) VALUES (3, 0, 5503, 2)");
    run("INSERT INTO item_gift (item_id, original_entry, original_flags) VALUES (4, 25, 0)");
    run(std::format("INSERT INTO item_text (text_id, realm_id, body_text, created_at) VALUES (1, {}, 'See you there.', 0)", realm_of(Expansion::wotlk)));
    run(std::format("INSERT INTO mail (mail_id, realm_id, receiver_id, sender_kind, subject, text_id, money, deliver_at, expire_at) "
                    "VALUES (1, {}, {}, 5, 'Some linen', 1, 30, 0, 4000000000)", realm_of(Expansion::wotlk), guid));
}

// Every row of all that, as it is in the database.
std::vector<std::string> things_in(std::filesystem::path const& file)
{
    auto db = store::Database::open(file, {}).value();
    std::vector<std::string> out;
    for (auto const* const table : {"item_holder", "item", "item_enchantment", "item_spell_charge", "item_gift", "item_loot", "item_text", "mail"})
        BOOST_REQUIRE(store::each_row(db.query(std::format("SELECT * FROM {} ORDER BY 1, 2", table)), [&](store::Statement const& row) {
            auto& line = out.emplace_back(table);
            for (int i = 0; i < row.column_count(); ++i)
                line += " | " + (row.is_null(i) ? "-" : row.text(i));
        }));
    std::ranges::sort(out);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(entering)

// Written in the database of the realms; told to the map when it comes, and while they play. One realm may have its own.
BOOST_AUTO_TEST_CASE(the_rules_of_a_realm)
{
    PlayBench bench;
    bench.ok("rule.set", {{"name", "xp.rate"}, {"value", "2"}});
    auto& tbc = bench.master_in_world(Expansion::tbc, "Maria");
    auto& wotlk = bench.master_in_world(Expansion::wotlk, "Clara");
    // What 100 of experience make there; a change is told within a second.
    auto const becomes = [&](Player& player, std::string const& wanted) {
        VersionOf const scope{player.version()};
        std::string last;
        bool const done = eventually([&] {
            PlayBench::type(player, ".addxp 100");
            auto const body = player.wait_for(Opcode::SMSG_MESSAGECHAT);
            last = body ? client::read_chat_line(Opcode::SMSG_MESSAGECHAT, *body).value().text : "nothing";
            return last.starts_with(wanted + " of experience");
        });
        BOOST_TEST(done, "not " << wanted << ": " << last);
    };
    becomes(tbc, "200");
    becomes(wotlk, "200");
    bench.ok("rule.set", {{"name", "xp.rate"}, {"value", "3"}, {"realm", std::to_string(realm_of(Expansion::tbc))}});
    becomes(tbc, "300");
    becomes(wotlk, "200");
    // Another map, or the same one that comes again, is told them too.
    PlayBench::log_out(tbc);
    PlayBench::log_out(wotlk);
    bench.stop_map();
    bench.start_map();
    bench.wait_for_worlds();
    bench.enter(tbc);
    becomes(tbc, "300");
    bench.ok("rule.reset", {{"name", "xp.rate"}, {"realm", std::to_string(realm_of(Expansion::tbc))}});
    becomes(tbc, "200");
}

// One row of a table, for one realm alone: its map plays by it at once, for who is there already.
BOOST_AUTO_TEST_CASE(what_a_level_takes_on_one_realm)
{
    PlayBench bench;
    auto& tbc = bench.master_in_world(Expansion::tbc, "Maria");
    auto& wotlk = bench.master_in_world(Expansion::wotlk, "Clara");
    // What a level 10 has after 1000 of experience: a level more, where it takes 1000.
    auto const level_after = [&](Player& player) {
        auto const version = player.version();
        std::string const name = version == Expansion::tbc ? "Maria" : "Clara";
        PlayBench::type(player, ".level 10");
        PlayBench::type(player, ".addxp 1000");
        PlayBench::log_out(player); // it is written then
        auto const level = bench.stored(version, name).at("level").as_int64();
        bench.enter(player);
        return level;
    };
    BOOST_TEST(level_after(tbc) == 10);
    BOOST_TEST(level_after(wotlk) == 10);
    auto const cell = [](Expansion version) {
        return json::object{{"table", "experience"}, {"row", std::format("{}/10", static_cast<int>(version))}, {"column", "experience"}, {"realm", std::to_string(realm_of(version))}};
    };
    auto thousand = cell(Expansion::tbc);
    thousand["value"] = "1000";
    BOOST_TEST(bench.ok("rule.cell.set", thousand).at("experience").as_int64() == 1000);
    // Its client is told, without a word from it.
    auto const told = [&](std::uint32_t wanted) {
        VersionOf const scope{Expansion::tbc};
        auto const place = client::slot(client::Field::PLAYER_NEXT_LEVEL_XP)->position;
        for (auto body = tbc.wait_for(Opcode::SMSG_UPDATE_OBJECT, 5s); body; body = tbc.wait_for(Opcode::SMSG_UPDATE_OBJECT, 5s))
            if (auto const now = client::read_values_update(*body); now && place < now->values.size() && now->set[place] && now->values[place] == wanted)
                return true;
        return false;
    };
    BOOST_TEST(told(1000));
    BOOST_TEST(level_after(tbc) == 11);
    BOOST_TEST(level_after(wotlk) == 10);
    PlayBench::type(tbc, ".level 10");
    bench.ok("rule.cell.reset", cell(Expansion::tbc));
    BOOST_TEST(told(rules::original_game(Expansion::tbc).base->experience(10)));
    BOOST_TEST(level_after(tbc) == 10);
}

BOOST_AUTO_TEST_CASE(a_player_comes_in_leaves_and_comes_back_to_the_same_place)
{
    PlayBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& player = bench.in_world(version, "Maria");
            BOOST_TEST(bench.stored(version, "Maria").at("in_world").as_bool());
            PlayBench::move(player, bench.guid(version, "Maria"), PlayBench::start_x + 12.5F, 5000);
            PlayBench::log_out(player);
            // Written before its client heard that it is out.
            auto const stored = bench.stored(version, "Maria");
            BOOST_TEST(stored.at("position").as_string() == place_of(PlayBench::start_x + 12.5F));
            BOOST_TEST(!stored.at("in_world").as_bool());
            auto const self = bench.enter(player);
            BOOST_TEST(self.movement.x == PlayBench::start_x + 12.5F);
            player.leave();
        }
    }
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool(); }));
}

BOOST_AUTO_TEST_CASE(what_is_done_to_a_character_in_the_world_is_refused)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    auto other = bench.at_screen(Expansion::wotlk, "Bob");
    BOOST_TEST(other.play(1) == 5U); // another's: it does not know it
    auto const renamed = bench.command(cm::admin::Service::store, "char.rename", {{"realm", 3}, {"character", "Maria"}, {"name", "Clara"}});
    BOOST_TEST(!renamed.has_value());
    // Its client asks for what is not of the world: nothing answers, and nothing breaks.
    player.send(Opcode::CMSG_CHAR_ENUM);
    player.send(Opcode::CMSG_PLAYER_LOGIN, client::write_char_delete(1));
    PlayBench::move(player, 1, PlayBench::start_x + 1, 5000);
    PlayBench::log_out(player);
    BOOST_TEST(bench.stored(Expansion::wotlk, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 1));
}

// Without them, 3.3.5a's client reads neither its settings nor its keys.
BOOST_AUTO_TEST_CASE(the_settings_a_client_waits_for)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    VersionOf const scope{Expansion::wotlk};
    auto const give = client::write_account_data_sent(client::pack_account_data(2, "bind W MOVEFORWARD").value()).value();
    player.send(Opcode::CMSG_UPDATE_ACCOUNT_DATA, give);
    BOOST_TEST((player.wait_for(Opcode::SMSG_UPDATE_ACCOUNT_DATA_COMPLETE) == client::write_account_data_complete(2)));
    PlayBench::log_out(player);
    player.send(Opcode::CMSG_READY_FOR_ACCOUNT_DATA_TIMES);
    auto const times = client::read_account_data_slot_times(player.wait_for(Opcode::SMSG_ACCOUNT_DATA_TIMES).value());
    BOOST_REQUIRE(times.has_value());
    BOOST_TEST(times->slots == client::account_slots_mask);
    BOOST_TEST((times->times == client::AccountDataTimes{}.times)); // nothing is kept: its own are good
}

// Nobody can say where it is: it hears so, and may try again.
BOOST_AUTO_TEST_CASE(who_cannot_enter_in_time_stays_at_its_characters)
{
    Bench::Wanted wanted;
    wanted.times.screen = 700ms;
    PlayBench bench{{}, wanted};
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    auto const guid = bench.guid(Expansion::wotlk, "Maria");
    PlayBench::log_out(player);
    BOOST_REQUIRE(player.list().has_value());
    bench.stop_store();
    BOOST_TEST(player.play(guid) == 1U);
    bench.start_store();
    BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));
    BOOST_REQUIRE(eventually([&] {
        player.send(Opcode::CMSG_PLAYER_LOGIN, client::write_player_login(guid));
        return player.arrival(1s).has_value();
    }));
}

// The map learns who it is after its client was told no: it does not stay in the world, alone.
BOOST_AUTO_TEST_CASE(who_comes_too_late_is_not_let_in)
{
    Bench::Wanted wanted;
    wanted.times.screen = 700ms;
    wanted.times.request = 200ms;
    PlayBench bench{{}, wanted};
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    auto const guid = bench.guid(Expansion::wotlk, "Maria");
    PlayBench::log_out(player);
    BOOST_REQUIRE(player.list().has_value());
    bench.hold_the_store(true);
    BOOST_TEST(player.play(guid) == 1U);
    BOOST_TEST(bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool()); // given to the map all the same
    bench.hold_the_store(false);
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool(); }));
}

// The same, asked once only: nothing but the relay's word makes the map take it out.
BOOST_AUTO_TEST_CASE(who_comes_too_late_at_its_only_try_is_not_let_in)
{
    Bench::Wanted wanted;
    wanted.times.screen = 500ms;
    wanted.times.request = 1500ms;
    PlayBench bench{{}, wanted};
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    auto const guid = bench.guid(Expansion::wotlk, "Maria");
    PlayBench::log_out(player);
    BOOST_REQUIRE(player.list().has_value());
    bench.hold_the_store(true);
    BOOST_TEST(player.play(guid) == 1U);
    BOOST_TEST(bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool());
    bench.hold_the_store(false);
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool(); }));
}

BOOST_AUTO_TEST_CASE(without_a_map_nobody_enters)
{
    Bench bench;
    auto player = bench.at_screen(Expansion::wotlk, "Maria");
    BOOST_REQUIRE((player.create(maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
    auto const list = player.list();
    BOOST_TEST(player.play(list->front().guid) == 1U); // the world is down
    BOOST_TEST(player.list()->size() == 1U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(playing)

BOOST_AUTO_TEST_CASE(it_is_saved_while_it_plays)
{
    PlayBench bench{{.saves = 200ms}};
    auto& player = bench.in_world(Expansion::tbc, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 3, 5000);
    BOOST_TEST(eventually([&] { return bench.stored(Expansion::tbc, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 3); }));
    BOOST_TEST(bench.stored(Expansion::tbc, "Maria").at("in_world").as_bool());
    BOOST_TEST(eventually([&] { return bench.stored(Expansion::tbc, "Maria").at("played").as_int64() >= 1; }));
}

// The world knows nothing of what it has in its bags and in its mailbox: all of it stays as it is.
BOOST_AUTO_TEST_CASE(its_items_and_its_mail_stay_as_they_are)
{
    PlayBench bench{{.saves = 100ms}};
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    auto const guid = bench.guid(Expansion::wotlk, "Maria");
    PlayBench::log_out(player);
    bench.stop_store();
    give_things(bench.store_file(), guid);
    auto const before = things_in(bench.store_file());
    BOOST_REQUIRE(before.size() == 13U);
    bench.start_store();
    BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));

    for (float step = 1; step <= 2; ++step)
    {
        bench.enter(player);
        PlayBench::move(player, guid, PlayBench::start_x + step, 5000);
        BOOST_TEST(eventually([&] { return bench.stored(Expansion::wotlk, "Maria").at("position").as_string() == place_of(PlayBench::start_x + step); }));
        BOOST_TEST(things_in(bench.store_file()) == before, boost::test_tools::per_element());
        PlayBench::log_out(player);
        BOOST_TEST(things_in(bench.store_file()) == before, boost::test_tools::per_element());
    }
    // What was played before a store that falls, and after it.
    bench.enter(player);
    bench.stop_store();
    bench.start_store();
    BOOST_REQUIRE(player.comes_out());
    BOOST_TEST(things_in(bench.store_file()) == before, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(two_players_see_each_other_and_talk)
{
    PlayBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& one = bench.in_world(version, "Anna");
            auto& two = bench.in_world(version, "Bella");
            auto const anna = bench.guid(version, "Anna");
            BOOST_TEST(sees(one, bench.guid(version, "Bella")));
            BOOST_TEST(sees(two, anna));
            PlayBench::move(one, anna, PlayBench::start_x + 2, 5000, Opcode::MSG_MOVE_START_FORWARD, f::forward);
            auto const moved = two.wait_for(Opcode::MSG_MOVE_START_FORWARD);
            BOOST_REQUIRE(moved.has_value());
            VersionOf const scope{version};
            BOOST_TEST(client::read_moved(*moved)->guid == anna);
            BOOST_TEST(client::read_moved(*moved)->movement.x == PlayBench::start_x + 2);
            one.send(Opcode::CMSG_MESSAGECHAT,
                client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = "Hello!"}).value());
            auto const line = two.wait_for(Opcode::SMSG_MESSAGECHAT);
            BOOST_REQUIRE(line.has_value());
            BOOST_TEST(client::read_chat_line(Opcode::SMSG_MESSAGECHAT, *line)->text == "Hello!");
            two.send(Opcode::CMSG_NAME_QUERY, client::write_player_login(anna));
            BOOST_TEST(client::read_name_query_response(*two.wait_for(Opcode::SMSG_NAME_QUERY_RESPONSE))->name == "Anna");
        }
    }
}

// The older one goes, and what it did is there for the newer one.
BOOST_AUTO_TEST_CASE(the_same_account_comes_from_elsewhere)
{
    PlayBench bench;
    auto& first = bench.in_world(Expansion::wotlk, "Maria");
    PlayBench::move(first, 1, PlayBench::start_x + 7, 5000);
    BOOST_REQUIRE(eventually([&] { return bench.realms().at(2).at("in_world").as_int64() == 1; }));
    auto second = bench.player(Expansion::wotlk, PlayBench::account_of(Expansion::wotlk, "Maria"));
    BOOST_REQUIRE((second.enter().code == ResponseCode::AUTH_OK));
    BOOST_TEST(first.is_closed());
    BOOST_TEST(bench.enter(second).movement.x == PlayBench::start_x + 7);
}

// Its client is cut: it is written, and free.
BOOST_AUTO_TEST_CASE(a_client_that_is_gone)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::classic, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 4, 5000);
    player.leave();
    BOOST_TEST(eventually([&] {
        auto const stored = bench.stored(Expansion::classic, "Maria");
        return !stored.at("in_world").as_bool() && stored.at("position").as_string() == place_of(PlayBench::start_x + 4);
    }));
}

// A client that hears that it is out may enter at once, from anywhere: its last write is on the disk.
BOOST_AUTO_TEST_CASE(it_is_out_once_it_is_written)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 9, 5000);
    BOOST_REQUIRE(player.heard());
    bench.hold_the_store(true);
    player.send(Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST(!player.comes_out(1500ms));
    bench.hold_the_store(false);
    BOOST_TEST(player.comes_out());
    BOOST_TEST(bench.enter(player).movement.x == PlayBench::start_x + 9);
}

// The link to the store falls again and again, its answers with it: the player notices nothing, and nothing is lost.
BOOST_AUTO_TEST_CASE(a_link_that_keeps_falling)
{
    PlayBench bench{{.saves = 30ms}};
    auto& player = bench.in_world(Expansion::tbc, "Maria");
    for (int i = 1; i <= 40; ++i)
    {
        PlayBench::move(player, 1, PlayBench::start_x + static_cast<float>(i), 5000 + 100 * static_cast<std::uint32_t>(i));
        bench.hold_the_store(i % 3 == 0);
        std::this_thread::sleep_for(20ms);
        if (i % 4 == 0)
            bench.cut_the_store();
    }
    bench.hold_the_store(false);
    BOOST_REQUIRE(player.heard());
    PlayBench::log_out(player);
    BOOST_TEST(bench.stored(Expansion::tbc, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 40));
    BOOST_TEST(bench.enter(player).movement.x == PlayBench::start_x + 40);
}

BOOST_AUTO_TEST_SUITE_END()

// From one map to another, in the same service.
BOOST_AUTO_TEST_SUITE(travelling)

namespace
{

std::string there(PlayBench const& bench, Expansion version, std::string const& name)
{
    auto const stored = bench.stored(version, name);
    return std::format("{} {}", stored.at("map").as_int64(), std::string_view{stored.at("position").as_string()});
}

// As far as the loading screen.
void set_out(Player& player, std::string const& line = ".go 100 200 30 1")
{
    PlayBench::type(player, line);
    BOOST_REQUIRE(player.wait_for(Opcode::SMSG_TRANSFER_PENDING).has_value());
    auto const to = player.wait_for(Opcode::SMSG_NEW_WORLD);
    BOOST_REQUIRE(to.has_value());
    BOOST_TEST(to->size() == 20U);
}

client::CreatedObject cross(Player& player, std::string const& line)
{
    set_out(player, line);
    player.send(Opcode::MSG_MOVE_WORLDPORT_ACK);
    auto const self = player.arrival();
    BOOST_REQUIRE(self.has_value());
    return *self;
}

bool loses(Player& player, std::uint64_t guid) // it left the map
{
    for (;;)
    {
        auto const body = player.wait_for(Opcode::SMSG_DESTROY_OBJECT, 10s);
        if (!body)
            return false;
        VersionOf const scope{player.version()};
        if (destroyed(*body) == guid)
            return true;
    }
}

} // namespace

BOOST_AUTO_TEST_CASE(two_go_to_the_other_continent_and_come_back)
{
    PlayBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& one = bench.master_in_world(version, "Anna");
            auto& two = bench.master_in_world(version, "Bella");
            auto const anna = bench.guid(version, "Anna");
            auto const bella = bench.guid(version, "Bella");
            BOOST_REQUIRE((sees(one, bella) && sees(two, anna)));
            BOOST_TEST(cross(one, ".go 100 200 30 1").movement.x == 100);
            BOOST_TEST(loses(two, anna));
            BOOST_TEST(eventually([&] { return there(bench, version, "Anna") == "1 100.00 200.00 30.00"; })); // though it is not its hour
            BOOST_TEST(cross(two, ".go 104 200 30 1").movement.x == 104);
            BOOST_TEST((sees(one, bella) && sees(two, anna)));
            one.move(anna, {.x = 101, .y = 200, .z = 30}, 5000, Opcode::MSG_MOVE_START_FORWARD, f::forward); // where it is: farther, it would be lost first
            BOOST_TEST(two.wait_for(Opcode::MSG_MOVE_START_FORWARD).has_value());
            auto const home = std::format(".go {} {} {} 0", PlayBench::start_x, PlayBench::start_y, PlayBench::start_z);
            cross(one, home);
            BOOST_TEST(loses(two, anna));
            cross(two, home);
            BOOST_TEST((sees(one, bella) && sees(two, anna)));
            PlayBench::log_out(one);
            BOOST_TEST(there(bench, version, "Anna") == "0 " + place_of(PlayBench::start_x));
        }
    }
}

BOOST_AUTO_TEST_CASE(a_loading_screen_is_not_a_silence)
{
    Bench::Wanted wanted;
    wanted.times.silent = 3s;
    PlayBench bench{{.turn = 2s}, wanted};
    auto& player = bench.master_in_world(Expansion::wotlk, "Maria");
    cross(player, ".go 100 200 30 1"); // a turn is just over
    set_out(player, ".go 1 2 3 0");    // its last word, 2 s before its loading screen; and as long to load
    std::this_thread::sleep_for(2s);
    player.send(Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(player.arrival().has_value());
}

BOOST_AUTO_TEST_CASE(who_never_ends_its_loading_is_cut_and_is_there_when_it_comes_back)
{
    PlayBench bench{{.loading = 400ms}};
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& player = bench.master_in_world(version, "Maria");
            set_out(player);
            BOOST_TEST(player.is_closed(10s));
            BOOST_TEST(eventually([&] { return !bench.stored(version, "Maria").at("in_world").as_bool(); }));
            BOOST_TEST(there(bench, version, "Maria") == "1 100.00 200.00 30.00");
        }
    }
}

BOOST_AUTO_TEST_CASE(a_client_that_is_gone_on_the_road)
{
    PlayBench bench;
    auto& player = bench.master_in_world(Expansion::tbc, "Maria");
    set_out(player);
    player.leave();
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::tbc, "Maria").at("in_world").as_bool(); }));
    BOOST_TEST(there(bench, Expansion::tbc, "Maria") == "1 100.00 200.00 30.00");
    BOOST_TEST(bench.ok("char.show", {{"realm", 2}, {"character", "Maria"}}).is_object()); // still the one
}

// The store says nothing for a while: nobody waits for it on the road.
BOOST_AUTO_TEST_CASE(the_store_is_away_meanwhile)
{
    PlayBench bench;
    auto& player = bench.master_in_world(Expansion::wotlk, "Maria");
    bench.hold_the_store(true);
    BOOST_TEST(cross(player, ".go 100 200 30 1").movement.x == 100);
    bench.cut_the_store();
    BOOST_TEST(cross(player, ".go 1 2 3 0").movement.x == 1);
    set_out(player, ".go 7 8 9 1");
    bench.hold_the_store(false);
    BOOST_TEST(eventually([&] { return there(bench, Expansion::wotlk, "Maria") == "1 7.00 8.00 9.00"; }));
    player.send(Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(player.arrival().has_value());
}

BOOST_AUTO_TEST_CASE(the_store_starts_again_on_the_road)
{
    PlayBench bench;
    auto& player = bench.master_in_world(Expansion::wotlk, "Maria");
    set_out(player);
    BOOST_REQUIRE(eventually([&] { return there(bench, Expansion::wotlk, "Maria") == "1 100.00 200.00 30.00"; }));
    bench.stop_store();
    std::this_thread::sleep_for(200ms);
    bench.start_store();
    BOOST_REQUIRE(player.comes_out()); // nobody is held here any more
    BOOST_TEST(bench.enter(player).movement.x == 100);
}

BOOST_AUTO_TEST_CASE(the_map_is_killed_on_the_road)
{
    PlayBench bench;
    auto& player = bench.master_in_world(Expansion::wotlk, "Maria");
    set_out(player);
    BOOST_REQUIRE(eventually([&] { return there(bench, Expansion::wotlk, "Maria") == "1 100.00 200.00 30.00"; }));
    bench.kill_map();
    BOOST_REQUIRE(player.comes_out());
    bench.start_map();
    bench.wait_for_worlds();
    BOOST_TEST(bench.enter(player).movement.x == 100);
}

namespace
{

// "0:2 1:4", the way that the store keeps of it; and the nodes it knows.
std::string way_kept(PlayBench const& bench, std::uint64_t guid)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    std::string out;
    BOOST_REQUIRE(store::each_row(db.query("SELECT step, node_id FROM character_taxi_path WHERE character_id = ? ORDER BY step", static_cast<std::int64_t>(guid)),
        [&](store::Statement const& row) { out += std::format("{}{}:{}", out.empty() ? "" : " ", row.int64(0), row.int64(1)); }));
    return out;
}
std::vector<std::int64_t> nodes_kept(PlayBench const& bench, std::uint64_t guid)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    std::vector<std::int64_t> out;
    BOOST_REQUIRE(store::each_row(db.query("SELECT node_id FROM character_taxi_node WHERE character_id = ? ORDER BY node_id", static_cast<std::int64_t>(guid)),
        [&](store::Statement const& row) { out.push_back(row.int64(0)); }));
    return out;
}
client::UnitMove flies_on(Player& player)
{
    auto const body = player.wait_for(Opcode::SMSG_MONSTER_MOVE, 10s);
    BOOST_REQUIRE(body.has_value());
    VersionOf const scope{player.version()};
    return client::read_unit_move(*body).value();
}
void refused_nothing(PlayBench const& bench)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM character_lease WHERE set_aside_at IS NOT NULL")->value_or(-1) == 0);
}

} // namespace

// All of it by the store's disk: the nodes it knows, the way ahead of it, its place in the air.
BOOST_AUTO_TEST_CASE(it_logs_out_in_flight_and_flies_on)
{
    PlayBench bench{{.taxis = true}};
    bench.ok("rule.set", {{"name", "flight.speed"}, {"value", "50"}}); // the test waits less
    std::map<Expansion, Player*> players; // all three fly at the same time
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& player = *(players[version] = &bench.master_in_world(version, "Maria"));
            auto const guid = bench.guid(version, "Maria");
            PlayBench::type(player, ".taxi learn 12");
            PlayBench::type(player, ".taxi 12");
            BOOST_TEST(flies_on(player).points.back().x == PlayBench::start_x + 1200);
            std::this_thread::sleep_for(1500ms);
            PlayBench::log_out(player);
            BOOST_TEST(way_kept(bench, guid) == "0:2 1:4 2:12");
            BOOST_TEST(nodes_kept(bench, guid) == (std::vector<std::int64_t>{2, 12}), boost::test_tools::per_element());

            auto const in_the_air = there(bench, version, "Maria");
            auto const self = bench.enter(player);
            BOOST_TEST(std::format("0 {:.2f} {:.2f} {:.2f}", self.movement.x, self.movement.y, self.movement.z) == in_the_air);
            BOOST_TEST(self.movement.x < PlayBench::start_x + 590);
            BOOST_TEST(self.movement.z > PlayBench::start_z + 10);
            auto const rest = flies_on(player);
            BOOST_TEST(rest.from.x == self.movement.x);
            BOOST_TEST(rest.points.back().x == PlayBench::start_x + 600); // the next node, and no farther
        }
    for (auto const& [version, player] : players)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            BOOST_REQUIRE(player->wait_for(Opcode::MSG_MOVE_TELEPORT_ACK, 30s).has_value());
            PlayBench::log_out(*player);
            BOOST_TEST(there(bench, version, "Maria") == "0 " + place_of(PlayBench::start_x + 600));
            auto const guid = bench.guid(version, "Maria");
            BOOST_TEST(way_kept(bench, guid).empty());
            BOOST_TEST(nodes_kept(bench, guid) == (std::vector<std::int64_t>{2, 12}), boost::test_tools::per_element());
        }
    refused_nothing(bench);
}

// What the last write said of its way: it flies on from there.
BOOST_AUTO_TEST_CASE(the_map_is_killed_while_it_flies)
{
    for (auto const version : versions)
    {
        PlayBench bench{{.saves = 50ms, .taxis = true}};
        auto& player = bench.master_in_world(version, "Maria");
        PlayBench::type(player, ".taxi learn all");
        PlayBench::type(player, ".taxi 12");
        flies_on(player);
        auto const guid = bench.guid(version, "Maria");
        BOOST_TEST(eventually([&] { return way_kept(bench, guid) == "0:2 1:4 2:12"; }));
        BOOST_TEST(eventually([&] { return bench.stored(version, "Maria").at("played").as_int64() >= 1; })); // and its writes go on
        bench.kill_map();
        refused_nothing(bench);
        BOOST_REQUIRE(player.comes_out());
        bench.start_map();
        bench.wait_for_worlds();
        auto const self = bench.enter(player);
        BOOST_TEST(self.movement.x > PlayBench::start_x);
        BOOST_TEST(self.movement.x < PlayBench::start_x + 590);
        BOOST_TEST(self.movement.z > PlayBench::start_z);
        BOOST_TEST(flies_on(player).points.back().x == PlayBench::start_x + 600);
    }
}

namespace
{

// "guid x y z o" of its place aboard; "-": it is aboard nothing.
std::string berth_kept(PlayBench const& bench, std::uint64_t guid)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    std::string out;
    BOOST_REQUIRE(store::each_row(db.query("SELECT transport_guid, transport_x, transport_y, transport_z, transport_o FROM character_place WHERE character_id = ?", static_cast<std::int64_t>(guid)),
        [&](store::Statement const& row) {
            out = row.is_null(0) ? "-" : std::format("{:x} {} {} {} {}", static_cast<std::uint64_t>(row.int64(0)), row.real(1), row.real(2), row.real(3), row.real(4));
        }));
    return out;
}
void board(Player& player, std::uint64_t guid)
{
    VersionOf const scope{player.version()};
    client::MovementInfo info;
    info.flags = client::move_flag::on_transport;
    info.time = 1000;
    info.transport = {.guid = PlayBench::ship(player.version()), .x = 3, .y = -2, .z = 6.5F, .orientation = 1.5F, .time = 0};
    player.send(player.version() == Expansion::classic ? Opcode::MSG_MOVE_HEARTBEAT : Opcode::CMSG_MOVE_CHNG_TRANSPORT, client::write_movement(info, guid));
    BOOST_REQUIRE(player.heard());
}
std::string aboard(Expansion version) { return std::format("{:x} 3 -2 6.5 1.5", PlayBench::ship(version)); }
void check_it_is_aboard(Player& player, client::CreatedObject const& self)
{
    auto const& on = self.motion.transport;
    BOOST_TEST(on.guid == PlayBench::ship(player.version()));
    BOOST_TEST((on.x == 3 && on.y == -2 && on.z == 6.5F && on.orientation == 1.5F));
    BOOST_TEST(self.movement.z == PlayBench::keel + 6.5F);
    BOOST_TEST(player.came_along.contains(on.guid));
}

} // namespace

// All of it by the store's disk.
BOOST_AUTO_TEST_CASE(it_logs_out_aboard_and_comes_back_aboard)
{
    PlayBench bench{{.ships = true}};
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& player = bench.master_in_world(version, "Maria");
            auto const guid = bench.guid(version, "Maria");
            BOOST_TEST(player.came_along.contains(PlayBench::ship(version)));
            board(player, guid);
            PlayBench::log_out(player);
            BOOST_TEST(berth_kept(bench, guid) == aboard(version));
            BOOST_TEST(there(bench, version, "Maria") == "0 " + place_of(PlayBench::start_x)); // where it boarded
            check_it_is_aboard(player, bench.enter(player));
            PlayBench::move(player, guid, PlayBench::start_x + 5, 2000); // it steps off
            PlayBench::log_out(player);
            BOOST_TEST(berth_kept(bench, guid) == "-");
            BOOST_TEST(there(bench, version, "Maria") == "0 " + place_of(PlayBench::start_x + 5));
            BOOST_TEST(bench.enter(player).motion.transport.guid == 0U);
        }
    refused_nothing(bench);
}

BOOST_AUTO_TEST_CASE(the_map_is_killed_while_it_is_aboard)
{
    for (auto const version : versions)
    {
        PlayBench bench{{.saves = 50ms, .ships = true}};
        auto& player = bench.master_in_world(version, "Maria");
        auto const guid = bench.guid(version, "Maria");
        board(player, guid);
        BOOST_TEST(eventually([&] { return berth_kept(bench, guid) == aboard(version); }));
        bench.kill_map();
        refused_nothing(bench);
        BOOST_REQUIRE(player.comes_out());
        bench.start_map();
        bench.wait_for_worlds();
        check_it_is_aboard(player, bench.enter(player));
    }
}

// Rows that no map wrote, a ship that is no more: whoever has them comes in all the same, where its place says, and they go.
BOOST_AUTO_TEST_CASE(rows_of_a_ship_that_mean_nothing)
{
    PlayBench bench{{.ships = true}};
    for (auto const version : versions)
    {
        auto& player = bench.master_in_world(version, "Maria");
        auto const guid = bench.guid(version, "Maria");
        PlayBench::log_out(player);
        auto const ship = static_cast<std::int64_t>(PlayBench::ship(version));
        for (auto const& place : {std::format("transport_guid = {}, transport_x = 1e30, transport_y = 0, transport_z = 0, transport_o = 0", ship),
                 std::format("transport_guid = {}, transport_x = 101, transport_y = 0, transport_z = 0, transport_o = 0", ship), std::format("transport_guid = {}, transport_x = 1", ship),
                 std::format("transport_guid = {}, transport_x = 1, transport_y = 0, transport_z = 0, transport_o = 0", ship + 1), std::string{"transport_guid = 1, transport_x = 1, transport_y = 0, transport_z = 0, transport_o = 0"},
                 std::string{"transport_guid = 0, transport_x = 0, transport_y = 0, transport_z = 0, transport_o = 0"}})
            BOOST_TEST_CONTEXT(link::to_string(version) << " " << place)
            {
                bench.stop_store();
                {
                    auto db = store::Database::open(bench.store_file(), {}).value();
                    BOOST_REQUIRE(db.execute_script(std::format("UPDATE character_place SET {} WHERE character_id = {};", place, guid)).has_value());
                }
                bench.start_store();
                BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));
                auto const self = bench.enter(player);
                BOOST_TEST(self.motion.transport.guid == 0U);
                BOOST_TEST(self.movement.x == PlayBench::start_x);
                PlayBench::log_out(player);
                BOOST_TEST(berth_kept(bench, guid) == "-");
                refused_nothing(bench);
            }
    }
}

// Rows that no map wrote: whoever has them comes in all the same, stands on the ground, and they go.
BOOST_AUTO_TEST_CASE(rows_of_a_flight_that_mean_nothing)
{
    PlayBench bench{{.taxis = true}};
    for (auto const version : versions)
    {
        auto& player = bench.master_in_world(version, "Maria");
        auto const guid = bench.guid(version, "Maria");
        PlayBench::log_out(player);
        for (auto const* const path : {"(-7, 2)", "(0, 2), (1, 99999)", "(3, -1), (32767, -2147483648)", "(0, 12), (1, 2)", "(32766, 2), (32767, 4)", "(0, 2), (1, 4000000000000)"})
            BOOST_TEST_CONTEXT(link::to_string(version) << " " << path)
            {
                bench.stop_store();
                {
                    auto db = store::Database::open(bench.store_file(), {}).value();
                    std::string rows{path};
                    for (std::size_t at = 0; (at = rows.find('(', at)) != std::string::npos; at += 2)
                        rows.insert(at + 1, std::format("{}, ", guid));
                    auto const done = db.execute_script(std::format("DELETE FROM character_taxi_path; DELETE FROM character_taxi_node;"
                                                                    "INSERT INTO character_taxi_path (character_id, step, node_id) VALUES {0};"
                                                                    "INSERT INTO character_taxi_node (character_id, node_id) VALUES ({1}, -5), ({1}, 0), ({1}, 4), ({1}, 2147483647);",
                        rows, guid));
                    BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
                }
                bench.start_store();
                BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));
                bench.enter(player);
                PlayBench::type(player, ".taxi stop"); // one of them is a way that exists
                std::this_thread::sleep_for(100ms);
                PlayBench::log_out(player);
                BOOST_TEST(way_kept(bench, guid).empty());
                refused_nothing(bench);
            }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(its_death)

// Its corpse has a number of the store's, and all is on its disk at once: a map that is killed gives nobody its life back.
BOOST_AUTO_TEST_CASE(the_map_is_killed_while_it_is_a_ghost)
{
    for (auto const version : versions)
    {
        PlayBench bench{{.saves = 1h}}; // but for what is written at once
        auto& player = bench.master_in_world(version, "Maria");
        // "health, corpses, their map".
        auto const kept = [&]() -> std::string {
            auto db = store::Database::open(bench.store_file(), {}).value();
            std::string out;
            BOOST_REQUIRE(store::each_row(db.query("SELECT p.health, COUNT(c.corpse_id), COALESCE(MAX(c.map_id), -1) FROM character_progress p "
                                                   "LEFT JOIN character_corpse c ON c.character_id = p.character_id GROUP BY p.health"),
                [&](store::Statement const& row) { out += std::format("{} {} {};", row.int64(0), row.int64(1), row.int64(2)); }));
            return out;
        };
        PlayBench::type(player, ".die");
        BOOST_TEST(eventually([&] { return kept() == "0 0 -1;"; }));
        player.send(Opcode::CMSG_REPOP_REQUEST, version == Expansion::classic ? std::vector<std::uint8_t>{} : std::vector<std::uint8_t>{0});
        BOOST_TEST(eventually([&] { return kept() == "1 1 0;"; }));
        bench.kill_map();
        BOOST_REQUIRE(player.comes_out());
        bench.start_map();
        bench.wait_for_worlds();
        bench.enter(player);
        BOOST_TEST(player.wait_for(Opcode::SMSG_CORPSE_RECLAIM_DELAY).has_value());
        player.send(Opcode::MSG_CORPSE_QUERY);
        auto const where = player.wait_for(Opcode::MSG_CORPSE_QUERY);
        BOOST_REQUIRE(where.has_value());
        BOOST_TEST(where->at(0) == 1);
        PlayBench::type(player, ".revive");
        BOOST_TEST(eventually([&] { return kept().ends_with(" 0 -1;") && !kept().starts_with("0 ") && !kept().starts_with("1 "); }));
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(what_it_has)

namespace
{

// Its items in the database, "slot entry count"; and whether it is said to have had what it begins with.
struct Kept
{
    std::vector<std::string> items;
    bool given = false;
};
Kept kept(PlayBench const& bench, std::uint64_t guid)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    Kept out;
    BOOST_REQUIRE(db.execute_script("BEGIN")); // both as of the same moment
    BOOST_REQUIRE(store::each_row(db.query("SELECT slot, entry, stack_count FROM item WHERE holder_kind = 1 AND holder_id = ? ORDER BY slot", static_cast<std::int64_t>(guid)),
        [&](store::Statement const& row) { out.items.push_back(std::format("{} {} {}", row.int64(0), row.int64(1), row.int64(2))); }));
    BOOST_REQUIRE(store::each_row(
        db.query("SELECT outfit_given FROM character_sheet WHERE character_id = ?", static_cast<std::int64_t>(guid)), [&](store::Statement const& row) { out.given = row.int64(0) != 0; }));
    BOOST_REQUIRE(db.execute_script("COMMIT"));
    return out;
}
std::vector<std::string> const begins{"3 38 1", "15 25 1", "23 117 4"};

} // namespace

BOOST_AUTO_TEST_CASE(what_it_begins_with_is_kept_and_given_once)
{
    PlayBench bench{{.saves = 100ms, .items = true}};
    for (auto const version : versions)
    {
        auto& player = bench.master_in_world(version, "Maria");
        auto const guid = bench.guid(version, "Maria");
        BOOST_TEST(eventually([&] { return kept(bench, guid).items == begins; }));
        BOOST_TEST(kept(bench, guid).given);
        // The screen of its characters shows it.
        PlayBench::log_out(player);
        auto const list = player.list();
        BOOST_REQUIRE((list && !list->empty()));
        BOOST_TEST(list->front().items.at(3).display == 9891U);
        BOOST_TEST(list->front().items.at(15).display == 1542U);
        // It throws its shirt away: it does not come back.
        bench.enter(player);
        {
            VersionOf const scope{version};
            player.send(Opcode::CMSG_DESTROYITEM, {255, 3, 0, 0, 0, 0});
        }
        PlayBench::type(player, ".additem 117 20");
        std::vector<std::string> const after{"15 25 1", "23 117 20", "24 117 4"};
        BOOST_TEST(eventually([&] { return kept(bench, guid).items == after; }));
        PlayBench::log_out(player);
        bench.enter(player);
        std::this_thread::sleep_for(300ms);
        BOOST_TEST(kept(bench, guid).items == after, boost::test_tools::per_element());
    }
}

// The map falls at any moment of its first entry: it had all of it, or nothing yet; and once it is back, all of it, once.
BOOST_AUTO_TEST_CASE(a_fall_gives_it_neither_none_nor_twice)
{
    PlayBench bench{{.saves = 10ms, .items = true}};
    int without = 0;
    int with = 0;
    for (int i = 0; i < 14; ++i)
    {
        auto const version = versions.at(static_cast<std::size_t>(i % 3));
        std::string const name{"Mari", 4};
        auto const its = name + static_cast<char>('a' + i);
        BOOST_TEST_MESSAGE("fall " << i);
        auto& player = bench.in_world(version, its);
        auto const guid = bench.guid(version, its);
        std::this_thread::sleep_for(std::chrono::milliseconds{i % 7 * 15});
        bench.kill_map();
        auto const then = kept(bench, guid);
        BOOST_TEST(then.given == !then.items.empty());
        BOOST_TEST((then.items.empty() || then.items == begins));
        ++(then.given ? with : without);
        BOOST_REQUIRE(player.comes_out());
        bench.start_map();
        bench.wait_for_worlds();
        bench.enter(player);
        BOOST_TEST(eventually([&] { return kept(bench, guid).given; }));
        BOOST_TEST(kept(bench, guid).items == begins, boost::test_tools::per_element());
        PlayBench::log_out(player);
        BOOST_TEST(kept(bench, guid).items == begins, boost::test_tools::per_element());
    }
    BOOST_TEST_MESSAGE("the map fell " << without << " times before it was written, " << with << " times after");
}

// The store starts again: the numbers it gave us for the items to come are good still.
BOOST_AUTO_TEST_CASE(items_are_made_after_the_store_came_back)
{
    PlayBench bench{{.saves = 50ms, .items = true}};
    auto& player = bench.master_in_world(Expansion::tbc, "Maria");
    auto const guid = bench.guid(Expansion::tbc, "Maria");
    BOOST_REQUIRE(eventually([&] { return kept(bench, guid).given; }));
    bench.stop_store();
    bench.start_store();
    BOOST_REQUIRE(player.comes_out());
    BOOST_REQUIRE(eventually([&] { return bench.worlds() == 3; }));
    bench.enter(player);
    PlayBench::type(player, ".additem 25");
    std::vector<std::string> const after{"3 38 1", "15 25 1", "23 117 4", "24 25 1"};
    BOOST_TEST(eventually([&] { return kept(bench, guid).items == after; }));
    PlayBench::log_out(player);
    BOOST_TEST(kept(bench, guid).items == after, boost::test_tools::per_element());
}

// Two clients trade: it is on the disk, for the two, when they are told that it is complete, and not before.
BOOST_AUTO_TEST_CASE(what_two_exchange_is_on_the_disk_when_they_are_told)
{
    PlayBench bench{{.saves = 100ms, .items = true}};
    for (auto const version : versions)
    {
        auto& maria = bench.in_world(version, "Maria");
        auto& bob = bench.in_world(version, "Bob");
        auto const hers = bench.guid(version, "Maria");
        auto const his = bench.guid(version, "Bob");
        BOOST_REQUIRE(sees(maria, his));
        BOOST_REQUIRE(eventually([&] { return kept(bench, hers).given && kept(bench, his).given; }));
        VersionOf const scope{version};
        auto const status = [&](Player& player, std::uint8_t wanted) {
            for (;;)
            {
                auto const body = player.wait_for(Opcode::SMSG_TRADE_STATUS, 10s);
                if (!body || body->at(0) == wanted)
                    return body.has_value();
            }
        };
        maria.send(Opcode::CMSG_INITIATE_TRADE, client::write_npc_guid(his));
        BOOST_REQUIRE(status(bob, 1));
        bob.send(Opcode::CMSG_BEGIN_TRADE);
        BOOST_REQUIRE(status(maria, 2));
        maria.send(Opcode::CMSG_SET_TRADE_ITEM, {0, 255, 23}); // her jerky
        maria.send(Opcode::CMSG_SET_TRADE_ITEM, {1, 255, 3});  // the shirt she wears
        std::uint32_t seen = 0;
        while (seen != 3)
        {
            auto const body = bob.wait_for(Opcode::SMSG_TRADE_STATUS_EXTENDED, 10s);
            BOOST_REQUIRE(body.has_value());
            seen = client::read_trade_offer(*body).value().version;
        }
        // The store hears, and what it says is held back.
        bench.hold_the_store(true);
        std::this_thread::sleep_for(50ms);
        bob.send(Opcode::CMSG_ACCEPT_TRADE, {3, 0, 0, 0});
        BOOST_REQUIRE(status(maria, 4));
        maria.send(Opcode::CMSG_ACCEPT_TRADE, {1, 0, 0, 0});
        BOOST_REQUIRE(status(bob, 4));
        std::vector<std::string> const all_of_hers{"15 25 1"};
        std::vector<std::string> const all_of_his{"3 38 1", "15 25 1", "23 117 8", "24 38 1"};
        BOOST_TEST(eventually([&] { return kept(bench, his).items == all_of_his; }));
        BOOST_TEST(kept(bench, hers).items == all_of_hers, boost::test_tools::per_element());
        BOOST_TEST(!maria.wait_for(Opcode::SMSG_TRADE_STATUS, 200ms).has_value());
        bench.hold_the_store(false);
        BOOST_TEST(status(maria, 8));
        BOOST_TEST(status(bob, 8));
        PlayBench::log_out(maria);
        PlayBench::log_out(bob);
        BOOST_TEST(kept(bench, his).items == all_of_his, boost::test_tools::per_element());
        BOOST_TEST(kept(bench, hers).items == all_of_hers, boost::test_tools::per_element());
        bench.enter(maria);
        BOOST_TEST(kept(bench, hers).items == all_of_hers, boost::test_tools::per_element()); // she had had what she begins with
        PlayBench::log_out(maria);
    }
}

// The map falls just after they agreed, at any moment: the shirt is with one of the two, and there is still one of each.
BOOST_AUTO_TEST_CASE(a_fall_after_they_agreed)
{
    PlayBench bench{{.saves = 20ms, .items = true}};
    auto& maria = bench.in_world(Expansion::wotlk, "Maria");
    auto& bob = bench.in_world(Expansion::wotlk, "Bob");
    auto const hers = bench.guid(Expansion::wotlk, "Maria");
    auto const his = bench.guid(Expansion::wotlk, "Bob");
    auto const shirts = [&](std::uint64_t guid) {
        auto const items = kept(bench, guid).items;
        return std::ranges::count_if(items, [](std::string const& item) { return item.contains(" 38 "); });
    };
    BOOST_REQUIRE(eventually([&] { return shirts(hers) == 1 && shirts(his) == 1; }));
    // Of the two, as of one moment: on a busy disk, what the store had heard is written between two looks.
    auto const all_shirts = [&] {
        auto db = store::Database::open(bench.store_file(), {}).value();
        return db.scalar_int64("SELECT COUNT(*) FROM item WHERE entry = 38 AND holder_kind = 1").value().value();
    };
    int given = 0;
    VersionOf const scope{Expansion::wotlk};
    for (int i = 0; i < 10; ++i)
    {
        BOOST_REQUIRE(sees(maria, his));
        bool const she_has = shirts(hers) > 0; // else he gives it back
        auto& giver = she_has ? maria : bob;
        auto& taker = she_has ? bob : maria;
        auto const before = shirts(she_has ? hers : his);
        auto db_slot = std::uint8_t{3};
        for (auto const& item : kept(bench, she_has ? hers : his).items)
            if (item.contains(" 38 "))
                db_slot = static_cast<std::uint8_t>(std::stoi(item));
        giver.send(Opcode::CMSG_INITIATE_TRADE, client::write_npc_guid(she_has ? his : hers));
        BOOST_REQUIRE(taker.wait_for(Opcode::SMSG_TRADE_STATUS, 10s).has_value());
        taker.send(Opcode::CMSG_BEGIN_TRADE);
        BOOST_REQUIRE(giver.wait_for(Opcode::SMSG_TRADE_STATUS, 10s).has_value());
        giver.send(Opcode::CMSG_SET_TRADE_ITEM, {0, 255, db_slot});
        BOOST_REQUIRE(taker.wait_for(Opcode::SMSG_TRADE_STATUS_EXTENDED, 10s).has_value());
        taker.send(Opcode::CMSG_ACCEPT_TRADE, {2, 0, 0, 0});
        BOOST_REQUIRE(giver.wait_for(Opcode::SMSG_TRADE_STATUS_EXTENDED, 10s).has_value());
        giver.send(Opcode::CMSG_ACCEPT_TRADE, {1, 0, 0, 0});
        std::this_thread::sleep_for(std::chrono::microseconds{i * 700});
        bench.kill_map();
        std::this_thread::sleep_for(50ms); // what the store had heard is written
        BOOST_TEST(all_shirts() == 2);
        given += shirts(she_has ? hers : his) == before - 1 ? 1 : 0;
        BOOST_REQUIRE(maria.comes_out());
        BOOST_REQUIRE(bob.comes_out());
        bench.start_map();
        bench.wait_for_worlds();
        bench.enter(maria);
        bench.enter(bob);
    }
    BOOST_TEST_MESSAGE("given " << given << " times out of 10");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(falling)

BOOST_AUTO_TEST_CASE(the_map_is_killed)
{
    PlayBench bench{{.saves = 100ms}};
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 5, 5000);
    BOOST_REQUIRE(eventually([&] { return bench.stored(Expansion::wotlk, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 5); }));
    bench.kill_map();
    BOOST_REQUIRE(player.comes_out()); // back at its characters
    // It asks at once, before the map is back: it waits for it.
    auto const list = player.list();
    BOOST_REQUIRE(list.has_value());
    player.send(Opcode::CMSG_PLAYER_LOGIN, client::write_char_delete(list->front().guid));
    std::this_thread::sleep_for(300ms);
    bench.start_map();
    BOOST_TEST(player.arrival().value().movement.x == PlayBench::start_x + 5);
}

BOOST_AUTO_TEST_CASE(the_map_stops)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 6, 5000);
    // The map reads it before it is told to stop.
    BOOST_REQUIRE(eventually([&] { return bench.realms().at(2).at("in_world").as_int64() == 1; }));
    BOOST_REQUIRE(player.heard());
    bench.stop_map();
    BOOST_REQUIRE(player.comes_out());
    auto const stored = bench.stored(Expansion::wotlk, "Maria");
    BOOST_TEST(stored.at("position").as_string() == place_of(PlayBench::start_x + 6)); // nothing is lost
    BOOST_TEST(!stored.at("in_world").as_bool());
}

BOOST_AUTO_TEST_CASE(the_store_starts_again)
{
    PlayBench bench{{.saves = 100ms}};
    auto& player = bench.in_world(Expansion::tbc, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 5, 5000);
    BOOST_REQUIRE(eventually([&] { return bench.stored(Expansion::tbc, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 5); }));
    bench.stop_store();
    std::this_thread::sleep_for(200ms);
    bench.start_store();
    BOOST_REQUIRE(player.comes_out());
    BOOST_TEST(bench.enter(player).movement.x == PlayBench::start_x + 5);
}

// Stopped, and not fallen: it waits for the last writes of those who play.
BOOST_AUTO_TEST_CASE(the_store_stops)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::tbc, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 5, 5000);
    BOOST_REQUIRE(player.heard());
    bench.stop_store();
    BOOST_REQUIRE(player.comes_out());
    bench.start_store();
    BOOST_TEST(bench.enter(player).movement.x == PlayBench::start_x + 5);
}

BOOST_AUTO_TEST_CASE(the_login_service_starts_again)
{
    PlayBench bench;
    auto& one = bench.in_world(Expansion::wotlk, "Anna");
    bench.stop_login();
    // Those who play go on.
    PlayBench::move(one, 1, PlayBench::start_x + 5, 5000);
    BOOST_TEST(one.heard());
    bench.start_login();
    bench.wait_for_worlds();
    auto& two = bench.in_world(Expansion::wotlk, "Bella");
    BOOST_TEST(sees(two, 1)); // it never left
    PlayBench::log_out(one);
    BOOST_TEST(bench.stored(Expansion::wotlk, "Anna").at("position").as_string() == place_of(PlayBench::start_x + 5));
    BOOST_TEST(bench.enter(one).movement.x == PlayBench::start_x + 5);
}

BOOST_AUTO_TEST_CASE(the_relay_is_killed)
{
    PlayBench bench;
    auto& player = bench.in_world(Expansion::wotlk, "Maria");
    PlayBench::move(player, 1, PlayBench::start_x + 8, 5000);
    BOOST_REQUIRE(player.heard());
    bench.kill_relay();
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::wotlk, "Maria").at("in_world").as_bool(); }));
    BOOST_TEST(bench.stored(Expansion::wotlk, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 8));
    bench.start_relay();
    bench.wait_for_worlds();
    auto again = bench.player(Expansion::wotlk, PlayBench::account_of(Expansion::wotlk, "Maria"));
    BOOST_REQUIRE((again.enter().code == ResponseCode::AUTH_OK));
    BOOST_TEST(bench.enter(again).movement.x == PlayBench::start_x + 8);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(from_outside)

BOOST_AUTO_TEST_CASE(who_is_in_the_world_of_a_realm)
{
    PlayBench bench;
    BOOST_TEST(bench.of_map("player.list").error().message.starts_with("which realm?"));
    BOOST_TEST(bench.of_map("player.list", {{"realm", 9}}).error().code == "not_found");
    auto const list = [&](json::object args) {
        auto const answer = bench.of_map("player.list", std::move(args));
        BOOST_REQUIRE_MESSAGE(answer.has_value(), (answer ? "" : answer.error().message));
        return answer->as_object();
    };
    BOOST_TEST(json::serialize(list({{"realm", realm_of(Expansion::tbc)}})) == R"({"players":[],"total":0})");
    auto const before = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto& anna = bench.in_world(Expansion::wotlk, "Anna");
    bench.in_world(Expansion::wotlk, "Bella");
    bench.in_world(Expansion::classic, "Carl");
    auto const realm = realm_of(Expansion::wotlk);
    auto const found = list({{"realm", realm}});
    BOOST_TEST(found.at("total").as_int64() == 2);
    BOOST_TEST_REQUIRE(found.at("players").as_array().size() == 2U);
    auto const& first = found.at("players").at(0);
    BOOST_TEST(first.at("name").as_string() == "Anna");
    auto account = PlayBench::account_of(Expansion::wotlk, "Anna"); // as its client typed it: in capitals
    std::ranges::transform(account, account.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    BOOST_TEST(std::string_view{first.at("account").as_string()} == account);
    BOOST_TEST(first.at("level").as_int64() == 1);
    BOOST_TEST(first.at("entered_at").as_int64() >= before - 1);
    BOOST_TEST(first.at("entered_at").as_int64() <= before + 60);
    PlayBench::move(anna, bench.guid(Expansion::wotlk, "Anna"), PlayBench::start_x + 30, 5000);
    auto const x = std::llround(PlayBench::start_x + 30);
    BOOST_TEST(eventually([&] { return list({{"realm", realm}, {"brief", true}}).at("players").at(0).at("x").as_int64() == x; }));
    auto const short_one = list({{"realm", realm}, {"limit", 1}});
    BOOST_TEST(short_one.at("players").as_array().size() == 1U);
    BOOST_TEST(short_one.at("total").as_int64() == 2);
}

// Its client is cut, not brought to its characters; what it did is kept, and it may come back.
BOOST_AUTO_TEST_CASE(a_player_is_disconnected)
{
    PlayBench bench;
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& maria = bench.in_world(version, "Maria");
            auto& bella = bench.in_world(version, "Bella");
            auto const guid = bench.guid(version, "Maria");
            BOOST_TEST(sees(bella, guid));
            PlayBench::move(maria, guid, PlayBench::start_x + 12.5F, 5000);
            BOOST_REQUIRE(maria.heard());
            auto const realm = realm_of(version);
            BOOST_TEST(bench.of_map("player.kick", {{"realm", realm}, {"character", "Nobody"}}).error().code == "not_found");
            auto const done = bench.of_map("player.kick", {{"realm", realm}, {"character", "mARIA"}});
            BOOST_REQUIRE_MESSAGE(done.has_value(), (done ? "" : done.error().message));
            BOOST_TEST(done->at("id").as_int64() == static_cast<std::int64_t>(guid));
            BOOST_TEST(done->at("name").as_string() == "Maria");
            BOOST_TEST(maria.is_closed());
            BOOST_TEST(eventually([&] { return !bench.stored(version, "Maria").at("in_world").as_bool(); }));
            BOOST_TEST(bench.stored(version, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 12.5F));
            BOOST_TEST(bench.of_map("player.kick", {{"realm", realm}, {"character", "Maria"}}).error().code == "not_found"); // already
            BOOST_TEST(bella.heard());
            auto again = bench.player(version, PlayBench::account_of(version, "Maria"));
            BOOST_REQUIRE((again.enter().code == ResponseCode::AUTH_OK));
            BOOST_TEST(bench.enter(again).movement.x == PlayBench::start_x + 12.5F);
            again.leave();
            BOOST_TEST(bench.of_map("player.kick", {{"realm", realm}, {"character", std::to_string(bench.guid(version, "Bella"))}}).has_value()); // by its number
            BOOST_TEST(bella.is_closed());
        }
}

// The store is away: the client is cut all the same, and its character is written once it is back.
BOOST_AUTO_TEST_CASE(a_player_is_disconnected_without_the_store)
{
    PlayBench bench;
    auto& maria = bench.in_world(Expansion::tbc, "Maria");
    PlayBench::move(maria, 1, PlayBench::start_x + 4, 5000);
    BOOST_REQUIRE(maria.heard());
    bench.hold_the_store(true);
    BOOST_TEST(bench.of_map("player.kick", {{"realm", realm_of(Expansion::tbc)}, {"character", "Maria"}}).has_value());
    BOOST_TEST(maria.is_closed());
    bench.hold_the_store(false);
    BOOST_TEST(eventually([&] { return !bench.stored(Expansion::tbc, "Maria").at("in_world").as_bool(); }));
    BOOST_TEST(bench.stored(Expansion::tbc, "Maria").at("position").as_string() == place_of(PlayBench::start_x + 4));
}

BOOST_AUTO_TEST_SUITE_END()
