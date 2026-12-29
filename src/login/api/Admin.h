// SPDX-License-Identifier: MIT
// The administration commands of the login service (Commands.h lists them): accounts, bans, realms, its status, and its settings
// (cm/admin/Generic.h).
//
// None of them keeps the service's thread waiting: a command checks its arguments there, then gives a handler to the runner,
// which runs it where the database is, and answers later. A handler is one unit (all of its writes or none), and notes the rows
// it touched (db/Image.h), so that the memory of the login takes them once they are durable.
#pragma once

#include "login/protocol/Sources.h"

#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>
#include <cm/crypto/Random.h>
#include <cm/store/Database.h>
#include <cm/store/Settings.h>

#include <boost/json/object.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::login::api
{

using admin::Result;

// Told of the changes that concern who is connected now. Called by a handler, on its thread, before its writes are durable, and
// again if it runs again: a server keeps them, and acts on those of the last run once it is durable.
class AdminEvents
{
public:
    virtual ~AdminEvents() = default;

    // An account was written (created, deleted, password, GM level, expansion, lock, silence, flags...).
    virtual void account_changed(std::int64_t account_id, bool deleted) = 0;
    // A ban was put on an account, or on an address: whoever plays under it is sent away.
    virtual void account_banned(std::int64_t account_id) = 0;
    virtual void address_banned(std::string const& ip) = 0;
};

// Runs a command's handler where the database is, then gives its result to `done`, once, on the service's thread: for a command
// that writes, once the write is durable. The handler holds all it needs, and may run more than once (a writer runs its batch
// again after a disk error): each run starts afresh. login::api::is_long_read says which ones are better on a reader.
using CommandRunner = std::function<void(admin::CommandSpec const& command,
    std::function<Result(store::Database&)> handler, std::function<void(Result)> done)>;

// Asks the store service, which keeps the characters, for the place of a realm; `done` once, on the service's thread: nothing, or
// why not.
struct RealmPlacing
{
    std::int64_t realm = 0;
    std::int64_t expansion = 2;
    bool is_new = false; // false: its game changes
    std::string database; // empty: the common one
    std::string password;
};
using RealmPlacer = std::function<void(RealmPlacing const& wanted, std::function<void(cm::expected<void, std::string>)> done)>;

// The members are used on the service's thread only, but `events`.
struct AdminContext
{
    store::Database& db;       // without a runner (or without write_setting), for the tests: the commands run at once, on it
    store::Settings& settings; // the running service's, kept in step with the table
    Clock const& clock;
    crypto::RandomSource& random;
    // Forgets the session key of an account (upper case) whose password changed or that was deleted: no reconnect with it. Called
    // once the change is durable.
    std::function<void(std::string_view account)> forget_session_key{}; // NOLINT(readability-redundant-member-init): GCC wants it
    // Applies a changed setting to the running service; returns warnings for the reply.
    std::function<std::vector<std::string>(std::string_view key)> on_setting_changed{}; // NOLINT(readability-redundant-member-init)
    // The running service's part of `status` (process, connections, counters), given at once or later, on the service's thread.
    std::function<void(std::function<void(boost::json::object)> done)> live_status{}; // NOLINT(readability-redundant-member-init)
    // How many play on a realm now, asked on any thread. Without it, nobody can tell.
    std::function<std::uint32_t(std::int64_t realm)> players{}; // NOLINT(readability-redundant-member-init)
    // How many characters an account has, over all the realms, the deleted ones apart. Asked on any thread; nothing: not known now.
    std::function<std::optional<std::uint32_t>(std::int64_t account)> characters{}; // NOLINT(readability-redundant-member-init)
    // Why an account to erase is still there, for people. Asked on any thread; empty: nothing to say.
    std::function<std::string(std::int64_t account)> why_still_there{}; // NOLINT(readability-redundant-member-init)
    // Some are to be erased, from now on. Called once it is durable.
    std::function<void()> on_erase{}; // NOLINT(readability-redundant-member-init)
    AdminEvents* events = nullptr;
    RealmPlacer place_realm{}; // NOLINT(readability-redundant-member-init): nothing: there is no store to ask
    CommandRunner run{};                  // NOLINT(readability-redundant-member-init)
    admin::SettingLater write_setting{}; // NOLINT(readability-redundant-member-init): where setting.set and setting.reset write
};

// Registers every command of login_commands() but api.* (the dispatcher's own). The context must outlive the dispatcher.
void add_admin_commands(admin::Dispatcher& dispatcher, AdminContext& context);

// "1.2.3.4", "::ffff:1.2.3.4" → "1.2.3.4"; "::1" → "::1": addresses as the login compares them. Nothing if `text` is not an
// address.
[[nodiscard]] std::optional<std::string> normalise_ip(std::string_view text);
// What a ban names: an address, or a whole /64 of IPv6 as `ban.list` shows it. As it is stored (db::banned_range).
[[nodiscard]] std::optional<std::string> normalise_banned(std::string_view text);

} // namespace cm::login::api
