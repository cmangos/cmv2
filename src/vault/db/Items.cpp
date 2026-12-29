// SPDX-License-Identifier: MIT
#include "vault/db/Items.h"

#include "vault/db/Ids.h"
#include "vault/db/Rows.h"

#include <cm/link/msg/RowOps.h>

#include <algorithm>
#include <format>
#include <set>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
using rows::Done;
using store::Error;

namespace
{

// --- One item, or the rows that belong to it ---

Done insert_item(store::Database& db, Holder const& holder, gen::ItemRow const& row)
{
    auto const& columns = gen::item_domain.columns;
    std::string values;
    for (std::size_t i = 0; i < columns.size(); ++i)
        values += ", ?";
    auto statement = db.query(
        std::format("INSERT INTO item (holder_kind, holder_id, realm_id, {}) VALUES (?, ?, ?{})", rows::columns_of(gen::item_domain), values),
        holder.kind, holder.id, holder.realm);
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    if (auto const bound = rows::bind(*statement, 4, row); !bound)
        return bound;
    return statement->run().transform([](int) {});
}

// All of it but its number, at its place. What belongs to it stays.
Done update_item(store::Database& db, Holder const& holder, gen::ItemRow const& row)
{
    auto const& columns = gen::item_domain.columns;
    auto statement = db.query(std::format("UPDATE item SET holder_kind = ?, holder_id = ?, realm_id = ?, {} WHERE item_id = ?",
                                  rows::columns_of(gen::item_domain, "{} = ?")),
        holder.kind, holder.id, holder.realm);
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    if (auto const bound = rows::bind(*statement, 4, row); !bound)
        return bound;
    if (auto const bound = statement->bind_value(static_cast<int>(columns.size()) + 4, row.item_id); !bound)
        return bound;
    return statement->run().transform([](int) {});
}

template <class Row>
Done insert_belonging(store::Database& db, gen::RowDomain const& domain, std::vector<Row> const& all)
{
    if (all.empty())
        return {};
    std::string values;
    for (std::size_t i = 0; i < domain.columns.size(); ++i)
        values += i == 0 ? "?" : ", ?";
    auto statement = db.prepare(std::format("INSERT INTO {} ({}) VALUES ({})", domain.name, rows::columns_of(domain), values));
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    for (auto const& row : all)
    {
        statement->reset();
        if (auto const bound = rows::bind(*statement, 1, row); !bound)
            return bound;
        if (auto const done = statement->run(); !done)
            return cm::unexpected(done.error());
    }
    return {};
}

Done delete_belonging(store::Database& db, gen::RowDomain const& domain, std::int64_t item)
{
    return db.exec(std::format("DELETE FROM {} WHERE item_id = ?", domain.name), item).transform([](int) {});
}

template <class Keys>
Done delete_belonging(store::Database& db, gen::RowDomain const& domain, Keys const& items)
{
    for (auto const& key : items)
        if (auto const done = delete_belonging(db, domain, key.item_id); !done)
            return done;
    return {};
}

template <class Row>
Done read_belonging(
    store::Database& db, gen::RowDomain const& domain, Holder const& holder, std::optional<std::int64_t> only, std::vector<Row>& out)
{
    return store::each_row(
        db.query(std::format("SELECT {} FROM {} c JOIN item i ON i.item_id = c.item_id WHERE i.holder_kind = ? AND i.holder_id = ? AND "
                             "i.realm_id = ? AND (? = 0 OR i.item_id = ?)",
                     rows::columns_of(domain, "c.{}"), domain.name),
            holder.kind, holder.id, holder.realm, only.value_or(0), only.value_or(0)),
        [&](store::Statement const& row) { rows::read(row, out.emplace_back()); });
}

// --- What several writes ask of the items ---

struct Put
{
    std::size_t by = 0;
    gen::ItemRow const* row = nullptr;
    std::optional<Item> before; // nothing: it is new
};

class Work
{
public:
    Work(store::Database& db, MapOf const& map, std::span<msg::WriteEntry const> writes) : m_db(db), m_map(map), m_writes(writes) {}

