// SPDX-License-Identifier: MIT
#include "gamedata/ClientData.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>
#include <cm/store/Database.h>

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <tuple>

namespace cm::gamedata
{

namespace
{

using Done = cm::expected<void, std::string>;

constexpr std::int64_t application_id = 0x434D4344; // "CMCD": cm_extract's
constexpr int malformed = 11; // SQLite's code, SQLITE_CORRUPT
constexpr std::size_t first_block = 1U << 10;
constexpr std::size_t largest_block = 1U << 16;

std::string_view name_of(Kind kind) noexcept
{
    switch (kind)
    {
    case Kind::integer: return "INTEGER";
    case Kind::real: return "REAL";
    case Kind::text: return "TEXT";
    }
    return "";
}

std::string damaged(std::string const& what, std::string const& again)
{
    return what + ": it seems damaged. Move it away, then make it again, for each version of the game it had: " + again;
}

// One column of the database and where it goes: those of an array one by one.
struct Place
{
    Column const* column = nullptr;
    std::size_t at = 0;
    std::string name;
};

std::vector<Place> places_of(std::span<const Column> columns)
{
    std::vector<Place> out;
    for (auto const& column : columns)
        for (std::size_t at = 0; at < std::max(column.count, 1U); ++at)
            out.push_back({&column, at, std::string{column.name} + (column.count == 0 ? "" : "_" + std::to_string(at))});
    return out;
}

} // namespace

std::string_view Strings::keep(std::string_view text)
{
    if (text.empty())
        return {};
    if (m_free.size() < text.size())
    {
        auto const size = std::max(text.size(), std::clamp(m_memory, first_block, largest_block));
        m_blocks.push_back(std::make_unique_for_overwrite<char[]>(size));
        m_free = {m_blocks.back().get(), size};
        m_memory += size;
    }
    std::ranges::copy(text, m_free.begin());
    std::string_view const kept{m_free.data(), text.size()};
    m_free = m_free.subspan(text.size());
    return kept;
}

struct ClientData::Open
{
    store::Database db;
    std::optional<store::Transaction> moment; // all is read as at its beginning
    link::Expansion version = link::Expansion::classic;
    std::int64_t mask = 1; // expansion_mask
    std::string file;
    std::string again; // the command that makes the database
    std::vector<std::string> languages;

    [[nodiscard]] cm::unexpected<std::string> wrong(std::string const& what) const { return cm::unexpected(file + ": " + what); }
    [[nodiscard]] cm::unexpected<std::string> damaged(std::string const& what) const
    {
        return cm::unexpected(gamedata::damaged(file + ": " + what, again));
    }
    [[nodiscard]] cm::unexpected<std::string> failed(store::Error const& error) const
    {
        return error.kind == store::ErrorKind::busy ? wrong(store::describe(error)) : damaged(store::describe(error));
    }

    // Rows one by one; `each` may stop them by an error.
    template <class Each, class... Args>
    Done rows_of(std::string const& sql, Each&& each, Args const&... args)
    {
        auto rows = db.query(sql, args...);
        if (!rows)
            return failed(rows.error());
        while (true)
        {
            auto const row = rows->next();
            if (!row)
                return failed(row.error());
            if (!*row)
                return {};
            if (Done const done = each(*rows); !done)
                return done;
        }
    }

    Done check()
    {
        std::int64_t id = 0;
        std::string format;
        auto done = rows_of("PRAGMA application_id", [&](store::Statement& row) -> Done {
            id = row.int64(0);
            return {};
        });
        if (!done)
            return done;
        if (id != application_id)
            return wrong("it is not cm_extract's. Move it away, then: " + again);
        done = rows_of("SELECT value FROM meta_build_info WHERE key = 'schema_version'", [&](store::Statement& row) -> Done {
            format = row.text(0);
            return {};
        });
        if (!done)
            return done;
        // The manifest is of the last run for this version, the file of the last run of all.
        if (auto const needed = std::to_string(extract::parts::database.format); format != needed)
            return wrong(std::format("made by another cm_extract (format {}, {} is needed). Run: {}", format, needed, again));
        done = rows_of("SELECT locale FROM meta_locale_index WHERE expansion_mask = ? ORDER BY locale",
                       [&](store::Statement& row) -> Done {
                           languages.push_back(row.text(0));
                           return {};
                       },
                       mask);
        if (done && languages.empty())
            return wrong(std::format("it has nothing of {}. Run: {}", link::to_string(version), again));
        return done;
    }

