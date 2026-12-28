// SPDX-License-Identifier: MIT
#include "extract/db/Database.h"

#include "extract/client/Table.h"
#include "extract/db/Tables.h"
#include "extract/db/Texts.h"
#include "extract/manifest/Manifest.h"

#include <cm/bytes/Reader.h>
#include <cm/link/Keys.h>
#include <cm/paths/Paths.h>
#include <cm/store/Database.h>
#include <cm/store/Tables.h>

#include <algorithm>
#include <bit>
#include <format>
#include <optional>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace cm::extract::db
{

namespace
{

using Done = cm::expected<void, std::string>;

constexpr std::size_t table_header = 20; // of a file; its records follow

std::string hex(std::span<const std::uint8_t> bytes)
{
    std::string out;
    for (auto const byte : bytes)
        out += std::format("{:02x}", byte);
    return out;
}

store::Column described(Column const& column)
{
    auto out = store::integer(column.name);
    if (column.kind == Kind::real)
        out = store::real(column.name);
    else if (column.kind == Kind::string || column.kind == Kind::text)
        out = store::text(column.name);
    if (column.nullable)
        out.nullable();
    return out;
}

constexpr std::int64_t mask_of(link::Expansion expansion) noexcept
{
    return std::int64_t{1} << static_cast<unsigned>(expansion);
}

store::Column mask_column()
{
    auto out = store::integer("expansion_mask");
    out.at_least(1);
    return out;
}

store::Table described(TableSpec const& spec, bool texts)
{
    std::vector<store::Column> columns{store::integer("ID"), mask_column()};
    if (texts)
        columns.push_back(store::text("locale", 4));
    for (auto const& column : columns_of(spec, texts))
        columns.push_back(described(column));
    auto out = store::table(spec.table(texts), std::move(columns));
    if (texts)
        out.primary_key({"expansion_mask", "locale", "ID"});
    else
        out.primary_key({"expansion_mask", "ID"});
    return out;
}

std::vector<store::Table> all_tables()
{
    using store::integer;
    using store::text;
    std::vector<store::Table> out;
    for (auto const& spec : tables())
        for (bool const texts : {false, true})
            if (!texts || spec.has_texts())
                out.push_back(described(spec, texts));
    out.push_back(store::table("meta_build_info", {text("key", 64).primary_key(), text("value")}));
    out.push_back(store::table("meta_expansion", {integer("expansion_mask").primary_key(), text("code"),
                                                  integer("client_build")}));
    out.push_back(store::table("meta_locale_index", {text("locale", 4).not_empty(), mask_column(), integer("slot"),
                                                     integer("slot_count"), integer("client_build"),
                                                     integer("gives_tables").between(0, 1)}));
    out.back().primary_key({"locale", "expansion_mask"});
    out.push_back(store::table("meta_table_info", {text("table_name", 64), mask_column(), text("locale", 4), text("source_table"),
                                                   text("source_file"), text("source_archive"), text("source_sha256", 64),
                                                   integer("row_count"), text("pipeline_version")}));
    out.back().primary_key({"table_name", "expansion_mask", "locale"});
    return out;
}

cm::unexpected<std::string> failed(store::Error const& error)
{
    return cm::unexpected(store::describe(error));
}

template <class T>
Done checked(cm::expected<T, store::Error> const& result)
{
    if (!result)
        return failed(result.error());
    return {};
}

// The format of a client.db of ours; empty when it does not say it.
cm::expected<std::string, std::string> format_of(store::Database& db)
{
    auto const says = db.table_exists("meta_build_info");
    if (!says)
        return failed(says.error());
    if (!*says)
        return std::string{};
    auto row = db.query("SELECT value FROM meta_build_info WHERE key = 'schema_version'");
    if (!row)
        return failed(row.error());
    auto const there = row->next();
    if (!there)
        return failed(there.error());
    return *there ? row->text(0) : std::string{};
}

// The tables of this format, in the transaction of the caller: made when the file is new, or of another format, whose
// tables go. Answers whether some went.
cm::expected<bool, std::string> make_ready(store::Database& db)
{
    auto const format = std::to_string(parts::database.format);
    std::vector<std::string> there;
    {
        auto names = db.query("SELECT name FROM sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite~_%' ESCAPE '~'");
        if (!names)
            return failed(names.error());
        auto more = names->next();
        for (; more && *more; more = names->next())
            there.push_back(names->text(0));
        if (!more)
            return failed(more.error());
    }
    if (!there.empty())
    {
        auto const id = db.scalar_int64("PRAGMA application_id");
        if (!id)
            return failed(id.error());
        if (id->value_or(0) != database_id)
            return cm::unexpected("it is there and is not cm_extract's: move it away");
        auto const its = format_of(db);
        if (!its)
            return cm::unexpected(its.error());
        if (*its == format)
            return false;
    }
    std::string script;
    for (auto const& name : there)
        script += "DROP TABLE \"" + name + "\";\n";
    for (auto const& table : all_tables())
        script += store::create_table_sql(store::Engine::sqlite, table) + ";\n";
    script += "PRAGMA application_id = " + std::to_string(database_id) + ";\n";
    if (auto const made = checked(db.execute_script(script)); !made)
        return cm::unexpected(made.error());
    if (auto const said = checked(db.upsert("meta_build_info", "key", "value", "schema_version", format)); !said)
        return cm::unexpected(said.error());
    constexpr std::tuple<link::Expansion, std::string_view, int> versions[] = {
        {link::Expansion::classic, "vanilla", 5875},
        {link::Expansion::tbc, "tbc", 8606},
        {link::Expansion::wotlk, "wotlk", 12340},
    };
    for (auto const& [expansion, code, build] : versions)
        if (auto const said = checked(db.upsert("meta_expansion", "expansion_mask", "code, client_build", mask_of(expansion),
                                                code, build));
            !said)
            return cm::unexpected(said.error());
    return !there.empty();
}

// One run: one client written into the database, in one transaction.
class Writing
{
public:
    Writing(store::Database& db, ClientFiles const& client, Language language)
        : m_db{db}, m_client{client}, m_language{std::move(language)}, m_version{static_cast<std::size_t>(client.expansion())},
          m_mask{mask_of(client.expansion())}
    {
    }

    Done begin()
    {
        auto const other = m_db.scalar_int64(
            "SELECT COUNT(*) FROM meta_locale_index WHERE expansion_mask = ? AND locale <> ? AND gives_tables = 1", m_mask,
            m_language.name);
        if (!other)
            return failed(other.error());
        m_gives_tables = other->value_or(0) == 0;
        return checked(m_db.upsert("meta_locale_index", "locale, expansion_mask", "slot, slot_count, client_build, gives_tables",
                                   m_language.name, m_mask, m_language.slot, languages_of(m_client.expansion()) + 1,
                                   m_client.build(), m_gives_tables));
    }

    // Its rows; nothing when this version has not the table.
    cm::expected<std::optional<std::uint32_t>, std::string> write(TableSpec const& spec)
    {
        if (spec.size[m_version] == none)
            return std::nullopt;
        if (auto cleared = clear(spec); !cleared)
            return cm::unexpected(cleared.error());
        auto const name = std::string{spec.file} + ".dbc";
        auto const file = "DBFilesClient\\" + name;
        if (!m_client.has(file))
            return cm::unexpected("the client has no " + name + ": the server needs it");
        auto const bytes = m_client.read(file);
        if (!bytes)
            return cm::unexpected(bytes.error());
        auto const table = Table::parse(*bytes);
        auto written = table ? write(spec, *bytes, *table, archive_of(file)) : Done{cm::unexpected(table.error())};
        if (!written)
            return cm::unexpected(archive_of(file) + ": " + file + ": " + written.error());
        return table->records();
    }

private:
    std::string archive_of(std::string_view file) const
    {
        auto const found = std::ranges::find_if(m_client.archives(), [&](auto const& a) { return a.mpq.find(file).has_value(); });
        return found == m_client.archives().end() ? std::string{} : found->name;
    }

    Done clear(TableSpec const& spec)
    {
        for (bool const texts : {false, true})
        {
            if (!is_written(spec, texts))
                continue;
            auto const table = spec.table(texts);
            auto const all = "DELETE FROM \"" + table + "\" WHERE expansion_mask = ?";
            auto rows = texts ? m_db.exec(all + " AND locale = ?", m_mask, m_language.name) : m_db.exec(all, m_mask);
            if (!rows)
                return failed(rows.error());
        }
        return {};
    }

    bool is_written(TableSpec const& spec, bool texts) const { return texts ? spec.has_texts() : m_gives_tables; }
    std::string locale_of(bool texts) const { return texts ? m_language.name : std::string{}; }

    static std::uint32_t id_of(TableSpec const& spec, Table const& table, std::uint32_t record)
    {
        return spec.ids == Ids::row_number ? record : table.u32(record, 0);
    }

    Done write(TableSpec const& spec, Bytes const& bytes, Table const& table, std::string const& archive)
    {
        bytes::Reader r{bytes};
        r.skip(8);
        auto const fields = r.u32();
        auto const expected = spec.declared_fields(m_client.expansion());
        auto const size = spec.size[m_version];
        if (fields != expected || table.record_size() != size)
            return cm::unexpected(std::format("{} fields in {} bytes, where this version has {} in {}", fields,
                                              table.record_size(), expected, size));
        std::unordered_set<std::uint32_t> seen;
        for (std::uint32_t record = 0; record < table.records(); ++record)
            if (auto const id = id_of(spec, table, record); !seen.insert(id).second)
                return cm::unexpected("two rows " + std::to_string(id));

        for (bool const texts : {false, true})
        {
            if (!is_written(spec, texts))
                continue;
            if (auto written = write_rows(spec, table, bytes, texts); !written)
                return written;
            auto const from = checked(m_db.upsert(
                "meta_table_info", "table_name, expansion_mask, locale",
                "source_table, source_file, source_archive, source_sha256, row_count, pipeline_version",
                spec.table(texts), m_mask, locale_of(texts), spec.file, std::string{spec.file} + ".dbc", archive,
                hex(link::sha256(bytes)), table.records(), CM_VERSION));
            if (!from)
                return from;
        }
        return {};
    }

    Done write_rows(TableSpec const& spec, Table const& table, std::span<const std::uint8_t> bytes, bool texts)
    {
        Strings const strings{bytes};
        auto const columns = columns_of(spec, texts);
        std::string names = "expansion_mask, ID";
        std::string marks = "?, ?";
        if (texts)
        {
            names += ", locale";
            marks += ", ?";
        }
        for (auto const& column : columns)
        {
            names += ", \"" + column.name + "\"";
            marks += ", ?";
        }
        auto insert = m_db.prepare("INSERT INTO \"" + spec.table(texts) + "\" (" + names + ") VALUES (" + marks + ")");
        if (!insert)
            return failed(insert.error());
        for (std::uint32_t record = 0; record < table.records(); ++record)
        {
            insert->reset();
            int at = 0;
            auto const id = id_of(spec, table, record);
            auto const values = bytes.subspan(table_header + std::size_t{record} * table.record_size(), table.record_size());
            auto done = checked(insert->bind_value(++at, m_mask));
            if (done)
                done = checked(insert->bind_value(++at, id));
            if (done && texts)
                done = checked(insert->bind_value(++at, m_language.name));
            for (auto column = columns.begin(); done && column != columns.end(); ++column)
                done = bind(*insert, ++at, *column, values, strings);
            if (done)
                done = checked(insert->run());
            if (!done)
                return cm::unexpected("row " + std::to_string(id) + ": " + done.error());
        }
        return {};
    }

    Done bind(store::Statement& insert, int at, Column const& column, std::span<const std::uint8_t> values,
              Strings const& strings) const
    {
        auto const from = column.at[m_version];
        if (from == none)
            return checked(insert.bind_null(at));
        bytes::Reader r{values};
        r.skip(from + (column.kind == Kind::text ? m_language.slot * 4U : 0U));
        if (column.kind == Kind::byte)
            return checked(insert.bind_value(at, r.u8()));
        auto const value = r.u32();
        switch (column.kind)
        {
        case Kind::u32: return checked(insert.bind_value(at, value));
        case Kind::i32: return checked(insert.bind_value(at, static_cast<std::int32_t>(value)));
        case Kind::real: return checked(insert.bind_value(at, std::bit_cast<float>(value)));
        case Kind::byte:
        case Kind::string:
        case Kind::text: break;
        }
        auto const text = strings.at(value);
        if (!text)
            return cm::unexpected(column.name + ": " + text.error());
        return checked(insert.bind_value(at, *text));
    }

    store::Database& m_db;
    ClientFiles const& m_client;
    Language m_language;
    std::size_t m_version;
    std::int64_t m_mask;
    bool m_gives_tables = false;
};

} // namespace

} // namespace cm::extract::db

