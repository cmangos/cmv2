// SPDX-License-Identifier: MIT
// The character screen, on SQLite or on the server of CM_TEST_ENGINE.
#include "vault/db/Screen.h"

#include "vault/db/Database.h"
#include "vault/db/Guilds.h"
#include "vault/db/OwnRows.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <memory>
#include <string>

using namespace cm;
using namespace cm::vault;
namespace msg = cm::link::msg;
namespace gen = cm::link::msg::gen;

namespace
{

constexpr std::int64_t now = 1'800'000'000;

struct Screen
{
    cm::test::TempDir dir{"cm_vault_db"};
    std::unique_ptr<cm::test::PreparedDatabase> server;
    std::unique_ptr<store::Database> db;
    News news;
    CreationRules rules{.naming = {}, .per_realm = 3};

    Screen()
    {
        store::Place place = dir / "store.db";
        if (auto const* const name = std::getenv("CM_TEST_ENGINE"); name != nullptr && std::string_view{name} != "sqlite")
        {
            server = std::make_unique<cm::test::PreparedDatabase>(std::string_view{name} == "mysql" ? store::Engine::mysql : store::Engine::postgresql, "store",
                [](store::ServerOptions const& where) { return open_database(where, "test", now).has_value(); });
            place = server->options();
        }
        auto opened = open_database(place, "test", now);
        BOOST_REQUIRE_MESSAGE(opened, (opened ? "" : store::describe(opened.error())));
        db = std::make_unique<store::Database>(std::move(opened->db));
        for (std::int64_t const realm : {1, 2})
            BOOST_REQUIRE(put_realm(*db, {realm, link::Expansion::wotlk, {}}).value());
    }

    static msg::CharacterCreate wanted(std::string name, std::uint32_t account = 7)
    {
        msg::CharacterCreate out;
        out.account = account;
        out.name = std::move(name);
        out.race = 3;
        out.class_id = 6;
        out.gender = 1;
        out.appearance = {1, 2, 3, 4, 5};
        out.level = 55;
        out.start = {.map = 609, .instance = 0, .zone = 4298, .x = 2355.84F, .y = -5664.77F, .z = 426.03F, .orientation = 3.5F};
        return out;
    }
    msg::CharacterCreated create(msg::CharacterCreate const& one, std::int64_t at = now) { return create_at_screen(*db, one, rules, at).value(); }
    std::uint32_t made(std::string const& name)
    {
        auto const done = create(wanted(name));
        BOOST_REQUIRE((done.result == msg::CreateResult::ok));
        return done.character;
    }
    msg::DeleteResult remove(std::uint32_t character, std::uint32_t account = 7, std::uint8_t realm = 1)
    {
        return delete_at_screen(*db, news, {.key = 1, .session = 1, .realm = realm, .account = account, .character = character}, now)->result;
    }
    msg::CharacterRenamed rename(std::uint32_t character, std::string name, std::uint32_t account = 7, std::uint8_t realm = 1)
    {
        return rename_at_screen(*db, news, {.key = 1, .session = 1, .realm = realm, .account = account, .character = character, .name = std::move(name), .declined_names = {}}, rules.naming).value();
    }
    std::vector<msg::CharacterSummary> all() { return screen_of(*db, 1, 7).value(); }
};

} // namespace

BOOST_AUTO_TEST_SUITE(screen)

BOOST_FIXTURE_TEST_CASE(a_new_character_is_shown_as_it_was_made, Screen)
{
    auto const id = made("maria");
    auto const list = all();
    BOOST_REQUIRE(list.size() == 1U);
    auto const& one = list.front();
    BOOST_TEST(one.identity.guid == id);
    BOOST_TEST(one.identity.name == "Maria");
    BOOST_TEST(one.identity.race == 3);
    BOOST_TEST(one.identity.class_id == 6);
    BOOST_TEST(one.identity.gender == 1);
    BOOST_TEST((one.identity.appearance == msg::Appearance{1, 2, 3, 4, 5}));
    BOOST_TEST(one.level == 55);
    BOOST_TEST((one.position == wanted("").start));
    BOOST_TEST(one.at_login == msg::at_login::initialise);
    BOOST_TEST(screen_of(*db, 2, 7).value().empty());
    BOOST_TEST(screen_of(*db, 1, 8).value().empty());
}

