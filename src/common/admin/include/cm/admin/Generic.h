// SPDX-License-Identifier: MIT
// The handlers of the generic commands every service answers the same way (Commands.h, `generic`): setting.get,
// setting.set, setting.reset and setting.list over the service's own settings table (cm/store/Settings.h), and
// status. api.commands and api.ping are the dispatcher's.
//
//     cm::admin::add_setting_commands(dispatcher, {db, settings, now, applies_live, on_changed});
//     cm::admin::add_status_command(dispatcher, {&db, schema, [&] { return service_status(); }});
//
// A service with a writer thread (store::Writer: the only connection that writes, never waiting for a lock) has
// the setting writes run there, like every other write of the service, instead of on `db`:
//
//     cm::admin::add_setting_commands(dispatcher, {.db = db, .settings = live, ...,
//         .write = cm::admin::through_writer(writer), .lock = &live_mutex});
#pragma once

#include <cm/admin/Dispatcher.h>

#include <cm/bytes/Expected.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>
#include <cm/store/Writer.h>

#include <boost/json/object.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace cm::admin
{

// One write of setting.set or setting.reset, on the connection it is given (the writer's). It holds its own data: it
// may run late, or more than once (a writer runs its batch again after a disk error), and leaves the running
// service's settings alone (they change once the write is durable).
using SettingWrite = std::function<cm::expected<void, store::Error>(store::Database& db)>;

// Runs a setting write where the service writes, and returns once it is durable: an error when it failed, or could
// not be made durable (a degraded or stopped writer, no answer in time: ErrorKind::busy, which the API says
// `unavailable`).
using SettingWriter = std::function<cm::expected<void, store::Error>(SettingWrite write)>;

// The same without waiting: gives the write away, and calls `done` once, on the service's thread, when it is durable or failed.
// Preferred by a service whose thread has others to serve: setting.set and setting.reset are then answered later, one at a time.
using SettingLater = std::function<void(SettingWrite write, std::function<void(cm::expected<void, store::Error>)> done)>;

struct SettingsContext
{
    // The connection of the writes when there is no `write` (a program without a writer thread, tests); unused
    // otherwise.
    store::Database& db;
    store::Settings& settings; // the running service's, kept in step with the table
    std::function<std::int64_t()> now; // Unix time, for updated_at
    // Whether a change applies to the running service at once ("now") or at its next start ("next_start"); nothing:
    // always at once.
    std::function<bool(std::string_view key)> applies_live;
    // Applies a changed setting to the running service; returns warnings for the reply (a log file that cannot be
    // opened...). Nothing: no live change. Called with `lock` held, `settings` already changed.
    std::function<std::vector<std::string>(std::string_view key)> on_changed;
    // Where setting.set and setting.reset write: through the service's writer (through_writer), so that a second
    // connection never takes the write lock from it. Nothing: on `db`, at once.
    SettingWriter write{}; // NOLINT(readability-redundant-member-init): GCC wants it
    // Held while the commands read or change `settings`, when other threads read them too. Nothing: no lock.
    std::mutex* lock = nullptr;
    SettingLater write_later{}; // NOLINT(readability-redundant-member-init): instead of `write`
};

// Registers setting.get, setting.set, setting.reset and setting.list. The database, the settings, the lock and what
// `write` uses must outlive the dispatcher. The commands run one at a time (one API thread).
void add_setting_commands(Dispatcher& dispatcher, SettingsContext context);

// A SettingWriter over a store::Writer: posts the write as an urgent job and waits for its commit, `wait` at most.
// A writer that is not healthy refuses at once (busy: the API says `unavailable`, try again).
[[nodiscard]] SettingWriter through_writer(store::Writer& writer,
    std::chrono::milliseconds wait = std::chrono::seconds{10});

// One setting as the replies show it: key, value, default, is_default, type, description, updated_at, applies, and
// min/max or choices when it has them.
[[nodiscard]] boost::json::object setting_json(store::Settings::Entry const& entry, bool applies_live);

struct StatusContext
{
    // The service's database, described under "database" (engine, schema, latest_schema; SQLite: path, size,
    // journal_size); nothing: a service without one.
    store::Database* db = nullptr;
    store::Schema schema{};
    // The service's own members (version, pid, uptime, connections, counters, totals...).
    std::function<cm::expected<boost::json::object, ApiError>()> service_part;
};

// Registers status: the service's part, then "service", "api_version" (Envelope.h `version`) and "database" (brief: its place only,
// nothing is read).
void add_status_command(Dispatcher& dispatcher, StatusContext context);

// The same part in a brief status: engine and path (a server: its address, never the password).
[[nodiscard]] boost::json::object database_place(store::Place const& place);

// The part of status about a database.
[[nodiscard]] cm::expected<boost::json::object, ApiError> database_status(
    store::Database& db, store::Schema const& schema);

// A database error as the API says it: busy → unavailable (try again), a constraint → conflict, anything else →
// internal.
[[nodiscard]] ApiError from_store(store::Error const& error);

} // namespace cm::admin
