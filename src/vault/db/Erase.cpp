// SPDX-License-Identifier: MIT
#include "vault/db/Erase.h"

#include "vault/db/Auctions.h"
#include "vault/db/Contacts.h"
#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"
#include "vault/db/Items.h"
#include "vault/db/Leases.h"
#include "vault/db/Mail.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace cm::vault
{

using store::Error;
using Why = Refusal::Why;

namespace
{

cm::unexpected<Refusal> refuse(Why why)
{
    return cm::unexpected(Refusal{.why = why, .problem = {}, .error = {}});
}

cm::unexpected<Refusal> refuse(Error const& error)
{
    return cm::unexpected(Refusal{.why = Why::database, .problem = {}, .error = error});
}

template <class T>
void add_all(std::vector<T>& to, std::vector<T>&& from)
{
    std::ranges::move(from, std::back_inserter(to));
}

void add_to(Echo& to, Echo&& from)
{
    add_all(to.news.contacts, std::move(from.news.contacts));
    add_all(to.news.groups, std::move(from.news.groups));
    add_all(to.news.guilds, std::move(from.news.guilds));
    add_all(to.news.tickets, std::move(from.news.tickets));
    add_all(to.told, std::move(from.told));
}

// Everything but the row that says who it is.
cm::expected<std::vector<Told>, Error> leave_everything(store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::int64_t now)
{
    auto told = erase_auctions(db, id, now); // they write it letters
    if (!told)
        return told;
    auto by_mail = erase_mail(db, id, now);
    if (!by_mail)
        return by_mail;
    add_all(*told, std::move(*by_mail));
    std::erase_if(*told, [id](Told const& one) { return std::int64_t{one.character} == id; });
    auto const left = contact_deleted(db, news, realm, id)
                          .and_then([&] { return group_member_deleted(db, news, id); })
                          .and_then([&] { return guild_member_deleted(db, news, id, now); })
                          .and_then([&] { return destroy_items(db, {HolderKind::character, id, realm}); })
                          .and_then([&] { return remove_holder(db, {HolderKind::character, id, realm}); });
    if (!left)
        return cm::unexpected(left.error());
    return told;
}

} // namespace

cm::expected<Gone, Refusal> erase_character(
    store::Database& db, Echo& echo, std::int64_t realm, std::int64_t id, std::int64_t now, bool must_be_deleted)
{
    Echo own;
    auto done = store::atomically(
        db,
        [&]() -> cm::expected<Gone, Refusal> {
            // Its row alone: one that lacks another must be erased too.
            std::optional<Gone> found;
            bool deleted = false;
            auto const read = store::each_row(
                db.query("SELECT account_id, name, deleted_at FROM character_identity WHERE character_id = ? AND realm_id = ?", id, realm),
                [&](store::Statement const& row) {
                    found = Gone{id, row.int64(0), row.text(1)};
                    deleted = !row.is_null(2);
                });
            if (!read)
                return refuse(read.error());
            if (!found)
                return refuse(Why::not_found);
            if (must_be_deleted && !deleted)
                return refuse(Why::not_deleted);
            auto const lease = find_lease(db, id);
            if (!lease)
                return refuse(lease.error());
            if (lease->process != 0)
                return refuse(Why::in_play);
            auto told = leave_everything(db, own.news, realm, id, now);
            if (!told)
                return refuse(told.error());
            own.told = std::move(*told);
            // Its name, its place, its progress, its lease go with it.
            if (auto const gone = db.exec("DELETE FROM character_identity WHERE character_id = ?", id); !gone)
                return refuse(gone.error());
            return *found;
        },
        [](Error const& error) { return Refusal{.why = Why::database, .problem = {}, .error = error}; });
    if (done)
        add_to(echo, std::move(own));
    return done;
}

cm::expected<ErasedSome, Refusal> erase_account(
    store::Database& db, Echo& echo, std::int64_t realm, std::int64_t account, std::int64_t now, std::int64_t limit)
{
    Echo own;
    auto done = store::atomically(
        db,
        [&]() -> cm::expected<ErasedSome, Refusal> {
            std::vector<std::int64_t> ids;
            auto const read = store::each_row(db.query("SELECT character_id FROM character_identity WHERE account_id = ? AND realm_id = ? "
                                                       "ORDER BY character_id LIMIT ?",
                                                  account, realm, limit),
                [&](store::Statement const& row) { ids.push_back(row.int64(0)); });
            if (!read)
                return refuse(read.error());
            for (auto const id : ids)
                if (auto const gone = erase_character(db, own, realm, id, now, false); !gone)
                    return cm::unexpected(gone.error());
            return ErasedSome{.characters = ids.size(), .more = std::ssize(ids) == limit};
        },
        [](Error const& error) { return Refusal{.why = Why::database, .problem = {}, .error = error}; });
    if (done)
        add_to(echo, std::move(own));
    return done;
}

cm::expected<std::int64_t, Error> deleted_before(store::Database& db, std::int64_t realm, std::int64_t before)
{
    return db.scalar_int64("SELECT count(*) FROM character_identity WHERE deleted_at <= ? AND realm_id = ?", before, realm)
        .transform([](auto const& count) { return count.value_or(0); });
}

cm::expected<ErasedOld, Error> erase_deleted(store::Database& db, Echo& echo, std::int64_t realm, std::int64_t before, std::int64_t now,
    LookedAt const& after, std::int64_t limit)
{
    ErasedOld out;
    out.last = after;
    std::vector<LookedAt> old;
    auto const read = store::each_row(
        db.query("SELECT deleted_at, character_id FROM character_identity WHERE deleted_at <= ? AND realm_id = ? AND (deleted_at > ? OR "
                 "(deleted_at = ? AND character_id > ?)) ORDER BY deleted_at, character_id LIMIT ?",
            before, realm, after.expire_at, after.expire_at, after.id, limit),
        [&](store::Statement const& row) { old.push_back({row.int64(0), row.int64(1)}); });
    if (!read)
        return cm::unexpected(read.error());
    out.more = std::ssize(old) == limit;
    for (auto const& one : old)
    {
        out.last = one;
        auto const gone = erase_character(db, echo, realm, one.id, now, true);
        if (gone)
            ++out.characters;
        else if (gone.error().why == Why::database && gone.error().error.kind != store::ErrorKind::constraint)
            return cm::unexpected(gone.error().error); // of the database itself: none of these is kept, and all are done again
        else
            out.damaged.push_back({one.id, gone.error().why == Why::in_play ? "a map holds it" : gone.error().error.message});
    }
    return out;
}

} // namespace cm::vault