// The relay asks again when it does not know what became of the first time.
BOOST_FIXTURE_TEST_CASE(a_creation_asked_again_is_the_same_character, Screen)
{
    auto const id = made("Maria");
    auto again = create(wanted("mARIA"), now + same_creation_s);
    BOOST_TEST((again.result == msg::CreateResult::ok));
    BOOST_TEST(again.character == id);
    BOOST_TEST(all().size() == 1U);
    // But not later, nor another look, nor for another account, nor once it was played.
    BOOST_TEST((create(wanted("Maria"), now + same_creation_s + 1).result == msg::CreateResult::name_taken));
    auto other = wanted("Maria");
    other.appearance.face = 9;
    BOOST_TEST((create(other).result == msg::CreateResult::name_taken));
    BOOST_TEST((create(wanted("Maria", 8)).result == msg::CreateResult::name_taken));
    BOOST_REQUIRE(db->exec("UPDATE character_progress SET played_total = 1 WHERE character_id = ?", std::int64_t{id}).has_value());
    BOOST_TEST((create(wanted("Maria")).result == msg::CreateResult::name_taken));
    BOOST_TEST(all().front().at_login == 0U);
    BOOST_TEST(all().size() == 1U);
}

BOOST_FIXTURE_TEST_CASE(why_a_creation_is_refused, Screen)
{
    BOOST_REQUIRE(reserve_name(*db, 1, "Admin", now).value());
    BOOST_TEST((create(wanted("Admin")).result == msg::CreateResult::name_reserved));
    auto const wrong = create(wanted("M4ria"));
    BOOST_TEST((wrong.result == msg::CreateResult::name_invalid));
    BOOST_TEST((wrong.name_problem == msg::NameProblem::invalid_character));
    for (auto const* const name : {"Aa", "Bb", "Cc"})
        made(name);
    BOOST_TEST((create(wanted("Dd")).result == msg::CreateResult::realm_limit));
    auto elsewhere = wanted("Dd");
    elsewhere.realm = 9;
    BOOST_TEST((create(elsewhere).result == msg::CreateResult::unavailable));
}

BOOST_FIXTURE_TEST_CASE(only_its_own_player_deletes_it, Screen)
{
    auto const id = made("Maria");
    BOOST_TEST((remove(id, 8) == msg::DeleteResult::not_yours));
    BOOST_TEST((remove(id, 7, 2) == msg::DeleteResult::not_found));
    BOOST_TEST((remove(id + 1) == msg::DeleteResult::not_found));
    BOOST_TEST(all().size() == 1U);
    BOOST_TEST((remove(id) == msg::DeleteResult::ok));
    BOOST_TEST(all().empty());
    BOOST_TEST((remove(id) == msg::DeleteResult::ok)); // asked again: it is so
    BOOST_TEST((remove(id, 8) == msg::DeleteResult::not_yours));
}

BOOST_FIXTURE_TEST_CASE(a_name_is_changed_when_it_was_asked_for, Screen)
{
    auto const id = made("Maria");
    made("Kira");
    BOOST_TEST((rename(id, "Zoe").result == msg::RenameResult::not_allowed));
    BOOST_TEST(ask_for_a_name(*db, 1, id).value());
    BOOST_TEST(!ask_for_a_name(*db, 1, id).value()); // already
    BOOST_TEST((ask_for_a_name(*db, 2, id).error().why == Refusal::Why::not_found));
    BOOST_TEST((all().front().at_login & msg::at_login::rename) != 0U);
    BOOST_TEST((rename(id, "Zoe", 8).result == msg::RenameResult::not_yours));
    BOOST_TEST((rename(id, "Zoe", 7, 2).result == msg::RenameResult::not_found));
    BOOST_TEST((rename(id, "Kira").result == msg::RenameResult::name_taken));
    BOOST_TEST((rename(id, "maria").result == msg::RenameResult::name_taken)); // another one was asked for
    BOOST_TEST((rename(id, "Z").name_problem == msg::NameProblem::too_short));
    BOOST_TEST((all().front().at_login & msg::at_login::rename) != 0U);
    auto const done = rename(id, "zOE");
    BOOST_TEST((done.result == msg::RenameResult::ok));
    BOOST_TEST(done.name == "Zoe");
    BOOST_TEST((all().front().at_login & msg::at_login::rename) == 0U);
    BOOST_TEST((rename(id, "Zoe") == done)); // asked again: it is so
    BOOST_TEST((rename(id, "Lea").result == msg::RenameResult::not_allowed));
    BOOST_TEST((create(wanted("Maria", 8)).result == msg::CreateResult::ok)); // free
    BOOST_REQUIRE(ask_for_a_name(*db, 1, id).value());
    BOOST_TEST((remove(id) == msg::DeleteResult::ok));
    BOOST_TEST((rename(id, "Lea").result == msg::RenameResult::not_found));
    BOOST_TEST((ask_for_a_name(*db, 1, id).error().why == Refusal::Why::not_found));
}