    cm::expected<void, Fault> run()
    {
        // Every item is looked at before one is touched.
        for (auto const step : {&Work::look_at_puts, &Work::look_at_destroyed, &Work::look_at_bags, &Work::look_at_leaving,
                 &Work::look_at_belongings, &Work::write, &Work::write_belongings})
            if (auto const done = (this->*step)(); !done)
                return done;
        return {};
    }

private:
    using Checked = cm::expected<void, Fault>;

    static cm::unexpected<Fault> broken(Error error) { return cm::unexpected(Fault{std::move(error), 0, {}}); }
    static cm::unexpected<Fault> refuse(std::size_t culprit, std::string why) { return cm::unexpected(Fault{{}, culprit, std::move(why)}); }
    // A value or a place that the database refuses is the write's fault.
    static Checked checked(std::size_t by, Done const& done)
    {
        if (done)
            return {};
        if (done.error().kind == store::ErrorKind::constraint)
            return refuse(by, store::describe(done.error()));
        return broken(done.error());
    }

    [[nodiscard]] Holder owner(std::size_t write) const { return {HolderKind::character, m_writes[write].character, m_map.realm}; }
    // Which of these characters it is.
    [[nodiscard]] std::optional<std::size_t> one_of_them(Holder const& holder) const
    {
        for (std::size_t i = 0; i < m_writes.size(); ++i)
            if (owner(i) == holder)
                return i;
        return std::nullopt;
    }

    Checked look_at_puts()
    {
        for (std::size_t i = 0; i < m_writes.size(); ++i)
        {
            auto const& difference = m_writes[i].difference;
            for (auto const& row : difference.full_state ? difference.state.item : difference.changes.item.put)
            {
                if (row.container < 0)
                    return refuse(i, std::format("item {}: in no possible place", row.item_id));
                auto const found = find_item(m_db, row.item_id);
                if (!found)
                    return broken(found.error());
                auto const& before = *found;
                if (!before)
                {
                    auto const known = in_reserve(m_db, m_map.process, IdKind::item, row.item_id);
                    if (!known)
                        return broken(known.error());
                    if (!*known)
                        return refuse(i, std::format("item {}: it does not exist, and this map was not given this number", row.item_id));
                }
                else if (auto const from = one_of_them(before->place.holder); !from)
                    return refuse(i, std::format("item {}: somebody else has it", row.item_id));
                else if (*from != i)
                    m_leaving.emplace(row.item_id, *from);
                if (!m_put.emplace(row.item_id, Put{i, &row, before}).second)
                    return refuse(i, std::format("item {}: written twice", row.item_id));
            }
        }
        return {};
    }

    Checked look_at_destroyed()
    {
        for (std::size_t i = 0; i < m_writes.size(); ++i)
        {
            auto const& difference = m_writes[i].difference;
            std::vector<std::int64_t> gone;
            gone.reserve(difference.changes.item.deleted.size());
            for (auto const& key : difference.changes.item.deleted)
                gone.push_back(key.item_id);
            if (difference.full_state) // what the whole character does not have
            {
                auto const read = store::each_row(m_db.query("SELECT item_id FROM item WHERE holder_kind = ? AND holder_id = ? AND realm_id = ?",
                                                      HolderKind::character, m_writes[i].character, m_map.realm),
                    [&](store::Statement const& row) {
                        if (!m_put.contains(row.int64(0)))
                            gone.push_back(row.int64(0));
                    });
                if (!read)
                    return broken(read.error());
            }
            for (auto const id : gone)
            {
                if (m_put.contains(id) || m_destroyed.contains(id))
                    return refuse(i, std::format("item {}: both written and destroyed", id));
                auto const found = find_item(m_db, id);
                if (!found)
                    return broken(found.error());
                auto const& item = *found;
                if (!item)
                {
                    // Made and destroyed since the last write: never seen here.
                    auto const known = in_reserve(m_db, m_map.process, IdKind::item, id);
                    if (!known)
                        return broken(known.error());
                    if (!*known)
                        return refuse(i, std::format("item {}: destroyed, and it does not exist", id));
                    continue;
                }
                if (item->place.holder != owner(i))
                    return refuse(i, std::format("item {}: destroyed, and somebody else has it", id));
                m_destroyed.emplace(id, i);
                m_leaving.emplace(id, i);
            }
        }
        return {};
    }

