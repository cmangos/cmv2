// SPDX-License-Identifier: MIT
#include "vault/db/Saves.h"

#include "vault/db/Groups.h"
#include "vault/db/Items.h"
#include "vault/db/Mail.h"
#include "vault/db/Rows.h"

#include <cm/link/DurableInbox.h>
#include <cm/link/msg/RowOps.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
namespace gen = link::msg::gen;
using rows::Done;
using store::Error;

namespace
{

// --- Rows ---

// The one row a character has in a table, written whole. The columns the store keeps there stay as they are.
template <class Row>
Done put_row(store::Database& db, gen::RowDomain const& domain, std::int64_t character, Row const& row)
{
    auto statement = db.query(store::Database::upsert_sql(db.engine(), domain.name, "character_id", rows::columns_of(domain)), character);
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    if (auto const bound = rows::bind(*statement, 2, row); !bound)
        return bound;
    return statement->run().transform([](int) {});
}

template <class Row>
Done read_row(store::Database& db, gen::RowDomain const& domain, std::int64_t character, std::optional<Row>& out)
{
    return store::each_row(
        db.query(std::format("SELECT {} FROM {} WHERE character_id = ?", rows::columns_of(domain), domain.name), character),
        [&](store::Statement const& row) { rows::read(row, out.emplace()); });
}

template <class Row>
Done put_change(store::Database& db, gen::RowDomain const& domain, std::int64_t character, gen::OneChange<Row> const& change)
{
    // Its deletion is refused before (msg::check): every character has it.
    return change.op == gen::OneOp::put ? put_row(db, domain, character, change.row) : Done{};
}

Done put_changes(store::Database& db, std::int64_t character, gen::CharacterChanges const& changes)
{
    if (auto const place = put_change(db, gen::character_place_domain, character, changes.character_place); !place)
        return place;
    return put_change(db, gen::character_progress_domain, character, changes.character_progress);
}

// Every character has these two. Its items are written after, with those of the others (write_items).
Done put_all(store::Database& db, std::int64_t character, gen::CharacterRows const& rows)
{
    if (rows.character_place)
        if (auto const place = put_row(db, gen::character_place_domain, character, *rows.character_place); !place)
            return place;
    return rows.character_progress ? put_row(db, gen::character_progress_domain, character, *rows.character_progress) : Done{};
}

Done read_rows(store::Database& db, Holder const& character, gen::CharacterRows& out)
{
    if (auto const place = read_row(db, gen::character_place_domain, character.id, out.character_place); !place)
        return place;
    if (auto const progress = read_row(db, gen::character_progress_domain, character.id, out.character_progress); !progress)
        return progress;
    auto items = read_items(db, character);
    if (!items)
        return cm::unexpected(items.error());
#define CM_VAULT_GIVE(table) out.table = std::move(items->table);
    CM_LINK_ITEM_DOMAINS(CM_VAULT_GIVE)
#undef CM_VAULT_GIVE
    return {};
}

constexpr bool is_kept(std::uint8_t domain)
{
    constexpr std::array kept{gen::domain::character_place, gen::domain::character_progress, gen::domain::item,
        gen::domain::item_enchantment, gen::domain::item_spell_charge, gen::domain::item_gift, gen::domain::item_loot};
    return std::ranges::find(kept, domain) != kept.end();
}

// --- What a write may carry ---

std::string_view name_of(std::uint8_t domain)
{
    auto const* const known = gen::find_row_domain(domain);
    return known != nullptr ? known->name : std::string_view{"its rows"};
}

std::string describe(gen::RowProblem const& problem)
{
    using enum gen::RowFault;
    auto const name = name_of(problem.domain);
    auto const* const domain = gen::find_row_domain(problem.domain);
    switch (problem.fault)
    {
    case none: break;
    case domain_not_in_version: return std::format("{}: not in this version of the game", name);
    case column_not_in_version:
        return std::format("{}.{}: not in this version of the game", name,
            domain != nullptr && problem.column >= 0 ? domain->columns[static_cast<std::size_t>(problem.column)].name : "?");
    case required_missing: return std::format("{}: missing, and every character has it", name);
    case key_twice: return std::format("{}: twice the same row", name);
    case put_and_deleted: return std::format("{}: a row both written and deleted", name);
    case orphan: return std::format("{}: a row whose parent is not there", name);
    case state_and_changes: return "the whole character and changes in one write";
    case converted_without_state: return "converted, without the whole character";
    }
    return {};
}

template <class Rows>
std::string_view not_kept(Rows const& rows)
{
#define CM_VAULT_NOT_KEPT(table)                                                                                                           \
    if (!is_kept(gen::table##_domain.id) && !gen::wire::is_empty(rows.table))                                                              \
        return gen::table##_domain.name;
    CM_LINK_ROW_DOMAINS(CM_VAULT_NOT_KEPT)
#undef CM_VAULT_NOT_KEPT
    return {};
}

// Why the character cannot hold it; empty: it can.
std::string wrong_with(msg::Difference const& write, link::Expansion expansion)
{
    if (auto const problem = msg::check(write, expansion))
        return describe(problem);
    if (write.converted)
        return "converted, and it had nothing to convert";
    if (auto const name = write.full_state ? not_kept(write.state) : not_kept(write.changes); !name.empty())
        return std::format("{}: the store has no table for it yet", name);
    return {};
}

// --- Numbers ---

link::Numbered number_of(msg::WriteEntry const& write)
{
    return {.entity = write.character, .epoch = write.epoch, .seq = write.seq};
}

Answer refusal(Lease const& lease, MapOf const& map, link::Numbered const& write)
{
    if (write.epoch < lease.epoch)
        return {.verdict = Verdict::stale_epoch};
    if (write.epoch > lease.epoch)
        return {};
    if (lease.set_aside)
        return {.verdict = Verdict::invalid, .why = "it is set aside"};
    // Given back since, and nobody else had it: its last writes, sent again by a map that heard nothing, were applied.
    bool const gave_it_back = lease.process == 0 && write.seq != 0 && write.seq <= lease.last_seq;
    if (lease.process != map.process && !gave_it_back)
        return {.verdict = Verdict::not_holder};
    if (write.seq == 0)
        return {.verdict = Verdict::invalid, .why = "a write without a number"};
    if (write.seq <= lease.last_seq)
        return {.verdict = Verdict::applied, .last_applied = lease.last_seq};
    return {.verdict = Verdict::gap, .last_applied = lease.last_seq};
}

// Several that were written together, sent again by a map that heard nothing, one of them gone elsewhere since: one that is still
// there and has its number says that all were written. Refused, the map would undo for that one what the other kept.
cm::expected<bool, Error> written_before(store::Database& db, MapOf const& map, std::span<msg::WriteEntry const> writes)
{
    bool one_is = false;
    for (auto const& write : writes)
    {
        auto const lease = find_lease(db, write.character);
        if (!lease)
            return cm::unexpected(lease.error());
        auto const verdict = refusal(*lease, map, number_of(write)).verdict;
        one_is = one_is || verdict == Verdict::applied;
        if (verdict != Verdict::applied && verdict != Verdict::stale_epoch && verdict != Verdict::not_holder)
            return false;
    }
    return one_is;
}

cm::expected<std::int64_t, Error> money_of(store::Database& db, std::span<msg::WriteEntry const> writes)
{
    std::int64_t sum = 0;
    for (auto const& write : writes)
    {
        auto const money = db.scalar_int64("SELECT money FROM character_progress WHERE character_id = ?", write.character);
        if (!money)
            return cm::unexpected(money.error());
        sum += money->value_or(0);
    }
    return sum;
}

// Why nothing of these writes was kept.
struct Undone
{
    std::optional<Error> error; // the database's own
    std::size_t culprit = 0;
    Answer answer;
};

cm::unexpected<Undone> undone(Error error)
{
    return cm::unexpected(Undone{.error = std::move(error), .culprit = 0, .answer = {}});
}

cm::unexpected<Undone> undone(std::size_t culprit, std::string why)
{
    return cm::unexpected(Undone{.error = {}, .culprit = culprit,
        .answer = {.verdict = Verdict::invalid, .why = std::move(why)}});
}

cm::expected<std::vector<Answer>, Undone> save_all(store::Database& db, News& news, MapOf const& map, std::span<msg::WriteEntry const> writes,
    std::span<msg::ItemUnits const> consumed, std::int64_t now)
{
    std::vector<Answer> answers;
    std::size_t fresh = 0;
    std::optional<std::size_t> first_fresh;
    for (std::size_t i = 0; i < writes.size(); ++i)
    {
        auto numbered = take_number(db, map, number_of(writes[i]), {.whole = writes[i].difference.full_state, .last = writes[i].difference.release});
        if (!numbered)
            return undone(numbered.error());
        if (numbered->answer.verdict != Verdict::applied)
            return cm::unexpected(Undone{.error = {}, .culprit = i, .answer = std::move(numbered->answer)});
        if (numbered->fresh)
        {
            ++fresh;
            first_fresh = first_fresh.value_or(i);
        }
        answers.push_back(std::move(numbered->answer));
    }
    if (fresh == 0)
        return answers;
    if (fresh != writes.size()) // no map sends that: what goes together was applied together
        return cm::unexpected(Undone{.error = {}, .culprit = *first_fresh,
            .answer = {.verdict = Verdict::gap, .last_applied = writes[*first_fresh].seq - 1}});

    // What goes from one to the other is neither made nor lost.
    bool const together = writes.size() > 1 || !consumed.empty();
    std::int64_t before = 0;
    Units units;
    if (together)
    {
        for (std::size_t i = 1; i < writes.size(); ++i)
            if (std::ranges::contains(writes.first(i), writes[i].character, &msg::WriteEntry::character))
                return undone(i, "twice in the same writes");
        auto const money = money_of(db, writes);
        if (!money)
            return undone(money.error());
        before = *money;
        auto had = units_of(db, writes);
        if (!had)
            return undone(had.error());
        units = std::move(*had);
    }
    for (std::size_t i = 0; i < writes.size(); ++i)
    {
        auto const& write = writes[i];
        if (auto why = wrong_with(write.difference, map.expansion); !why.empty())
            return undone(i, std::move(why));
        auto put = write.difference.full_state ? put_all(db, write.character, write.difference.state)
                                               : put_changes(db, write.character, write.difference.changes);
        if (put && write.difference.logout)
            put = db.exec("UPDATE character_progress SET logout_at = ? WHERE character_id = ?", now, write.character).transform([](int) {});
        if (!put && put.error().kind == store::ErrorKind::constraint)
            return undone(i, store::describe(put.error()));
        if (!put)
            return undone(put.error());
        if (write.difference.logout && write.difference.quit && msg::who_quits_leaves_its_party(map.expansion))
            if (auto left = group_member_quit(db, news, write.character); !left)
                return undone(left.error());
    }
    if (auto items = write_items(db, map, writes); !items)
    {
        auto& fault = items.error();
        return fault.error ? undone(std::move(*fault.error)) : undone(fault.culprit, std::move(fault.why));
    }
    if (together)
    {
        auto const after = money_of(db, writes);
        if (!after)
            return undone(after.error());
        if (*after != before)
            return undone(0, std::format("the money they have together went from {} to {}", before, *after));
        auto const have = units_of(db, writes);
        if (!have)
            return undone(have.error());
        for (auto const& [entry, count] : *have)
            units[entry] -= count;
        for (auto const& one : consumed)
            units[one.entry] -= one.count;
        for (auto const& [entry, lost] : units)
            if (lost != 0)
                return undone(0, std::format("of the items {} they have together, {} are {}", entry, std::abs(lost), lost > 0 ? "lost" : "made"));
    }
    return answers;
}

} // namespace

cm::expected<Numbering, Error> take_number(store::Database& db, MapOf const& map, link::Numbered const& write, WriteKind kind)
{
    auto const character = static_cast<std::int64_t>(write.entity);
    auto const taken = write.seq == 0
        ? cm::expected<int, Error>{0}
        : db.exec(std::format("UPDATE character_lease SET last_seq = ?, needs_full = 0{} WHERE character_id = ? AND process_id = ? AND "
                              "epoch = ? AND set_aside_at IS NULL AND {}",
                      kind.last ? ", process_id = NULL" : "", kind.whole ? "last_seq < ?" : "last_seq = ? AND needs_full = 0"),
              write.seq, character, to_db(map.process), to_db(write.epoch), kind.whole ? write.seq : write.seq - 1);
    if (!taken)
        return cm::unexpected(taken.error());
    if (*taken != 0)
        return Numbering{true, {.verdict = Verdict::applied, .last_applied = write.seq, .released = kind.last}};
    auto const lease = find_lease(db, character);
    if (!lease)
        return cm::unexpected(lease.error());
    return Numbering{false, refusal(*lease, map, write)};
}

cm::expected<void, Error> ask_for_the_whole(store::Database& db, MapOf const& map, link::Numbered const& write)
{
    return db
        .exec("UPDATE character_lease SET needs_full = 1 WHERE character_id = ? AND process_id = ? AND epoch = ?",
            static_cast<std::int64_t>(write.entity), to_db(map.process), to_db(write.epoch))
        .transform([](int) {});
}

cm::expected<std::vector<Answer>, Error> save(store::Database& db, News& news, MapOf const& map, std::span<msg::WriteEntry const> writes,
    std::span<msg::ItemUnits const> consumed, std::int64_t now)
{
    News what_changed; // said only if it is kept
    auto kept = store::atomically(db, [&] { return save_all(db, what_changed, map, writes, consumed, now); },
        [](Error const& error) { return Undone{.error = error, .culprit = 0, .answer = {}}; });
    if (kept)
    {
        std::ranges::move(what_changed.groups, std::back_inserter(news.groups));
        return std::move(*kept);
    }
    auto& why = kept.error();
    if (why.error)
        return cm::unexpected(std::move(*why.error));

    std::vector<Answer> answers(writes.size());
    auto const before = written_before(db, map, writes);
    if (!before)
        return cm::unexpected(before.error());
    if (*before)
    {
        for (std::size_t i = 0; i < writes.size(); ++i)
            answers[i] = {.verdict = Verdict::applied, .last_applied = writes[i].seq};
        return answers;
    }

    // Nothing of them was kept. What is refused for good says so; the others are asked for the whole of their character.
    for (std::size_t i = 0; i < writes.size(); ++i)
    {
        auto const& write = writes[i];
        if (i == why.culprit)
            answers[i] = why.answer;
        else if (why.answer.verdict != Verdict::not_known)
        {
            auto const lease = find_lease(db, write.character);
            if (!lease)
                return cm::unexpected(lease.error());
            answers[i] = refusal(*lease, map, number_of(write));
            if (answers[i].verdict == Verdict::applied) // applied before, or would have been
                answers[i] = {.verdict = Verdict::gap, .last_applied = lease->last_seq};
        }
        auto const marked = answers[i].verdict != Verdict::gap
            ? cm::expected<void, Error>{}
            : ask_for_the_whole(db, map, number_of(write));
        if (!marked)
            return cm::unexpected(marked.error());
    }
    if (why.answer.verdict != Verdict::invalid)
        return answers;
    auto const culprit = writes[why.culprit].character;
    auto const lease = find_lease(db, culprit);
    if (!lease)
        return cm::unexpected(lease.error());
    if (!lease->set_aside)
        if (auto const done = set_aside(db, culprit, why.answer.why, now); !done)
            return cm::unexpected(done.error());
    return answers;
}

cm::expected<msg::CharacterImageReply, Error> load(store::Database& db, MapOf const& map, std::int64_t character, Epoch epoch, std::int64_t now)
{
    msg::CharacterImageReply out;
    auto const answer = [&](msg::LoadResult result) {
        out.result = result;
        return out;
    };
    std::optional<std::int64_t> realm;
    auto& identity = out.image.identity;
    auto const read = store::each_row(
        db.query("SELECT realm_id, account_id, name, race, class, gender, skin, face, hair_style, hair_color, facial_style FROM "
                 "character_identity WHERE character_id = ? AND deleted_at IS NULL",
            character),
        [&](store::Statement const& row) {
            auto const byte = [&](int column) { return static_cast<std::uint8_t>(row.int64(column)); };
            realm = row.int64(0);
            identity.guid = static_cast<std::uint32_t>(character);
            identity.realm = byte(0);
            identity.account = static_cast<std::uint32_t>(row.int64(1));
            identity.name = row.text(2);
            identity.race = byte(3);
            identity.class_id = byte(4);
            identity.gender = byte(5);
            identity.appearance = {byte(6), byte(7), byte(8), byte(9), byte(10)};
        });
    if (!read)
        return cm::unexpected(read.error());
    if (!realm)
        return answer(msg::LoadResult::not_found);
    if (*realm != map.realm)
        return answer(msg::LoadResult::wrong_realm);
    auto const lease = find_lease(db, character);
    if (!lease)
        return cm::unexpected(lease.error());
    if (lease->set_aside)
        return answer(msg::LoadResult::quarantined);
    if (epoch < lease->epoch)
        return answer(msg::LoadResult::stale_epoch);
    if (lease->process != map.process || epoch != lease->epoch)
        return answer(msg::LoadResult::not_holder);
    if (auto const rows = read_rows(db, {HolderKind::character, character, map.realm}, out.image.rows); !rows)
        return cm::unexpected(rows.error());
    auto const letters = mail_summary(db, character, now);
    if (!letters)
        return cm::unexpected(letters.error());
    out.image.mail = *letters;
    out.image.epoch = epoch;
    out.image.next_seq = lease->last_seq + 1;
    return answer(msg::LoadResult::ok);
}

} // namespace cm::vault