// What its map wrote of it, each with its own.
BOOST_FIXTURE_TEST_CASE(they_are_shown_dressed, Screen)
{
    auto const maria = create(wanted("Maria")).character;
    auto const naked = create(wanted("Zoe")).character;
    auto const bob = create(wanted("Bob")).character;
    gen::CharacterRows hers;
    hers.character_place.emplace();
    hers.character_progress.emplace();
    hers.character_sheet.emplace().helm_hidden = true;
    hers.character_outfit = {{.equip_slot = 0, .display_id = 15288, .inventory_type = 1, .enchant_visual = 0},
        {.equip_slot = 15, .display_id = 70000, .inventory_type = 17, .enchant_visual = 3789}, {.equip_slot = 300, .display_id = 1, .inventory_type = 1}};
    gen::CharacterRows his = hers;
    his.character_sheet->helm_hidden = false;
    his.character_sheet->cloak_hidden = true;
    his.character_outfit = {{.equip_slot = 4, .display_id = 7, .inventory_type = 5, .enchant_visual = 0}};
    BOOST_REQUIRE(write_own_rows(*db, maria, hers).has_value());
    BOOST_REQUIRE(write_own_rows(*db, bob, his).has_value());

    auto const shown = all();
    BOOST_REQUIRE(shown.size() == 3U);
    BOOST_TEST(shown[0].identity.guid == maria);
    BOOST_TEST((shown[0].outfit == std::vector<msg::OutfitSlot>{{0, 15288, 1, 0}, {15, 70000, 17, 3789}})); // no screen has a place 300
    BOOST_TEST(shown[0].display_flags == msg::display::hide_helm);
    BOOST_TEST(shown[1].identity.guid == naked);
    BOOST_TEST(shown[1].outfit.empty());
    BOOST_TEST(shown[1].display_flags == 0U);
    BOOST_TEST((shown[2].outfit == std::vector<msg::OutfitSlot>{{4, 7, 5, 0}}));
    BOOST_TEST(shown[2].display_flags == msg::display::hide_cloak);
}

BOOST_FIXTURE_TEST_CASE(a_ghost_and_the_guild_of_each, Screen)
{
    auto const maria = made("Maria");
    auto const zoe = made("Zoe");
    auto const bob = made("Bob");
    gen::CharacterRows dead;
    dead.character_place.emplace();
    dead.character_progress.emplace();
    dead.character_sheet.emplace().helm_hidden = true;
    dead.character_corpse = gen::CharacterCorpseRow{.corpse_id = 5, .map_id = 0, .instance_id = {}, .pos_x = 1, .pos_y = 2, .pos_z = 3, .orientation = 0, .corpse_type = 1, .phase_mask = 1, .created_at = now};
    BOOST_REQUIRE(write_own_rows(*db, maria, dead).has_value());
    auto const guild = create_guild(*db, news, 1, "Tea Drinkers", bob, now);
    BOOST_REQUIRE((guild && guild->result == GuildMade::made));

    auto shown = all();
    BOOST_REQUIRE(shown.size() == 3U);
    BOOST_TEST(shown[0].display_flags == (msg::display::hide_helm | msg::display::ghost));
    BOOST_TEST(shown[0].guild == 0U);
    BOOST_TEST(shown[1].identity.guid == zoe);
    BOOST_TEST(shown[1].display_flags == 0U);
    BOOST_TEST(shown[1].guild == 0U);
    BOOST_TEST(shown[2].display_flags == 0U);
    BOOST_TEST(shown[2].guild == guild->guild);

    dead.character_corpse.reset(); // it lives again
    BOOST_REQUIRE(write_own_rows(*db, maria, dead).has_value());
    BOOST_TEST(all()[0].display_flags == msg::display::hide_helm);
}

BOOST_AUTO_TEST_SUITE_END()
