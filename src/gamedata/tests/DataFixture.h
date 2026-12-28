// SPDX-License-Identifier: MIT
// A client.db as cm_extract makes it, from clients whose tables are empty, and the rows a test puts in it.
#pragma once

#include "extract/db/Database.h"
#include "extract/db/tests/TableFixture.h"
#include "extract/manifest/Manifest.h"
#include "gamedata/ClientData.h"

#include <cm/store/Database.h>
#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace cm::gamedata::test
{

namespace fs = std::filesystem;
using link::Expansion;

inline constexpr auto versions = {Expansion::classic, Expansion::tbc, Expansion::wotlk};

inline std::int64_t mask_of(Expansion version)
{
    return std::int64_t{1} << static_cast<unsigned>(version);
}

using Value = std::variant<std::int64_t, double, std::string, std::nullptr_t>;
using Values = std::map<std::string, Value>;

inline void write_manifest(fs::path const& root, Expansion version, std::uint32_t format = extract::parts::database.format)
{
    extract::Manifest manifest;
    manifest.part = extract::parts::database.name;
    manifest.format = format;
    manifest.version = link::to_string(version);
    auto const path = extract::manifest_path(root, version, extract::parts::database);
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << extract::to_text(manifest);
}

// The three versions in English, with no row but one zone. Made once: a test has its copy.
inline fs::path const& empty_database()
{
    static cm::test::TempDir const root{"cm_gamedata"};
    static bool const made = [] {
        for (auto const version : versions)
        {
            auto client = extract::db::test::made_client(version, "enUS", 0, "a", 0);
            auto const zones = std::ranges::find(extract::db::tables(), "AreaTable", &extract::db::TableSpec::file);
            client.table("AreaTable", extract::db::test::made(*zones, version, 1, 0, "a")); // the language of 1.12.1
            cm::test::TempDir const dir{"cm_gamedata"};
            client.write(dir);
            auto const files = extract::ClientFiles::open(dir);
            BOOST_TEST_REQUIRE(files.has_value(), (files ? "" : files.error()));
            auto const done = extract::make_database({*files, root / "unused", root, 1, [](std::string const&) {},
                                                      [] { return false; }, [](std::string const&) {}});
            BOOST_TEST_REQUIRE(done.has_value(), (done ? "" : done.error()));
            write_manifest(root, version);
        }
        return true;
    }();
    BOOST_TEST_REQUIRE(made);
    return root;
}

class Data
{
public:
    Data() { fs::copy(empty_database(), root(), fs::copy_options::recursive); }

    [[nodiscard]] fs::path root() const { return m_root; }
    [[nodiscard]] fs::path file() const { return m_root / "client.db"; }

    void sql(std::string const& text) const
    {
        auto db = opened();
        auto const done = db.execute_script(text);
        BOOST_TEST_REQUIRE(done.has_value(), (done ? "" : text + ": " + store::describe(done.error())));
    }

    // Rows as cm_extract would have written them: what is not given is 0, empty, or null where it may be.
    void add(std::string const& table, Expansion version, std::vector<Values> const& rows, std::string const& locale = "") const
    {
        auto db = opened();
        auto const name = table + (locale.empty() ? "" : "_locale");
        std::vector<std::pair<std::string, Value>> all;
        {
            auto columns = db.query("SELECT name, type, \"notnull\" FROM pragma_table_info(?)", name);
            BOOST_TEST_REQUIRE(columns.has_value());
            while (columns->next().value())
            {
                Value none = nullptr;
                if (columns->int64(2) != 0)
                    none = columns->text(1) == "TEXT" ? Value{std::string{}} : Value{std::int64_t{0}};
                all.emplace_back(columns->text(0), std::move(none));
            }
        }
        BOOST_TEST_REQUIRE(!all.empty(), name);
        auto transaction = db.begin();
        for (auto const& row : rows)
        {
            std::string names;
            std::string marks;
            for (auto const& [column, _] : all)
            {
                names += (names.empty() ? "\"" : ", \"") + column + "\"";
                marks += marks.empty() ? "?" : ", ?";
            }
            auto insert = db.prepare("INSERT INTO \"" + name + "\" (" + names + ") VALUES (" + marks + ")");
            BOOST_TEST_REQUIRE(insert.has_value());
            std::size_t known = 0;
            for (int at = 0; auto const& [column, none] : all)
            {
                auto const given = row.find(column);
                known += given == row.end() ? 0 : 1;
                auto const value = column == "expansion_mask" ? Value{mask_of(version)}
                                   : column == "locale"       ? Value{locale}
                                   : given == row.end()       ? none
                                                              : given->second;
                ++at;
                BOOST_TEST_REQUIRE(std::visit([&](auto const& v) { return insert->bind_value(at, v).has_value(); }, value));
            }
            BOOST_TEST_REQUIRE(known == row.size(), name + " has not all these columns");
            auto const done = insert->run();
            BOOST_TEST_REQUIRE(done.has_value(), (done ? "" : store::describe(done.error())));
        }
        BOOST_TEST_REQUIRE(transaction->commit().has_value());
        if (!locale.empty())
            BOOST_TEST_REQUIRE(db.upsert("meta_locale_index", "locale, expansion_mask", "slot, slot_count, client_build, gives_tables",
                                         locale, mask_of(version), 0, 0, 0, 0)
                                   .has_value());
        BOOST_TEST_REQUIRE(db.exec("INSERT INTO meta_table_info SELECT ?1, ?2, ?3, '', '', '', '', count(*), '' FROM \"" + name +
                                       "\" WHERE expansion_mask = ?2" + (locale.empty() ? "" : " AND locale = ?3") +
                                       " ON CONFLICT DO UPDATE SET row_count = excluded.row_count",
                                   name, mask_of(version), locale)
                               .has_value());
    }

    [[nodiscard]] cm::expected<ClientData, std::string> open(Expansion version, std::string_view language = "enUS") const
    {
        return ClientData::open(root(), version, language);
    }
    template <class Row>
    [[nodiscard]] Table<Row> read(Expansion version, std::string_view language = "enUS") const
    {
        auto client = open(version, language);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto table = client->template read<Row>();
        BOOST_TEST_REQUIRE(table.has_value(), (table ? "" : table.error()));
        return std::move(*table);
    }
    // Why the table is not read.
    template <class Row>
    [[nodiscard]] std::string refused(Expansion version) const
    {
        auto client = open(version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const table = client->template read<Row>();
        BOOST_TEST_REQUIRE(!table.has_value());
        return table.error();
    }

private:
    [[nodiscard]] store::Database opened() const
    {
        auto db = store::Database::open(file(), {.create = false});
        BOOST_TEST_REQUIRE(db.has_value(), (db ? "" : store::describe(db.error())));
        return std::move(*db);
    }

    cm::test::TempDir m_root{"cm_gamedata"};
};

inline void says(std::string const& text, std::string const& what)
{
    BOOST_TEST(text.contains(what), "\"" + text + "\" does not say \"" + what + "\"");
}

} // namespace cm::gamedata::test
