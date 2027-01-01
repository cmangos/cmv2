// SPDX-License-Identifier: MIT
// A database of its own on a server for a test, dropped at its end. The servers are those of CM_TEST_MYSQL
// ("mysql://user:password@host:port/") and CM_TEST_POSTGRESQL ("postgresql://user:password@host:port/"), whose accounts
// may create databases; without the variable, server_url() is empty and the tests of that engine do not run.
#pragma once

#include <cm/store/Database.h>
#include <cm/store/Tables.h>
#include <cm/test/Process.h>

#include <boost/test/framework.hpp>
#include <boost/test/tree/observer.hpp>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::test
{

[[nodiscard]] inline std::string server_url(store::Engine engine)
{
    auto const* const url = std::getenv(engine == store::Engine::postgresql ? "CM_TEST_POSTGRESQL" : "CM_TEST_MYSQL");
    return url != nullptr ? url : "";
}

class ServerDatabase
{
public:
    explicit ServerDatabase(store::Engine engine)
    {
        static std::atomic<int> counter{0};
        // With a random part: several machines may use one server at once, where two processes may have the same number.
        m_name = std::format("cm_test_{}_{}_{:08x}", process_id(), counter.fetch_add(1), std::random_device{}());
        m_url = server_url(engine) + m_name;
    }
    ~ServerDatabase()
    {
        if (m_url == m_name)
            return;
        auto where = options();
        bool const postgresql = where.engine == store::Engine::postgresql;
        if (postgresql) // a database is not dropped from inside
        {
            where.database = "postgres";
            where.administration = true;
        }
        if (auto db = store::Database::connect(where))
            (void)db->execute_script(
                "DROP DATABASE IF EXISTS \"" + m_name + "\"" + (postgresql ? " WITH (FORCE)" : ""));
    }
    ServerDatabase(ServerDatabase const&) = delete;
    ServerDatabase& operator=(ServerDatabase const&) = delete;

    [[nodiscard]] std::string const& url() const noexcept { return m_url; }
    [[nodiscard]] store::ServerOptions options() const { return store::parse_server_url(m_url).value(); }

private:
    std::string m_name;
    std::string m_url;
};

// A database with its tables, for each case of a program. They are long to make: on MySQL each table is written to the disk by itself,
// and two that are made at once wait for each other. So they are made once, by `make`, and each case has them as `make` left them: the
// same rows, the same numbers to come.
//   PostgreSQL  a copy, made by the server
//   MySQL       the one of the case before, its rows put back; one whose structure a case changed is dropped, and the next case has a new one
//
//     PreparedDatabase server{engine, "store", [](store::ServerOptions const& where) { ... }};   `what` names what is made
class PreparedDatabase
{
public:
    template <class Make> // true: it is made
    PreparedDatabase(store::Engine engine, std::string what, Make const& make) : m_what(std::move(what))
    {
        auto& waiting = pool().waiting[m_what];
        if (waiting.empty())
        {
            auto made = std::make_unique<Held>(engine);
            if (!make(made->database.options()))
                throw std::runtime_error{"the tables of " + m_what + " cannot be made"};
            made->is_kept = made->remember();
            waiting.push_back(std::move(made));
        }
        if (engine == store::Engine::postgresql)
        {
            m_copy = std::make_unique<ServerDatabase>(engine);
            copy(waiting.back()->database.options(), m_copy->options());
            return;
        }
        m_held = std::move(waiting.back());
        waiting.pop_back();
    }
    ~PreparedDatabase()
    {
        if (m_held && m_held->is_kept && m_held->clean())
            pool().waiting[m_what].push_back(std::move(m_held));
    }
    PreparedDatabase(PreparedDatabase const&) = delete;
    PreparedDatabase& operator=(PreparedDatabase const&) = delete;

    [[nodiscard]] store::ServerOptions options() const { return m_copy ? m_copy->options() : m_held->database.options(); }

private:
    static void copy(store::ServerOptions const& from, store::ServerOptions const& to)
    {
        auto where = from;
        where.database = "postgres"; // nobody may be in the one that is copied
        where.administration = true;
        auto db = store::Database::connect(where);
        if (!db)
            throw std::runtime_error{store::describe(db.error())};
        if (auto const done = db->execute_script(std::format("CREATE DATABASE \"{}\" TEMPLATE \"{}\"", to.database, from.database)); !done)
            throw std::runtime_error{store::describe(done.error())};
    }

    struct Held
    {
        explicit Held(store::Engine engine) : database(engine), rows(engine) {}

        // What it is now, to come back to.
        bool remember()
        {
            if (database.options().engine != store::Engine::mysql)
                return false;
            auto db = store::Database::connect(database.options());
            if (!db)
                return false;
            auto const its = store::structure_of(*db);
            if (!its || !read_tables(*db, tables) || !store::Database::connect(rows.options()))
                return false;
            structure = *its;
            for (auto const& [name, next] : tables)
            {
                auto const some = db->scalar_int64(std::format("SELECT COUNT(*) FROM \"{}\"", name));
                if (!some)
                    return false;
                if (some->value_or(0) == 0)
                    continue;
                if (!db->execute_script(std::format("CREATE TABLE \"{0}\".\"{1}\" AS SELECT * FROM \"{1}\"", rows.options().database, name)))
                    return false;
                with_rows.push_back(name);
            }
            return true;
        }
        // False: it is not worth keeping.
        bool clean() const
        {
            auto db = store::Database::connect(database.options());
            if (!db)
                return false;
            auto const its = store::structure_of(*db);
            Tables now;
            if (!its || *its != structure || !read_tables(*db, now) || now.size() != tables.size())
                return false;
            std::string script = "SET FOREIGN_KEY_CHECKS = 0; START TRANSACTION;";
            for (auto const& [name, next] : tables)
                script += std::format("DELETE FROM \"{}\";", name);
            for (auto const& name : with_rows)
                script += std::format("INSERT INTO \"{1}\" SELECT * FROM \"{0}\".\"{1}\";", rows.options().database, name);
            script += "COMMIT;";
            for (auto const& [name, next] : tables)
            {
                auto const at = now.find(name);
                if (at == now.end())
                    return false;
                if (at->second != next)
                    script += std::format("ALTER TABLE \"{}\" AUTO_INCREMENT = {};", name, next);
            }
            Tables after;
            return db->execute_script(script) && read_tables(*db, after) && after == tables;
        }

        using Tables = std::map<std::string, std::int64_t>; // and the next number each gives; 0: it gives none
        static bool read_tables(store::Database& db, Tables& to)
        {
            // MySQL 8 keeps these numbers for a day unless told otherwise; MariaDB has no such cache, and refuses the variable.
            (void)db.execute_script("SET SESSION information_schema_stats_expiry = 0");
            auto rows_of = db.query("SELECT table_name, auto_increment FROM information_schema.tables WHERE table_schema = DATABASE()");
            if (!rows_of)
                return false;
            for (;;)
            {
                auto const row = rows_of->next();
                if (!row)
                    return false;
                if (!*row)
                    return true;
                to[rows_of->text(0)] = rows_of->optional_int64(1).value_or(0);
            }
        }

        ServerDatabase database;
        ServerDatabase rows; // the rows it had
        bool is_kept = false; // worth cleaning
        std::string structure;
        Tables tables;
        std::vector<std::string> with_rows;
    };
    // Those that no case has now: dropped after the last one, while the library that speaks to the server is still there.
    struct Pool : boost::unit_test::test_observer
    {
        Pool() { boost::unit_test::framework::register_observer(*this); }
        void test_finish() override { waiting.clear(); }
        std::map<std::string, std::vector<std::unique_ptr<Held>>> waiting;
    };
    static Pool& pool()
    {
        static Pool all;
        return all;
    }

    std::string m_what;
    std::unique_ptr<Held> m_held;           // MySQL
    std::unique_ptr<ServerDatabase> m_copy; // PostgreSQL
};

} // namespace cm::test
