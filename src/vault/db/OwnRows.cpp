// SPDX-License-Identifier: MIT
#include "vault/db/OwnRows.h"

#include "vault/db/Rows.h"

#include <cm/link/msg/RowOps.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
using rows::Done;
using store::Error;

namespace
{

template <class T>
constexpr bool is_optional = gen::wire::is_optional<T>;

template <class Rows>
Done read_table(store::Database& db, gen::RowDomain const& domain, std::int64_t character, Rows& out)
{
    return store::each_row(
        db.query(std::format("SELECT {} FROM {} WHERE character_id = ?", rows::columns_of(domain), domain.name), character),
        [&](store::Statement const& row) {
            if constexpr (is_optional<Rows>)
                rows::read(row, out.emplace());
            else
                rows::read(row, out.emplace_back());
        });
}

// Every statement begins with the character.
class Writer
{
public:
    Writer(store::Database& db, std::int64_t character) : m_db(db), m_character(character) {}

    // --- What changed ---

    template <class Row>
    Done change(gen::RowDomain const& domain, gen::OneChange<Row> const& change)
    {
        switch (change.op)
        {
        case gen::OneOp::none: return {};
        case gen::OneOp::put: return put_one(domain, change.row);
        case gen::OneOp::deleted: return clear(domain); // of one that every character has: refused before (msg::check)
        }
        return {};
    }
    Done change(gen::RowDomain const& domain, gen::CharacterBitsChange const& change)
    {
        if (change.empty())
            return {};
        std::optional<gen::CharacterBitsRow> row; // the field that is not written stays as it is
        if (auto const read = read_table(m_db, domain, m_character, row); !read)
            return read;
        auto& bits = row ? *row : row.emplace();
        bits.explored_areas = change.explored_areas.value_or(bits.explored_areas);
        bits.known_titles = change.known_titles.value_or(bits.known_titles);
        return put_one(domain, bits);
    }
    template <class Row, class Key, std::size_t MaxRows>
    Done change(gen::RowDomain const& domain, gen::RowsChange<Row, Key, MaxRows> const& change)
    {
        if (auto const gone = remove(domain, domain, change.deleted); !gone)
            return gone;
        if (change.put.empty())
            return {};
        // All of it is its key (a node of the taxis): there is nothing to write over.
        if (domain.key.size() == domain.columns.size())
        {
            std::vector<Key> keys;
            for (auto const& row : change.put)
                keys.push_back(row.key());
            return remove(domain, domain, keys).and_then([&] { return insert(domain, change.put); });
        }
        // Written over the one that has its key, not in its place: what belongs to it stays.
        std::vector<int> parameters(domain.columns.size());
        std::string keys = "character_id";
        std::string values;
        int next = 2;
        auto const is_key = [&](std::size_t column) { return std::ranges::contains(domain.key, column); };
        for (std::size_t i = 0; i < parameters.size(); ++i)
            if (is_key(i))
            {
                keys += std::format(", {}", domain.columns[i].name);
                parameters[i] = next++;
            }
        for (std::size_t i = 0; i < parameters.size(); ++i)
            if (!is_key(i))
            {
                values += std::format("{}{}", values.empty() ? "" : ", ", domain.columns[i].name);
                parameters[i] = next++;
            }
        return each(store::Database::upsert_sql(m_db.engine(), domain.name, keys, values), change.put,
            [&](std::uint16_t column) { return parameters[column]; });
    }
    template <class Row, std::size_t MaxRows>
    Done change(gen::RowDomain const& domain, gen::SetChange<Row, MaxRows> const& change)
    {
        return change.replaced ? replace(domain, change.rows) : Done{};
    }
    template <class Row, class ParentKey, std::size_t MaxRows>
    Done change(gen::RowDomain const& domain, gen::ChildSetChange<Row, ParentKey, MaxRows> const& change)
    {
        if (auto const gone = remove(domain, *gen::find_row_domain(domain.parent), change.replaced); !gone)
            return gone;
        return insert(domain, change.rows);
    }

    // --- All of it ---