    // "INTEGER"... of each column, and whether it may be null.
    cm::expected<std::vector<std::tuple<std::string, std::string, bool>>, std::string> columns_of(std::string const& table)
    {
        std::vector<std::tuple<std::string, std::string, bool>> out;
        auto const done = rows_of("SELECT name, type, \"notnull\" FROM pragma_table_info(?)",
                                  [&](store::Statement& row) -> Done {
                                      out.emplace_back(row.text(0), row.text(1), row.int64(2) == 0);
                                      return {};
                                  },
                                  table);
        if (!done)
            return cm::unexpected(done.error());
        return out;
    }

    // Takes out of `wanted` those `table` has, in their order. An error when one is not as described.
    cm::expected<std::vector<Place>, std::string> found_in(std::string const& table, std::vector<Place>& wanted)
    {
        auto const there = columns_of(table);
        if (!there)
            return cm::unexpected(there.error());
        std::vector<Place> out;
        std::vector<Place> others;
        for (auto& place : wanted)
        {
            auto const column = std::ranges::find(*there, place.name, [](auto const& c) { return std::get<0>(c); });
            if (column == there->end())
            {
                others.push_back(std::move(place));
                continue;
            }
            auto const& [name, type, null] = *column;
            if (type != name_of(place.column->kind))
                return wrong(std::format("{}.{} is {}, and this program reads it as {}", table, name, type,
                                         name_of(place.column->kind)));
            if (null && !place.column->may_lack)
                return wrong(std::format("{}.{} is not in every version of the game, and this program does not expect it", table,
                                         name));
            out.push_back(std::move(place));
        }
        wanted = std::move(others);
        return out;
    }

    Done put(store::Statement const& row, int from, std::span<const Place> places, void* into, Strings& strings,
             std::string_view table) const
    {
        for (auto const& place : places)
        {
            auto const at = from++;
            auto const& column = *place.column;
            if (row.is_null(at))
            {
                if (!column.may_lack)
                    return damaged(std::format("{}.{}, row {}: it is empty", table, place.name, row.int64(0)));
                continue;
            }
            if (column.kind == Kind::text)
                column.put_text(into, place.at, strings.keep(row.text_view(at)));
            else if (column.kind == Kind::real)
                column.put_real(into, place.at, row.real(at));
            else if (!column.put_integer(into, place.at, row.int64(at)))
                return wrong(std::format("{}.{}, row {}: {} does not fit what this program expects there", table, place.name, row.int64(0),
                                         row.int64(at)));
        }
        return {};
    }

    static std::string select(std::span<const Place> places, std::string const& table)
    {
        std::string out = "SELECT ID";
        for (auto const& place : places)
            out += ", \"" + place.name + "\"";
        return out + " FROM \"" + table + "\" WHERE expansion_mask = ?";
    }

    // What cm_extract says it wrote; none: this version has not the table.
    cm::expected<std::optional<std::int64_t>, std::string> written(std::string const& table, std::string const& language)
    {
        auto const count = db.scalar_int64(
            "SELECT row_count FROM meta_table_info WHERE table_name = ? AND expansion_mask = ? AND locale = ?", table, mask, language);
        if (!count)
            return failed(count.error());
        return *count;
    }

