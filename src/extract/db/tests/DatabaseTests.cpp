// SPDX-License-Identifier: MIT
#include "TableFixture.h"

#include "extract/db/Database.h"
#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>
#include <cm/store/Database.h>
#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::db;
using namespace cm::extract::db::test;

BOOST_AUTO_TEST_SUITE(client_database)

namespace
{

constexpr auto classic = link::Expansion::classic;
constexpr auto tbc = link::Expansion::tbc;
constexpr auto wotlk = link::Expansion::wotlk;

struct Run
{
    PartResult result;
    std::vector<std::string> notes;
};

struct Shared
{
    cm::test::TempDir dir{"cm_extract"};
    std::filesystem::path file = dir / "shared" / "client.db";

    Run make(Client const& client, std::function<bool()> stop = [] { return false; }) const
    {
        cm::test::TempDir const root{"cm_extract"};
        client.write(root);
        auto const files = ClientFiles::open(root);
        BOOST_TEST_REQUIRE(files.has_value(), (files ? "" : files.error()));
        std::vector<std::string> notes;
        PartContext const context{*files, dir / "made", dir / "shared", 1, [](std::string const&) {}, std::move(stop),
                                  [&](std::string note) { notes.push_back(std::move(note)); }};
        auto result = make_database(context);
        return {std::move(result), std::move(notes)};
    }
    void made(Client const& client) const
    {
        auto const run = make(client);
        BOOST_TEST_REQUIRE(run.result.has_value(), (run.result ? "" : run.result.error()));
        BOOST_TEST(run.result->empty());
        BOOST_TEST(run.notes.empty());
    }
};

store::Database opened(std::filesystem::path const& file)
{
    auto db = store::Database::open(file, {.create = false});
    BOOST_TEST_REQUIRE(db.has_value(), (db ? "" : store::describe(db.error())));
    return std::move(*db);
}

// The first column of the first row, as text; none for NULL or no row.
std::optional<std::string> one(store::Database& db, std::string const& sql)
{
    auto rows = db.query(sql);
    BOOST_TEST_REQUIRE(rows.has_value(), (rows ? "" : store::describe(rows.error())));
    if (!rows->next().value() || rows->is_null(0))
        return std::nullopt;
    return rows->kind(0) == store::ColumnKind::real ? std::to_string(rows->real(0)) : rows->text(0);
}

// Everything the database holds of a version: that of `mark`, `rows` rows; of a language if given, else what has none.
void holds(store::Database& db, link::Expansion expansion, std::optional<std::string> const& locale, std::string const& mark,
           std::uint32_t rows = 3)
{
    auto const v = static_cast<std::size_t>(expansion);
    for (auto const& spec : tables())
    {
        if (locale && !spec.has_texts())
            continue;
        auto const table = spec.table(locale.has_value());
        auto const where = " FROM \"" + table + "\" WHERE expansion_mask = " + std::to_string(1U << v) +
                           (locale ? " AND locale = '" + *locale + "'" : "");
        bool const has = spec.size[v] != none;
        BOOST_TEST(one(db, "SELECT COUNT(*)" + where).value() == std::to_string(has ? rows : 0));
        for (std::uint32_t id = 1; has && id <= rows; ++id)
            for (auto const& column : columns_of(spec, locale.has_value()))
                BOOST_TEST_CONTEXT(table << "." << column.name << ", row " << id << ", version " << v)
                {
                    auto const row = where + " AND ID = " + std::to_string(spec.ids == Ids::in_file ? id : id - 1);
                    auto const expected = column.at[v] == none ? "NULL" : value_of(column, expansion, id, mark);
                    BOOST_TEST(one(db, "SELECT \"" + column.name + "\"" + row).value_or("NULL") == expected);
                }
    }
}

} // namespace

