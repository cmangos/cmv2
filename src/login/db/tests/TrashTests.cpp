// SPDX-License-Identifier: MIT
// The trash of the accounts, in the tables: put there, taken back, marked, erased.
#include <boost/test/unit_test.hpp>

#include "TestData.h"
#include "login/db/Accounts.h"
#include "login/db/Database.h"
#include "login/db/Trash.h"

#include <cm/store/Migrations.h>
#include <cm/store/Tables.h>

#include <array>
#include <set>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::login;
using namespace cm::login::test;

namespace
{

constexpr std::int64_t now = data_epoch;

struct Filled
{
    TestDatabase place;
    store::Database& db = *place;

    Filled() { BOOST_REQUIRE(fill_accounts_and_realms(db).has_value()); }
    std::int64_t number(std::string_view sql) { return db.scalar_int64(sql).value().value_or(-1); }
    bool hidden(std::string_view name)
    {
        StoredAccounts accounts{db};
        auto const found = accounts.find_account(name, now);
        BOOST_REQUIRE(found.has_value());
        BOOST_REQUIRE(found->has_value());
        return (*found)->deleted;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(trash)

BOOST_FIXTURE_TEST_CASE(put_there_and_taken_back, Filled)
{
    BOOST_TEST(!hidden("PLAYER"));
    BOOST_REQUIRE(db::put_in_trash(db, player_id, now).has_value());
    BOOST_TEST(hidden("PLAYER"));
    BOOST_REQUIRE(db::put_in_trash(db, player_id, now + 50).has_value()); // the first day counts
    BOOST_TEST(number("SELECT deleted_at FROM account WHERE account_id = 1") == now);
    BOOST_TEST(!db::erase_account(db, player_id).value()); // not marked: it stays
    BOOST_REQUIRE(db::take_from_trash(db, player_id).has_value());
    BOOST_TEST(!hidden("PLAYER"));
    BOOST_REQUIRE(db::mark_to_erase(db, player_id, now).has_value());
    BOOST_REQUIRE(db::take_from_trash(db, player_id).has_value()); // too late
    BOOST_TEST(hidden("PLAYER"));
}

BOOST_FIXTURE_TEST_CASE(the_old_ones_and_the_marked_ones_leave, Filled)
{
    BOOST_REQUIRE(db::put_in_trash(db, player_id, now - 10).has_value());
    BOOST_REQUIRE(db::put_in_trash(db, totp_id, now - 9).has_value());
    BOOST_REQUIRE(db::mark_to_erase(db, gm_id, now).has_value());
    using All = std::vector<db::Leaving>;
    BOOST_TEST((db::leaving(db, now - 10).value() == All{{player_id, "PLAYER", false}, {gm_id, "GM", true}}));
    BOOST_TEST(db::mark_old_ones(db, now - 10).value() == 1);
    BOOST_TEST(db::mark_old_ones(db, now - 10).value() == 0);
    BOOST_TEST((db::leaving(db, now - 10).value() == All{{player_id, "PLAYER", true}, {gm_id, "GM", true}}));
    BOOST_TEST((db::leaving(db, now - 9).value().size() == 3U));
}

// Every table that says something of an account goes with it, those that come later too: whatever refers to it cascades.
BOOST_FIXTURE_TEST_CASE(nothing_of_it_is_left, Filled)
{
    BOOST_REQUIRE(db::add_logon(db, player_id, "1.2.3.4", 5).has_value());
    BOOST_REQUIRE(db::add_account_ban(db, player_id, 5, std::nullopt, "", "").has_value());
    auto const model = store::model_of(db::schema());
    BOOST_REQUIRE(model.has_value());
    std::vector<std::string> tables;
    std::set<std::string> const known{"setting", "secret", "account", "account_ban", "ip_ban", "account_logon", "realm", "realm_build", "rule", "rule_change",
        "experience", "class_level", "race_bonus", "start_place", "start_stat", "start_button", "quest_experience", "quest_money", "spell_power", "weather", "flight_mount", "flight_junction", "ship", "explore_experience", "spell_companion", "form_look", "form_colour", "form_spell", "control_break", "class_avoidance", "body"};
    for (auto const& table : model->tables)
    {
        BOOST_TEST(known.contains(table.name), table.name << ": does it say something of an account? Then it goes with it");
        if (auto const* column = table.column("account_id"); column != nullptr && table.name != "account")
        {
            BOOST_REQUIRE(column->reference.has_value());
            BOOST_TEST((column->reference->on_delete == store::OnDelete::cascade));
            tables.push_back(table.name);
        }
    }
    BOOST_TEST(tables.size() == 2U);
    for (auto const& table : tables)
        BOOST_TEST(number("SELECT count(*) FROM " + table + " WHERE account_id = 1") > 0, table);
    BOOST_REQUIRE(db::mark_to_erase(db, player_id, now).has_value());
    BOOST_TEST(db::erase_account(db, player_id).value());
    BOOST_TEST(!db::erase_account(db, player_id).value());
    for (auto const& table : tables)
        BOOST_TEST(number("SELECT count(*) FROM " + table + " WHERE account_id = 1") == 0, table);
}

BOOST_AUTO_TEST_SUITE_END()