    // Each bag that something is put in is the character's too, once all is written, and not itself in a bag.
    Checked look_at_bags()
    {
        for (auto const& [id, put] : m_put)
        {
            auto const bag = put.row->container;
            if (bag == 0)
                continue;
            auto const listed = m_put.find(bag);
            bool there = false;
            if (listed != m_put.end())
                there = bag != id && listed->second.by == put.by && listed->second.row->container == 0;
            else if (!m_destroyed.contains(bag))
            {
                auto const found = find_item(m_db, bag);
                if (!found)
                    return broken(found.error());
                auto const& item = *found;
                there = item && item->place.holder == owner(put.by) && item->place.container == 0;
            }
            if (!there)
                return refuse(put.by, std::format("item {}: in the bag {}, which the character does not have in its own slots", id, bag));
        }
        return {};
    }

    // What it holds goes elsewhere in the same writes, or it stays. The same for one that goes into a bag.
    Checked look_at_leaving()
    {
        auto bags = m_leaving;
        for (auto const& [id, put] : m_put)
            if (put.before && put.row->container != 0)
                bags.emplace(id, put.by);
        for (auto const& [bag, from] : bags)
        {
            std::optional<std::int64_t> left;
            auto const read = store::each_row(m_db.query("SELECT item_id FROM item WHERE holder_kind = ? AND holder_id = ? AND realm_id = ? AND "
                                                         "container = ?",
                                                  HolderKind::character, m_writes[from].character, m_map.realm, bag),
                [&](store::Statement const& row) {
                    if (!m_put.contains(row.int64(0)) && !m_destroyed.contains(row.int64(0)))
                        left = row.int64(0);
                });
            if (!read)
                return broken(read.error());
            if (left)
                return refuse(from, std::format("item {}: it goes with the item {} in it", bag, *left));
        }
        return {};
    }

    // What belongs to an item is written with an item of the character's.
    Checked look_at_belongings()
    {
        for (std::size_t i = 0; i < m_writes.size(); ++i)
        {
            auto const& changes = m_writes[i].difference.changes; // those of a whole character name its own items (msg::check)
            std::set<std::int64_t> written;
            std::set<std::int64_t> cleared;
            for (auto const& row : changes.item_enchantment.rows)
                written.insert(row.item_id);
            for (auto const& row : changes.item_spell_charge.rows)
                written.insert(row.item_id);
            for (auto const& row : changes.item_loot.rows)
                written.insert(row.item_id);
            for (auto const& row : changes.item_gift.put)
                written.insert(row.item_id);
            for (auto const* const keys : {&changes.item_enchantment.replaced, &changes.item_spell_charge.replaced, &changes.item_loot.replaced})
                for (auto const& key : *keys)
                    cleared.insert(key.item_id);
            for (auto const& key : changes.item_gift.deleted)
                cleared.insert(key.item_id);
            for (auto const id : cleared)
            {
                auto const gone = m_destroyed.find(id);
                if (written.contains(id) || gone == m_destroyed.end() || gone->second != i) // all of it goes with a destroyed one
                    written.insert(id);
            }
            for (auto const id : written)
            {
                auto const put = m_put.find(id);
                bool its_own = put != m_put.end() && put->second.by == i;
                if (put == m_put.end() && !m_destroyed.contains(id))
                {
                    auto const found = find_item(m_db, id);
                    if (!found)
                        return broken(found.error());
                    auto const& item = *found;
                    its_own = item && item->place.holder == owner(i);
                }
                if (!its_own)
                    return refuse(i, std::format("item {}: something of it is written, and the character does not have it", id));
            }
        }
        return {};
    }

