// SPDX-License-Identifier: MIT
// Commands waiting for their receiver: a command caused by a durable change is written **in the same transaction** as
// that change, so a ban committed just before a crash still kicks the player after the restart. This knows nothing of the
// link between the processes: a command is (target, opcode, encoded payload) under an id that is unique for the database
// and never used again, taken from a counter in the same transaction (Counter.h), or given by the caller.
//
// One writer job for the cause and its command (its body may run again):
//
//     .body = [=](Database& db) -> cm::expected<void, Error> {
//         if (auto banned = ban(db, account); !banned) return banned;
//         auto id = PendingCommands::add_counted(db, relay, raw(msg::Kick::opcode), encoded_kick, now);
//         if (!id) return cm::unexpected(id.error());
//         *kick_id = *id;
//         return {};
//     },
//     // Once acked, or at the receiver's confirmed death: PendingCommands::post_remove(writer, id), post_remove_target.
//     // At start-up, before serving: every row of PendingCommands::load(db) is sent again.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/StoredCommand.h>
#include <cm/store/Tables.h>
#include <cm/store/Writer.h>

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace cm::store
{

class PendingCommands
{
public:
    // For the program's migrations.
    [[nodiscard]] static Table table();
    [[nodiscard]] static Index index();

    // The counter add_counted() takes its ids from.
    static constexpr std::string_view counter_name = "command";

    // In the caller's transaction: stores a command under `id` (fresh: a used id is refused, ErrorKind::constraint).
    static cm::expected<void, Error> add(Database& db, std::uint64_t id, std::uint64_t target, std::uint16_t opcode,
        std::span<const std::uint8_t> payload, std::int64_t created_at);
    // The same, the id taken from the counter `counter` (Counter.h) in the same transaction; returns it.
    [[nodiscard]] static cm::expected<std::uint64_t, Error> add_counted(Database& db, std::uint64_t target,
        std::uint16_t opcode, std::span<const std::uint8_t> payload, std::int64_t created_at,
        std::string_view counter = counter_name);
    // True if the row was there.
    static cm::expected<bool, Error> remove(Database& db, std::uint64_t id);
    // Every command for `target` (its confirmed death): the number removed.
    static cm::expected<int, Error> remove_target(Database& db, std::uint64_t target);
    // Every pending command, in id order.
    [[nodiscard]] static cm::expected<std::vector<StoredCommand>, Error> load(Database& db);

    // The same, as writer jobs (an ack is not urgent: it commits with the next batch).
    static Ticket post_remove(Writer& writer, std::uint64_t id);
    static Ticket post_remove_target(Writer& writer, std::uint64_t target);
};

} // namespace cm::store
