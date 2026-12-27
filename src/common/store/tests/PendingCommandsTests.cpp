// SPDX-License-Identifier: MIT
// The portable box of commands and the counters it takes its ids from: written with their cause, gone with a failed
// cause (the id too), never used again.
#include <boost/test/unit_test.hpp>

#include "WriterHelpers.h"

#include <cm/store/Counter.h>
#include <cm/store/PendingCommands.h>
#include <cm/store/Writer.h>

#include <array>
#include <future>

using namespace cm::store;
using namespace std::chrono_literals;
using cm::store::test::explain;
using cm::store::test::TempDir;

namespace
{

// A database with the portable tables of a service: counter, pending_command, and a cause table.
std::filesystem::path make_service_db(TempDir const& dir)
{
    auto const path = dir / "service.db";
    auto db = Database::open(path);
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    Model const model{.tables = {counter_table(), PendingCommands::table(), table("ban", {integer("account_id").primary_key()})},
        .indexes = {PendingCommands::index()}};
    auto const made = db->execute_script(create_sql(Engine::sqlite, model));
    BOOST_REQUIRE_MESSAGE(made.has_value(), explain(made));
    return path;
}

Database open(std::filesystem::path const& path)
{
    auto db = Database::open(path, {.create = false});
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    return std::move(*db);
}

constexpr std::array<std::uint8_t, 3> kick{0x01, 0x02, 0x03};

} // namespace

BOOST_AUTO_TEST_SUITE(pending_commands)