    Checked write()
    {
        for (auto const& [id, by] : m_destroyed)
            if (auto const done = checked(by, m_db.exec("DELETE FROM item WHERE item_id = ?", id).transform([](int) {})); !done)
                return done;
        // Those that move leave their places first, each to one that is only its own: two may change places.
        for (auto const& [id, put] : m_put)
        {
            if (!put.before || put.before->place == ItemPlace{owner(put.by), put.row->container, put.row->slot})
                continue;
            auto const moved = m_db.exec("UPDATE item SET container = ? WHERE item_id = ?", -id, id).transform([](int) {});
            if (auto const done = checked(put.by, moved); !done)
                return done;
        }
        for (auto const& [id, put] : m_put)
        {
            auto const done = put.before ? update_item(m_db, owner(put.by), *put.row) : insert_item(m_db, owner(put.by), *put.row);
            if (auto const fine = checked(put.by, done); !fine)
                return fine;
        }
        return {};
    }

    Checked write_belongings()
    {
        for (std::size_t i = 0; i < m_writes.size(); ++i)
        {
            auto const& difference = m_writes[i].difference;
            auto const& changes = difference.changes;
            auto const& state = difference.state;
            auto const replace = [&](gen::RowDomain const& domain, auto const& cleared, auto const& all) -> Checked {
                if (auto const done = checked(i, delete_belonging(m_db, domain, cleared)); !done)
                    return done;
                return checked(i, insert_belonging(m_db, domain, all));
            };
            auto const both = [&](gen::RowDomain const& domain, auto const& whole, auto const& cleared, auto const& all) {
                return difference.full_state ? replace(domain, state.item, whole) : replace(domain, cleared, all);
            };
            // One row at most of each item: written over the one before.
            if (auto const done = checked(i, delete_belonging(m_db, gen::item_gift_domain, changes.item_gift.put)); !done)
                return done;
            if (auto const done = both(gen::item_gift_domain, state.item_gift, changes.item_gift.deleted, changes.item_gift.put); !done)
                return done;
            auto const sets = [&](gen::RowDomain const& domain, auto const& whole, auto const& change) {
                return both(domain, whole, change.replaced, change.rows);
            };
            if (auto const done = sets(gen::item_enchantment_domain, state.item_enchantment, changes.item_enchantment); !done)
                return done;
            if (auto const done = sets(gen::item_spell_charge_domain, state.item_spell_charge, changes.item_spell_charge); !done)
                return done;
            if (auto const done = sets(gen::item_loot_domain, state.item_loot, changes.item_loot); !done)
                return done;
        }
        return {};
    }

    store::Database& m_db;
    MapOf const& m_map;
    std::span<msg::WriteEntry const> m_writes;
    std::map<std::int64_t, Put> m_put;
    std::map<std::int64_t, std::size_t> m_destroyed; // by which write
    std::map<std::int64_t, std::size_t> m_leaving;   // from which character
};

bool about_items(msg::Difference const& difference)
{
    auto const& changes = difference.changes;
    return difference.full_state || !changes.item.empty() || !changes.item_enchantment.empty() || !changes.item_spell_charge.empty() ||
        !changes.item_gift.empty() || !changes.item_loot.empty();
}

} // namespace