    Done all_there(std::string const& table, std::string const& language, std::int64_t rows, std::int64_t expected) const
    {
        if (rows == expected)
            return {};
        return damaged(std::format("{}{}{}: {} rows, and {} were written", table, language.empty() ? "" : ", ", language, rows, expected));
    }
};

ClientData::ClientData(std::unique_ptr<Open> open) noexcept : m_open{std::move(open)} {}
ClientData::ClientData(ClientData&&) noexcept = default;
ClientData& ClientData::operator=(ClientData&&) noexcept = default;
ClientData::~ClientData() = default;

link::Expansion ClientData::version() const noexcept
{
    return m_open->version;
}

std::span<const std::string> ClientData::languages() const noexcept
{
    return m_open->languages;
}

cm::expected<ClientData, std::string> ClientData::open(std::filesystem::path const& root, link::Expansion version,
                                                       std::string_view language)
{
    constexpr auto const& part = extract::parts::database;
    if (auto const manifest = extract::find_part(root, version, part); !manifest)
        return cm::unexpected(manifest.error());
    auto const path = root / paths::from_utf8(part.place);
    auto const file = paths::to_utf8(path);
    auto const again = extract::command_for(root, version, part);
    auto db = store::Database::open(path, {.create = false, .read_only = true});
    if (!db)
    {
        auto const why = file + ": " + store::describe(db.error());
        if (db.error().kind == store::ErrorKind::not_our_database || (db.error().sqlite_code & 0xFF) == malformed)
            return cm::unexpected(damaged(why, again));
        // SQLite reads such a file with two small ones beside it, which it makes if they are not there.
        return cm::unexpected(why + ". Can this user read it, and write in its folder?");
    }
    auto open = std::make_unique<Open>(Open{.db = std::move(*db),
                                            .moment = std::nullopt,
                                            .version = version,
                                            .mask = std::int64_t{1} << static_cast<unsigned>(version),
                                            .file = file,
                                            .again = again,
                                            .languages = {}});
    auto moment = open->db.begin_read();
    if (!moment)
        return open->failed(moment.error());
    open->moment.emplace(std::move(*moment));
    if (auto const checked = open->check(); !checked)
        return cm::unexpected(checked.error());
    std::ranges::stable_sort(open->languages, {}, [&](std::string const& one) {
        return one == language ? 0 : one == "enUS" ? 1 : one == "enGB" ? 2 : 3;
    });
    return ClientData{std::move(open)};
}

cm::expected<void, std::string> ClientData::read(std::string_view name, std::span<const Column> columns, Rows const& into,
                                                 Strings& strings)
{
    auto& open = *m_open;
    std::string const table{name};
    auto const texts = table + "_locale";
    auto wanted = places_of(columns);
    auto const common = open.found_in(table, wanted);
    if (!common)
        return cm::unexpected(common.error());
    auto const localized = open.found_in(texts, wanted);
    if (!localized)
        return cm::unexpected(localized.error());
    if (!wanted.empty())
    {
        std::string lacks;
        for (auto const& place : wanted)
            lacks += (lacks.empty() ? "" : ", ") + place.name;
        return open.wrong(std::format("{} has no {}: this program and this file do not go together", table, lacks));
    }

    auto const expected = open.written(table, {});
    if (!expected)
        return cm::unexpected(expected.error());
    auto const count = expected->value_or(0);
    if (count > 0 && count <= std::numeric_limits<std::int32_t>::max())
        into.reserve(into.all, static_cast<std::size_t>(count));
    std::vector<std::uint32_t> ids;
    auto done = open.rows_of(Open::select(*common, table) + " ORDER BY ID",
                             [&](store::Statement& row) -> Done {
                                 auto const id = row.int64(0);
                                 if (!std::in_range<std::uint32_t>(id))
                                     return open.damaged(std::format("{}: a row {}", table, id));
                                 ids.push_back(static_cast<std::uint32_t>(id));
                                 return open.put(row, 1, *common, into.add(into.all, ids.back()), strings, table);
                             },
                             open.mask);
    if (done)
        done = open.all_there(table, {}, std::ssize(ids), count);
    if (!done)
        return done;

    // Each language gives the rows that those before it have not; most often, the first has them all.
    std::vector<bool> named(ids.size());
    auto left = localized->empty() ? 0 : ids.size();
    for (auto const& language : open.languages)
    {
        if (left == 0)
            break;
        std::int64_t rows = 0;
        std::size_t at = 0; // the rows and the ids are in the same order
        done = open.rows_of(Open::select(*localized, texts) + " AND locale = ? ORDER BY ID",
                            [&](store::Statement& row) -> Done {
                                ++rows;
                                auto const id = row.int64(0);
                                while (at < ids.size() && ids[at] < id)
                                    ++at;
                                if (at == ids.size() || ids[at] != id || named[at])
                                    return {};
                                named[at] = true;
                                --left;
                                return open.put(row, 1, *localized, into.at(into.all, at), strings, texts);
                            },
                            open.mask, language);
        if (!done)
            return done;
        auto const there = open.written(texts, language);
        if (!there)
            return cm::unexpected(there.error());
        if (done = open.all_there(texts, language, rows, there->value_or(0)); !done)
            return done;
    }
    return {};
}

} // namespace cm::gamedata
