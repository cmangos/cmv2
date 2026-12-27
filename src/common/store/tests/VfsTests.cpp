// SPDX-License-Identifier: MIT
// The store's VFS: measured syncs, and the faults tests inject.
#include <boost/test/unit_test.hpp>

#include "TempDir.h"

#include <cm/store/Database.h>
#include <cm/store/Vfs.h>

#include <chrono>

using namespace cm::store;
using cm::store::test::explain;
using cm::store::test::TempDir;

namespace
{

Database open_measured(std::filesystem::path const& path)
{
    OpenOptions options;
    options.vfs = vfs::install();
    BOOST_REQUIRE(options.vfs != nullptr);
    auto db = Database::open(path, options);
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    return std::move(*db);
}

// Clears the faults whatever the test's outcome.
struct FaultGuard
{
    FaultGuard() = default;
    FaultGuard(FaultGuard const&) = delete;
    FaultGuard& operator=(FaultGuard const&) = delete;
    ~FaultGuard() { vfs::clear_faults(); }
};

} // namespace

BOOST_AUTO_TEST_SUITE(store_vfs)

BOOST_AUTO_TEST_CASE(syncs_and_writes_are_counted)
{
    TempDir dir;
    auto db = open_measured(dir / "m.db");
    BOOST_REQUIRE(db.execute_script("CREATE TABLE t (v INTEGER)").has_value());
    auto const before = vfs::stats_of(db);
    BOOST_TEST(before.measured);
    BOOST_REQUIRE(db.exec("INSERT INTO t VALUES (?1)", 7).has_value());
    auto const after = vfs::stats_of(db);
    BOOST_TEST(after.wal.syncs > before.wal.syncs); // synchronous = FULL: the WAL is synced at commit
    BOOST_TEST(after.wal.bytes_written > before.wal.bytes_written);
    BOOST_TEST(db.scalar_int64("PRAGMA synchronous")->value_or(-1) == 2);

    auto plain = Database::open(dir / "plain.db");
    BOOST_REQUIRE(plain.has_value());
    BOOST_TEST(!vfs::stats_of(*plain).measured);
}

BOOST_AUTO_TEST_CASE(a_failing_write_is_an_io_error_and_clears)
{
    TempDir dir;
    FaultGuard guard;
    auto db = open_measured(dir / "f.db");
    BOOST_REQUIRE(db.execute_script("CREATE TABLE t (v INTEGER)").has_value());
    vfs::set_faults({.fail_write = true}, dir.path());
    auto const failed = db.exec("INSERT INTO t VALUES (1)");
    BOOST_REQUIRE(!failed.has_value());
    BOOST_TEST((failed.error().kind == ErrorKind::io));
    vfs::clear_faults();
    auto const ok = db.exec("INSERT INTO t VALUES (2)");
    BOOST_TEST_REQUIRE(ok.has_value(), explain(ok));
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM t")->value_or(-1) == 1);
}

BOOST_AUTO_TEST_CASE(a_full_disk_refuses_growth_and_faults_stay_in_their_scope)
{
    TempDir dir;
    TempDir other;
    FaultGuard guard;
    auto db = open_measured(dir / "full.db");
    auto spared = open_measured(other / "spared.db");
    BOOST_REQUIRE(db.execute_script("CREATE TABLE t (v BLOB)").has_value());
    BOOST_REQUIRE(spared.execute_script("CREATE TABLE t (v BLOB)").has_value());
    vfs::set_faults({.disk_full = true}, dir.path());
    std::vector<std::uint8_t> const big(20000, 0x5A);
    auto const failed = db.exec("INSERT INTO t VALUES (?1)", big);
    BOOST_REQUIRE(!failed.has_value());
    BOOST_TEST((failed.error().kind == ErrorKind::io));
    BOOST_TEST((failed.error().sqlite_code & 0xFF) == 13); // SQLITE_FULL
    auto const elsewhere = spared.exec("INSERT INTO t VALUES (?1)", big);
    BOOST_TEST(elsewhere.has_value(), explain(elsewhere));
}

BOOST_AUTO_TEST_CASE(a_slow_sync_delays_the_commit)
{
    TempDir dir;
    FaultGuard guard;
    auto db = open_measured(dir / "slow.db");
    BOOST_REQUIRE(db.execute_script("CREATE TABLE t (v INTEGER)").has_value());
    vfs::set_faults({.sync_delay = std::chrono::milliseconds(300)}, dir.path());
    auto const start = std::chrono::steady_clock::now();
    BOOST_REQUIRE(db.exec("INSERT INTO t VALUES (1)").has_value());
    auto const took = std::chrono::steady_clock::now() - start;
    BOOST_TEST((took >= std::chrono::milliseconds(300)));
    BOOST_TEST(vfs::stats_of(db).wal.sync_max_ns >= 300'000'000U);
}

BOOST_AUTO_TEST_CASE(a_failing_sync_fails_the_commit)
{
    TempDir dir;
    FaultGuard guard;
    auto db = open_measured(dir / "sync.db");
    BOOST_REQUIRE(db.execute_script("CREATE TABLE t (v INTEGER)").has_value());
    vfs::set_faults({.fail_sync = true}, dir.path());
    auto const failed = db.exec("INSERT INTO t VALUES (1)");
    BOOST_REQUIRE(!failed.has_value());
    BOOST_TEST((failed.error().kind == ErrorKind::io));
    vfs::clear_faults();
    BOOST_TEST(db.exec("INSERT INTO t VALUES (2)").has_value());
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM t")->value_or(-1) == 1);
}

BOOST_AUTO_TEST_CASE(page_size_is_set_before_the_wal)
{
    TempDir dir;
    auto db = Database::open(dir / "p.db", {.page_size = 1024});
    BOOST_REQUIRE_MESSAGE(db.has_value(), explain(db));
    BOOST_REQUIRE(db->execute_script("CREATE TABLE t (v INTEGER)").has_value());
    BOOST_TEST(db->scalar_int64("PRAGMA page_size")->value_or(0) == 1024);
    db = Database::open(dir / "p.db", {.page_size = 8192}); // an existing database keeps its size
    BOOST_REQUIRE(db.has_value());
    BOOST_TEST(db->scalar_int64("PRAGMA page_size")->value_or(0) == 1024);
    BOOST_TEST(!Database::open(dir / "q.db", {.page_size = 1000}).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