BOOST_AUTO_TEST_CASE(a_command_written_with_its_cause_survives_and_takes_counted_ids)
{
    TempDir dir;
    auto const path = make_service_db(dir);
    {
        auto writer = Writer::open(path);
        BOOST_REQUIRE_MESSAGE(writer.has_value(), explain(writer));
        std::array<std::promise<std::uint64_t>, 3> ids;
        for (std::int64_t account = 1; account <= 3; ++account)
        {
            Job job;
            auto id = std::make_shared<std::uint64_t>(0);
            job.body = [account, id](Database& db) -> cm::expected<void, Error> {
                if (auto const banned = db.exec("INSERT INTO ban (account_id) VALUES (?)", account); !banned)
                    return cm::unexpected(banned.error());
                auto const added = PendingCommands::add_counted(db, 700 + static_cast<std::uint64_t>(account), 0x0C01,
                    kick, 1'800'000'000);
                if (!added)
                    return cm::unexpected(added.error());
                *id = *added;
                return {};
            };
            job.done = [&ids, account, id](JobResult result) {
                ids[static_cast<std::size_t>(account - 1)].set_value(result.status ? *id : 0);
            };
            (*writer)->post(std::move(job));
        }
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            auto future = ids[i].get_future();
            BOOST_REQUIRE(future.wait_for(5s) == std::future_status::ready);
            BOOST_TEST(future.get() == i + 1); // the counter "command", from 1, in order
        }
    }
    auto db = open(path); // as after a restart
    auto const rows = PendingCommands::load(db);
    BOOST_REQUIRE_MESSAGE(rows.has_value(), explain(rows));
    BOOST_REQUIRE_EQUAL(rows->size(), 3u);
    BOOST_TEST((rows->front() == StoredCommand{1, 701, 0x0C01, {kick.begin(), kick.end()}, 1'800'000'000}));
    BOOST_TEST(last_counter(db, PendingCommands::counter_name)->value_or(0) == 3);
}

BOOST_AUTO_TEST_CASE(a_failed_cause_leaves_no_command_and_no_id)
{
    TempDir dir;
    auto const path = make_service_db(dir);
    auto db = open(path);
    {
        auto tx = db.begin();
        BOOST_REQUIRE(tx.has_value());
        BOOST_REQUIRE(PendingCommands::add_counted(db, 9, 1, kick, 1).has_value());
        tx->rollback(); // the cause failed
    }
    BOOST_TEST(PendingCommands::load(db)->empty());
    BOOST_TEST(!last_counter(db, PendingCommands::counter_name)->has_value());
    auto tx = db.begin();
    BOOST_REQUIRE(tx.has_value());
    BOOST_TEST(PendingCommands::add_counted(db, 9, 1, kick, 1).value_or(0) == 1u); // 1 was never given
    BOOST_REQUIRE(tx->commit().has_value());
}

BOOST_AUTO_TEST_CASE(ids_are_never_reused_and_a_dead_target_is_cleared)
{
    TempDir dir;
    auto const path = make_service_db(dir);
    auto db = open(path);
    auto add = [&](std::uint64_t target) {
        auto tx = db.begin();
        BOOST_REQUIRE(tx.has_value());
        auto const id = PendingCommands::add_counted(db, target, 7, kick, 1);
        BOOST_REQUIRE_MESSAGE(id.has_value(), explain(id));
        BOOST_REQUIRE(tx->commit().has_value());
        return *id;
    };
    BOOST_TEST(add(5) == 1u);
    BOOST_TEST(add(5) == 2u);
    BOOST_TEST(add(6) == 3u);
    BOOST_TEST(PendingCommands::remove(db, 3).value_or(false));
    BOOST_TEST(!PendingCommands::remove(db, 3).value_or(true));
    BOOST_TEST(add(6) == 4u); // 3 is gone, not given again
    BOOST_TEST(PendingCommands::remove_target(db, 5).value_or(0) == 2);
    auto const rows = PendingCommands::load(db);
    BOOST_REQUIRE(rows.has_value());
    BOOST_REQUIRE_EQUAL(rows->size(), 1u);
    BOOST_TEST(rows->front().id == 4u);

    // An id given by the caller is refused when taken; opcode 0 is not a command.
    auto tx = db.begin();
    BOOST_REQUIRE(tx.has_value());
    auto const taken = PendingCommands::add(db, 4, 1, 1, kick, 1);
    BOOST_REQUIRE(!taken.has_value());
    BOOST_TEST((taken.error().kind == ErrorKind::constraint));
    BOOST_TEST(!PendingCommands::add(db, 50, 1, 0, kick, 1).has_value());
    BOOST_TEST(PendingCommands::add(db, std::uint64_t{0xFFFF'FFFF'FFFF'FFFF}, 1, 1, kick, 1).has_value());
    BOOST_REQUIRE(tx->commit().has_value());
    BOOST_TEST(PendingCommands::load(db)->front().id == 0xFFFF'FFFF'FFFF'FFFFu); // the bits survive (-1 first)
}

BOOST_AUTO_TEST_CASE(removals_go_through_the_writer)
{
    TempDir dir;
    auto const path = make_service_db(dir);
    {
        auto db = open(path);
        auto tx = db.begin();
        BOOST_REQUIRE(tx.has_value());
        for (std::uint64_t target : {1u, 1u, 2u})
            BOOST_REQUIRE(PendingCommands::add_counted(db, target, 1, kick, 1).has_value());
        BOOST_REQUIRE(tx->commit().has_value());
    }
    auto writer = Writer::open(path);
    BOOST_REQUIRE(writer.has_value());
    PendingCommands::post_remove(**writer, 3);
    auto const last = PendingCommands::post_remove_target(**writer, 1);
    BOOST_REQUIRE((*writer)->wait_committed(last, 5s));
    auto db = open(path);
    BOOST_TEST(PendingCommands::load(db)->empty());
}

BOOST_AUTO_TEST_CASE(a_counter_is_taken_inside_a_transaction)
{
    TempDir dir;
    auto const path = make_service_db(dir);
    auto db = open(path);
    BOOST_TEST(!next_counter(db, "account").has_value());
    auto tx = db.begin();
    BOOST_REQUIRE(tx.has_value());
    BOOST_TEST(next_counter(db, "account").value_or(0) == 1);
    BOOST_TEST(next_counter(db, "account").value_or(0) == 2);
    BOOST_TEST(next_counter(db, "node").value_or(0) == 1);
    BOOST_REQUIRE(tx->commit().has_value());
    BOOST_TEST(last_counter(db, "account")->value_or(0) == 2);
}

BOOST_AUTO_TEST_SUITE_END()
