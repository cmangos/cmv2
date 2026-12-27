// SPDX-License-Identifier: MIT
#include <cm/store/PendingCommands.h>

#include <cm/store/Counter.h>

namespace cm::store
{

namespace
{

// Integers are signed 64-bit on every engine: ids and targets travel through their bit pattern.
std::int64_t to_db(std::uint64_t value)
{
    return static_cast<std::int64_t>(value);
}

std::uint64_t from_db(std::int64_t value)
{
    return static_cast<std::uint64_t>(value);
}

} // namespace

Table PendingCommands::table()
{
    return store::table("pending_command",
        {integer("command_id").primary_key(), integer("target_id"), integer("opcode").between(1, 65535), blob("payload"),
            integer("created_at")});
}

Index PendingCommands::index()
{
    return store::index("ix_pending_command__target_id", "pending_command", {"target_id"});
}

cm::expected<void, Error> PendingCommands::add(Database& db, std::uint64_t id, std::uint64_t target,
    std::uint16_t opcode, std::span<const std::uint8_t> payload, std::int64_t created_at)
{
    if (opcode == 0)
        return cm::unexpected(Error{ErrorKind::constraint, 0, "a command's opcode is 1 to 65535"});
    auto const inserted = db.exec(
        "INSERT INTO pending_command (command_id, target_id, opcode, payload, created_at) VALUES (?, ?, ?, ?, ?)",
        to_db(id), to_db(target), opcode, payload, created_at);
    if (!inserted)
        return cm::unexpected(inserted.error());
    return {};
}

cm::expected<std::uint64_t, Error> PendingCommands::add_counted(Database& db, std::uint64_t target,
    std::uint16_t opcode, std::span<const std::uint8_t> payload, std::int64_t created_at, std::string_view counter)
{
    auto const id = next_counter(db, counter);
    if (!id)
        return cm::unexpected(id.error());
    if (auto const added = add(db, from_db(*id), target, opcode, payload, created_at); !added)
        return cm::unexpected(added.error());
    return from_db(*id);
}

cm::expected<bool, Error> PendingCommands::remove(Database& db, std::uint64_t id)
{
    auto const removed = db.exec("DELETE FROM pending_command WHERE command_id = ?", to_db(id));
    if (!removed)
        return cm::unexpected(removed.error());
    return *removed > 0;
}

cm::expected<int, Error> PendingCommands::remove_target(Database& db, std::uint64_t target)
{
    return db.exec("DELETE FROM pending_command WHERE target_id = ?", to_db(target));
}

cm::expected<std::vector<StoredCommand>, Error> PendingCommands::load(Database& db)
{
    auto statement = db.query(
        "SELECT command_id, target_id, opcode, payload, created_at FROM pending_command ORDER BY command_id");
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    std::vector<StoredCommand> out;
    while (true)
    {
        auto const row = statement->next();
        if (!row)
            return cm::unexpected(row.error());
        if (!*row)
            break;
        auto const payload = statement->blob(3);
        out.push_back(StoredCommand{from_db(statement->int64(0)), from_db(statement->int64(1)),
            static_cast<std::uint16_t>(statement->int64(2)), std::vector<std::uint8_t>(payload.begin(), payload.end()),
            statement->int64(4)});
    }
    return out;
}

Ticket PendingCommands::post_remove(Writer& writer, std::uint64_t id)
{
    Job job;
    job.body = [id](Database& db) -> cm::expected<void, Error> { return remove(db, id).transform([](bool) {}); };
    job.bytes = 64;
    return writer.post(std::move(job));
}

Ticket PendingCommands::post_remove_target(Writer& writer, std::uint64_t target)
{
    Job job;
    job.body = [target](Database& db) -> cm::expected<void, Error> {
        return remove_target(db, target).transform([](int) {});
    };
    job.bytes = 64;
    return writer.post(std::move(job));
}

} // namespace cm::store
