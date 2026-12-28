// SPDX-License-Identifier: MIT
#include <cm/store/Units.h>

namespace cm::store
{

// A part of a transaction is a savepoint inside the one of the writer's job. SQLite and PostgreSQL stack two of the same name,
// and PostgreSQL's driver must know of ours (it keeps one of its own around each statement); MySQL forgets the first of two of
// the same name, so ours has another one there.
namespace detail
{

cm::expected<void, Error> begin_part(Database& db)
{
    return db.engine() == Engine::mysql ? db.execute_script("SAVEPOINT cm_part") : db.savepoint();
}

void undo_part(Database& db) noexcept
{
    // A failure here is the connection's or the disk's: the transaction itself fails next.
    if (db.engine() == Engine::mysql)
    {
        (void)db.execute_script("ROLLBACK TO SAVEPOINT cm_part");
        (void)db.execute_script("RELEASE SAVEPOINT cm_part");
        return;
    }
    (void)db.rollback_to_savepoint();
    (void)db.release_savepoint();
}

cm::expected<void, Error> end_part(Database& db)
{
    return db.engine() == Engine::mysql ? db.execute_script("RELEASE SAVEPOINT cm_part") : db.release_savepoint();
}

} // namespace detail

} // namespace cm::store