cm::expected<std::optional<Item>, Error> find_item(store::Database& db, std::int64_t item)
{
    std::optional<Item> out;
    auto const read = store::each_row(
        db.query("SELECT holder_kind, holder_id, realm_id, container, slot, entry, stack_count FROM item WHERE item_id = ?", item),
        [&](store::Statement const& row) {
            Holder const holder{static_cast<HolderKind>(row.int64(0)), row.int64(1), row.int64(2)};
            out = Item{{holder, row.int64(3), row.int64(4)}, row.int64(5), row.int64(6)};
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<bool, Error> has_inside(store::Database& db, std::int64_t bag)
{
    // By its holder: the key of the table begins with it.
    auto const inside = db.scalar_int64("SELECT count(*) FROM item b JOIN item i ON i.holder_kind = b.holder_kind AND i.holder_id = b.holder_id "
                                        "AND i.realm_id = b.realm_id AND i.container = b.item_id WHERE b.item_id = ?",
        bag);
    if (!inside)
        return cm::unexpected(inside.error());
    return inside->value_or(0) != 0;
}

cm::expected<gen::ItemRows, Error> read_items(store::Database& db, Holder const& holder, std::optional<std::int64_t> only)
{
    gen::ItemRows out;
    auto const items = store::each_row(
        db.query(std::format("SELECT {} FROM item WHERE holder_kind = ? AND holder_id = ? AND realm_id = ? AND (? = 0 OR item_id = ?)",
                     rows::columns_of(gen::item_domain)),
            holder.kind, holder.id, holder.realm, only.value_or(0), only.value_or(0)),
        [&](store::Statement const& row) { rows::read(row, out.item.emplace_back()); });
    if (!items)
        return cm::unexpected(items.error());
    if (out.item.empty())
        return out;
    auto done = read_belonging(db, gen::item_enchantment_domain, holder, only, out.item_enchantment);
    if (done)
        done = read_belonging(db, gen::item_spell_charge_domain, holder, only, out.item_spell_charge);
    if (done)
        done = read_belonging(db, gen::item_gift_domain, holder, only, out.item_gift);
    if (done)
        done = read_belonging(db, gen::item_loot_domain, holder, only, out.item_loot);
    if (!done)
        return cm::unexpected(done.error());
    msg::rows::sort(out);
    return out;
}

cm::expected<void, Error> add_holder(store::Database& db, Holder const& holder)
{
    return db.exec("INSERT INTO item_holder (holder_kind, holder_id, realm_id) VALUES (?, ?, ?)", holder.kind, holder.id, holder.realm)
        .transform([](int) {});
}

cm::expected<void, Error> remove_holder(store::Database& db, Holder const& holder)
{
    return db.exec("DELETE FROM item_holder WHERE holder_kind = ? AND holder_id = ?", holder.kind, holder.id).transform([](int) {});
}

cm::expected<void, Error> destroy_items(store::Database& db, Holder const& holder)
{
    std::set<std::int64_t> texts;
    auto const read = store::each_row(
        db.query("SELECT text_id FROM item WHERE holder_kind = ? AND holder_id = ? AND text_id IS NOT NULL", holder.kind, holder.id),
        [&](store::Statement const& row) { texts.insert(row.int64(0)); });
    if (!read)
        return read;
    if (auto const gone = db.exec("DELETE FROM item WHERE holder_kind = ? AND holder_id = ?", holder.kind, holder.id); !gone)
        return cm::unexpected(gone.error());
    for (auto const text : texts)
        if (auto const gone = remove_unused_text(db, text); !gone)
            return gone;
    return {};
}

cm::expected<void, Error> remove_unused_text(store::Database& db, std::int64_t text)
{
    return db
        .exec("DELETE FROM item_text WHERE text_id = ? AND NOT EXISTS (SELECT 1 FROM item WHERE text_id = ?) AND NOT EXISTS (SELECT 1 FROM "
              "mail WHERE text_id = ?)",
            text, text, text)
        .transform([](int) {});
}

cm::expected<void, Error> move_item(store::Database& db, std::int64_t item, ItemPlace const& to)
{
    return db
        .exec("UPDATE item SET holder_kind = ?, holder_id = ?, realm_id = ?, container = ?, slot = ? WHERE item_id = ?", to.holder.kind,
            to.holder.id, to.holder.realm, to.container, to.slot, item)
        .transform([](int) {});
}

cm::expected<void, Fault> write_items(store::Database& db, MapOf const& map, std::span<msg::WriteEntry const> writes)
{
    if (std::ranges::none_of(writes, [](auto const& write) { return about_items(write.difference); }))
        return {};
    return Work{db, map, writes}.run();
}

cm::expected<Units, Error> units_of(store::Database& db, std::span<msg::WriteEntry const> writes)
{
    Units out;
    for (auto const& write : writes)
    {
        auto const read = store::each_row(
            db.query("SELECT entry, stack_count FROM item WHERE holder_kind = ? AND holder_id = ?", HolderKind::character, write.character),
            [&](store::Statement const& row) { out[row.int64(0)] += row.int64(1); });
        if (!read)
            return cm::unexpected(read.error());
    }
    return out;
}

} // namespace cm::vault