BOOST_AUTO_TEST_CASE(every_column_of_the_three_versions)
{
    Shared const shared;
    shared.made(made_client(classic, "enUS", 0, "a"));
    shared.made(made_client(tbc, "enUS", 0, "b", 2));
    shared.made(made_client(wotlk, "frFR", 2, "c", 4));
    auto db = opened(shared.file);
    holds(db, classic, std::nullopt, "a");
    holds(db, classic, "enUS", "a");
    holds(db, tbc, std::nullopt, "b", 2);
    holds(db, tbc, "enUS", "b", 2);
    holds(db, wotlk, std::nullopt, "c", 4);
    holds(db, wotlk, "frFR", "c", 4);
    BOOST_TEST(one(db, "SELECT group_concat(expansion_mask || locale || slot || ' ' || slot_count || ' ' || client_build || gives_tables, "
                       "', ') FROM (SELECT * FROM meta_locale_index ORDER BY expansion_mask)")
                   .value() == "1enUS0 9 58751, 2enUS0 17 86061, 4frFR2 17 123401");
    BOOST_TEST(one(db, "SELECT group_concat(expansion_mask || code || client_build, ' ') FROM meta_expansion").value() ==
               "1vanilla5875 2tbc8606 4wotlk12340");
    BOOST_TEST(one(db, "SELECT value FROM meta_build_info WHERE key = 'schema_version'").value() ==
               std::to_string(parts::database.format));
    BOOST_TEST(one(db, "SELECT source_archive || ' ' || source_table || ' ' || source_file || ' ' || row_count FROM meta_table_info "
                       "WHERE table_name = 'dbc_spell' AND expansion_mask = 4")
                   .value() == "Data/frFR/locale-frFR.MPQ Spell Spell.dbc 4");
    auto const spec = std::ranges::find(tables(), "dbc_map", &TableSpec::name);
    std::string digest;
    for (auto const b : link::sha256(made(*spec, classic, 3, 0, "a")))
        digest += std::format("{:02x}", b);
    BOOST_TEST(one(db, "SELECT source_sha256 FROM meta_table_info WHERE table_name = 'dbc_map_locale' AND expansion_mask = 1").value() ==
               digest);
}

// Its tables, though they differ, do not take the place of the first one's.
BOOST_AUTO_TEST_CASE(another_language_only_adds_its_texts)
{
    Shared const shared;
    shared.made(made_client(classic, "enUS", 0, "a"));
    shared.made(made_client(classic, "frFR", 2, "b", 4));
    shared.made(made_client(classic, "frFR", 2, "c", 2)); // again
    auto db = opened(shared.file);
    holds(db, classic, std::nullopt, "a");
    holds(db, classic, "enUS", "a");
    holds(db, classic, "frFR", "c", 2);
    BOOST_TEST(one(db, "SELECT group_concat(locale || gives_tables, ' ') FROM meta_locale_index").value() == "enUS1 frFR0");
}

BOOST_AUTO_TEST_CASE(the_same_client_again_takes_its_place)
{
    Shared const shared;
    shared.made(made_client(tbc, "enUS", 0, "a", 5));
    shared.made(made_client(tbc, "deDE", 3, "b"));
    shared.made(made_client(wotlk, "enUS", 0, "c"));
    shared.made(made_client(tbc, "enUS", 0, "d", 2));
    auto db = opened(shared.file);
    holds(db, tbc, std::nullopt, "d", 2);
    holds(db, tbc, "enUS", "d", 2);
    holds(db, tbc, "deDE", "b");
    holds(db, wotlk, std::nullopt, "c");
    holds(db, wotlk, "enUS", "c");
    BOOST_TEST(one(db, "SELECT row_count FROM meta_table_info WHERE table_name = 'dbc_map' AND expansion_mask = 2").value() == "2");
}