namespace cm::extract
{

PartResult make_database(PartContext const& context)
{
    auto const& client = context.client;
    auto const path = context.shared / paths::from_utf8(database_file);
    auto const fail = [&](std::string const& why) { return cm::unexpected(std::string{database_file} + ": " + why); };
    auto language = db::language_of(client);
    if (!language)
        return fail(language.error());
    context.say(std::string{database_file} + ": " + std::string{link::to_string(client.expansion())} + ", " + language->name);

    std::error_code error;
    std::filesystem::create_directories(context.shared, error); // an error is seen when opening
    store::OpenOptions options;
    options.cache_kib = 2048; // the same on every system: that of macOS keeps four times more in memory
    options.private_file = false; // nothing secret in it: the page's process may be another user's
    auto database = store::Database::open(path, options);
    if (!database)
        return fail(store::describe(database.error()));
    auto transaction = database->begin();
    if (!transaction)
        return fail(store::describe(transaction.error()));
    auto const renewed = db::make_ready(*database);
    if (!renewed)
        return fail(renewed.error());
    db::Writing writing{*database, client, std::move(*language)};
    if (auto const begun = writing.begin(); !begun)
        return fail(begun.error());
    for (auto const& spec : db::tables())
    {
        if (context.stop())
            return fail("stopped, left as it was");
        auto const rows = writing.write(spec);
        if (!rows)
            return fail(rows.error());
        if (auto const& count = rows.value())
            context.say(std::string{database_file} + ": " + std::string{spec.name} + ", " + std::to_string(*count) + " rows");
    }
    if (auto const committed = transaction->commit(); !committed)
        return fail(store::describe(committed.error()));
    // One plain file, which can be read where nothing may be written (a folder mounted read only). Refused while a server reads
    // it: it stays as it is then, whole all the same.
    if (auto plain = database->query("PRAGMA journal_mode = DELETE"))
        static_cast<void>(plain->next());
    if (*renewed)
        context.note(std::string{database_file} + " was of another format, and is made anew: extract again the versions and "
                                                  "the languages it had that are not since");
    return std::vector<std::string>{};
}

} // namespace cm::extract