    template <class Row>
    Done whole(gen::RowDomain const& domain, std::optional<Row> const& row)
    {
        return row ? put_one(domain, *row) : clear(domain); // one that every character has is there (msg::check)
    }
    template <class Row>
    Done whole(gen::RowDomain const& domain, std::vector<Row> const& all)
    {
        return replace(domain, all);
    }

private:
    // The columns that the store keeps beside those that travel stay as they are.
    template <class Row>
    Done put_one(gen::RowDomain const& domain, Row const& row)
    {
        // An upsert would take the row of another that has the same unique number for this one's (MySQL): deleted first, it is refused.
        if (!domain.required)
            return clear(domain).and_then([&] { return insert(domain, std::vector{row}); });
        return each(store::Database::upsert_sql(m_db.engine(), domain.name, "character_id", rows::columns_of(domain)), std::vector{row}, in_order);
    }
    template <class Row>
    Done replace(gen::RowDomain const& domain, std::vector<Row> const& all)
    {
        return clear(domain).and_then([&] { return insert(domain, all); });
    }
    Done clear(gen::RowDomain const& domain)
    {
        return m_db.exec(std::format("DELETE FROM {} WHERE character_id = ?", domain.name), m_character).transform([](int) {});
    }
    template <class Row>
    Done insert(gen::RowDomain const& domain, std::vector<Row> const& all)
    {
        std::string marks;
        for (std::size_t i = 0; i < domain.columns.size(); ++i)
            marks += ", ?";
        return each(std::format("INSERT INTO {} (character_id, {}) VALUES (?{})", domain.name, rows::columns_of(domain), marks), all, in_order);
    }
    // The rows that have these keys, which are those of `named`: the table itself, or its parent.
    template <class Key>
    Done remove(gen::RowDomain const& domain, gen::RowDomain const& named, std::vector<Key> const& keys)
    {
        if (keys.empty())
            return {};
        std::string where;
        std::vector<int> parameters(named.columns.size());
        keys.front().visit([&](std::uint16_t column, auto const&) {
            where += std::format(" AND {} = ?", named.columns[column].name);
            parameters[column] = static_cast<int>(std::ranges::count(where, '?')) + 1;
        });
        return each(std::format("DELETE FROM {} WHERE character_id = ?{}", domain.name, where), keys,
            [&](std::uint16_t column) { return parameters[column]; });
    }

    static int in_order(std::uint16_t column) { return column + 2; }

    // The statement once for each row, or key; `parameter`: where a column of it goes.
    template <class T, class F>
    Done each(std::string const& sql, std::vector<T> const& all, F const& parameter)
    {
        if (all.empty())
            return {};
        auto statement = m_db.prepare(sql);
        if (!statement)
            return cm::unexpected(std::move(statement).error());
        for (auto const& one : all)
        {
            statement->reset();
            auto bound = statement->bind_value(1, m_character);
            one.visit([&](std::uint16_t column, auto const& value) {
                if (bound)
                    bound = rows::bind_one(*statement, parameter(column), value);
            });
            if (!bound)
                return bound;
            if (auto const done = statement->run(); !done)
                return cm::unexpected(done.error());
        }
        return {};
    }

    store::Database& m_db;
    std::int64_t m_character;
};

} // namespace

cm::expected<void, Error> write_own_changes(store::Database& db, std::int64_t character, gen::CharacterChanges const& changes)
{
    Writer writer{db, character};
#define CM_VAULT_CHANGE(table)                                                                                                             \
    if (auto const done = writer.change(gen::table##_domain, changes.table); !done)                                                        \
        return done;
    CM_VAULT_OWN_ROWS(CM_VAULT_CHANGE)
#undef CM_VAULT_CHANGE
    return {};
}

cm::expected<void, Error> write_own_rows(store::Database& db, std::int64_t character, gen::CharacterRows const& rows)
{
    Writer writer{db, character};
#define CM_VAULT_WHOLE(table)                                                                                                              \
    if (auto const done = writer.whole(gen::table##_domain, rows.table); !done)                                                            \
        return done;
    CM_VAULT_OWN_ROWS(CM_VAULT_WHOLE)
#undef CM_VAULT_WHOLE
    return {};
}

cm::expected<void, Error> read_own_rows(store::Database& db, std::int64_t character, gen::CharacterRows& out)
{
#define CM_VAULT_READ(table)                                                                                                               \
    if (auto const done = read_table(db, gen::table##_domain, character, out.table); !done)                                                \
        return done;
    CM_VAULT_OWN_ROWS(CM_VAULT_READ)
#undef CM_VAULT_READ
    // Half a place aboard, written by hand: the link would refuse the whole character for it. It is aboard nothing.
    if (auto& place = out.character_place;
        place && !(place->transport_guid && place->transport_x && place->transport_y && place->transport_z && place->transport_o))
    {
        place->transport_guid.reset();
        place->transport_x = place->transport_y = place->transport_z = place->transport_o = std::nullopt;
    }
    msg::rows::sort(out);
    return {};
}

} // namespace cm::vault