// SQLite writes beside a database in WAL mode, even to read it: impossible in a folder mounted read only.
BOOST_AUTO_TEST_CASE(one_plain_file_is_left)
{
    Shared const shared;
    shared.made(made_client(classic, "enUS", 0, "a"));
    shared.made(made_client(tbc, "enUS", 0, "b"));
    std::array<char, 20> head{};
    std::ifstream{shared.file, std::ios::binary}.read(head.data(), head.size());
    BOOST_TEST((head[18] == 1 && head[19] == 1)); // 2: WAL
    for (auto const* const end : {"-wal", "-shm"})
        BOOST_TEST(!std::filesystem::exists(cm::paths::from_utf8(cm::paths::to_utf8(shared.file) + end)));
}

// Whatever fails, and wherever it stops, the database is as before.
BOOST_AUTO_TEST_CASE(all_or_nothing)
{
    Shared const shared;
    shared.made(made_client(tbc, "enUS", 0, "a"));
    auto const refused = [&](std::string const& name, Bytes bytes, std::string const& why) {
        auto client = made_client(tbc, "enUS", 0, "b");
        client.table(name, std::move(bytes));
        auto const run = shared.make(client);
        BOOST_TEST_REQUIRE(!run.result.has_value());
        BOOST_TEST(run.result.error().contains(why), run.result.error());
        BOOST_TEST(run.result.error().contains("Data/enUS/locale-enUS.MPQ: DBFilesClient\\" + name + ".dbc"), run.result.error());
    };
    TableFile twice;
    twice.record(std::vector<std::uint32_t>(9, 7));
    twice.record(std::vector<std::uint32_t>(9, 7));
    refused("WorldMapArea", twice.bytes(36, 9), "two rows 7");
    refused("WorldMapArea", twice.bytes(32, 8), "8 fields in 32 bytes, where this version has 9 in 36");
    refused("WorldMapArea", twice.bytes(36, 8), "8 fields in 36 bytes");
    refused("WorldMapArea", twice.bytes(32, 9), "9 fields in 32 bytes");
    // Records of four bytes in a word: more fields than words.
    refused("CharStartOutfit", TableFile{}.bytes(152, 38), "38 fields in 152 bytes, where this version has 41 in 152");
    refused("Map", {'W', 'D', 'B', 'C', 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, "damaged");
    auto half = made(*std::ranges::find(tables(), "dbc_spell", &TableSpec::name), tbc, 3, 0, "b");
    half.resize(half.size() / 2);
    refused("Spell", half, "damaged");
    refused("WorldMapArea", {1, 2, 3}, "not a WDBC file");
    TableFile bad;
    bad.record(std::vector<std::uint32_t>{7, 0, 0, 1000, 0, 0, 0, 0, 0});
    refused("WorldMapArea", bad.bytes(36, 9), "row 7: AreaName: the string at 1000 is out of the file");

    // Every table is needed; one it has more is not looked at.
    for (auto const& spec : tables())
        if (spec.size[1] != none)
        {
            auto client = made_client(tbc, "enUS", 0, "b");
            client.archives[client.tables].erase("DBFilesClient\\" + std::string{spec.file} + ".dbc");
            auto const run = shared.make(client);
            BOOST_TEST_REQUIRE(!run.result.has_value());
            BOOST_TEST(run.result.error().contains("the client has no " + std::string{spec.file} + ".dbc"), run.result.error());
        }

    for (int const after : {0, 1, 12, 46})
    {
        int asked = 0;
        auto const run = shared.make(made_client(tbc, "enUS", 0, "b"), [&] { return asked++ == after; });
        BOOST_TEST_REQUIRE(!run.result.has_value());
        BOOST_TEST(run.result.error().contains("stopped"));
    }
    auto more = made_client(tbc, "enUS", 0, "a");
    more.table("Unknown", Bytes(30, 'x'));
    shared.made(more);
    auto db = opened(shared.file);
    holds(db, tbc, std::nullopt, "a");
    holds(db, tbc, "enUS", "a");
}

// The machine goes off in the middle: what is on the disk then is the database as before.
BOOST_AUTO_TEST_CASE(a_cut_in_the_middle)
{
    Shared const shared;
    shared.made(made_client(tbc, "enUS", 0, "a"));
    cm::test::TempDir const cut{"cm_extract"};
    int asked = 0;
    auto const run = shared.make(made_client(tbc, "enUS", 0, "b", 400), [&] { // more than it keeps in memory: it writes before the end
        if (++asked == 47)
            for (auto const* end : {"", "-wal"})
                std::filesystem::copy_file(shared.file.string() + end, cut / (std::string{"client.db"} + end));
        return false;
    });
    BOOST_TEST(run.result.has_value());
    BOOST_TEST(std::filesystem::file_size(cut / "client.db-wal") > 100'000U);
    auto db = opened(cut / "client.db");
    holds(db, tbc, std::nullopt, "a");
    holds(db, tbc, "enUS", "a");
}

// One table more, a column that moved: the format of the part goes up, and what was made before is made anew.
BOOST_AUTO_TEST_CASE(another_format_is_made_anew)
{
    for (auto const* const change : {"UPDATE meta_build_info SET value = '0'", // an older one
                                     "UPDATE meta_build_info SET value = '1000'", "DELETE FROM meta_build_info",
                                     "DROP TABLE meta_build_info"})
        BOOST_TEST_CONTEXT(change)
        {
            Shared const shared;
            shared.made(made_client(tbc, "enUS", 0, "a"));
            shared.made(made_client(wotlk, "enUS", 0, "a"));
            {
                auto db = opened(shared.file);
                BOOST_TEST_REQUIRE(db.execute_script("DROP TABLE dbc_lock; ALTER TABLE dbc_map DROP COLUMN Flags;"
                                                     "CREATE TABLE dbc_gone (a INTEGER); CREATE INDEX i ON dbc_gone (a);")
                                       .has_value());
                BOOST_TEST_REQUIRE(db.execute_script(change).has_value());
            }
            // Cut, or a client that is not good: still the old one.
            BOOST_TEST(!shared.make(made_client(tbc, "enUS", 0, "b"), [] { return true; }).result.has_value());
            {
                auto db = opened(shared.file);
                BOOST_TEST(one(db, "SELECT COUNT(*) FROM dbc_map").value() == "6");
                BOOST_TEST(one(db, "SELECT COUNT(*) FROM dbc_gone").value() == "0");
            }
            auto const run = shared.make(made_client(tbc, "enUS", 0, "b"));
            BOOST_TEST_REQUIRE(run.result.has_value(), (run.result ? "" : run.result.error()));
            BOOST_TEST_REQUIRE(run.notes.size() == 1U);
            BOOST_TEST(run.notes.front().contains("client.db was of another format, and is made anew"));
            shared.made(made_client(classic, "enUS", 0, "c")); // of this format now: added, nothing to say
            auto db = opened(shared.file);
            holds(db, classic, std::nullopt, "c");
            holds(db, tbc, std::nullopt, "b");
            holds(db, tbc, "enUS", "b");
            BOOST_TEST(one(db, "SELECT COUNT(*) FROM dbc_map WHERE expansion_mask = 4").value() == "0");
            BOOST_TEST(one(db, "SELECT COUNT(*) FROM sqlite_master WHERE name = 'dbc_gone'").value() == "0");
        }
}

BOOST_AUTO_TEST_CASE(another_program_s_database_is_left_alone)
{
    Shared const shared;
    std::filesystem::create_directories(shared.file.parent_path());
    {
        auto db = store::Database::open(shared.file);
        BOOST_TEST_REQUIRE(db.has_value());
        BOOST_TEST_REQUIRE(db->execute_script("CREATE TABLE spell (id INTEGER); INSERT INTO spell VALUES (5)").has_value());
    }
    BOOST_TEST(shared.make(made_client(tbc, "enUS", 0, "a")).result.error().contains("is not cm_extract's"));
    auto db = opened(shared.file);
    BOOST_TEST(one(db, "SELECT id FROM spell").value() == "5");
}

BOOST_AUTO_TEST_SUITE_END()
