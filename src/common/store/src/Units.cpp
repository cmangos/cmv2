// SPDX-License-Identifier: MIT
#include <cm/store/Units.h>

#include <format>

namespace cm::store
{

// A part of a transaction is a savepoint inside the one of the writer's job. SQLite and PostgreSQL stack two of the same name,
// and PostgreSQL's driver must know of ours (it keeps one of its own around each statement); MySQL forgets the first of two of
// the same name: there, each has the number of those it is inside of.
namespace detail
{

struct Parts
{
    static int& open(Database& db) noexcept { return db.m_open_parts; }
    static cm::expected<void, Error> tell(Database& db, std::string_view what)
    {
        return db.execute_script(std::format("{} cm_part_{}", what, open(db)));
    }
};

cm::expected<void, Error> begin_part(Database& db)
{
    ++Parts::open(db);
    auto begun = db.engine() == Engine::mysql ? Parts::tell(db, "SAVEPOINT") : db.savepoint();
    if (!begun)
        --Parts::open(db);
    return begun;
}

void undo_part(Database& db) noexcept
{
    // A failure here is the connection's or the disk's: the transaction itself fails next.
    if (db.engine() == Engine::mysql)
    {
        (void)Parts::tell(db, "ROLLBACK TO SAVEPOINT");
        (void)Parts::tell(db, "RELEASE SAVEPOINT");
    }
    else
    {
        (void)db.rollback_to_savepoint();
        (void)db.release_savepoint();
    }
    --Parts::open(db);
}

cm::expected<void, Error> end_part(Database& db)
{
    auto ended = db.engine() == Engine::mysql ? Parts::tell(db, "RELEASE SAVEPOINT") : db.release_savepoint();
    --Parts::open(db);
    return ended;
}

} // namespace detail

} // namespace cm::store
