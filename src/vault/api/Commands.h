// SPDX-License-Identifier: MIT
// The commands of the store service about the characters, and what each does in the database of a realm.
#pragma once

#include "vault/db/Characters.h"
#include "vault/db/Erase.h"

#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/store/Database.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string_view>

namespace cm::vault::api
{

// The whole table, the generic commands last.
[[nodiscard]] std::span<const admin::CommandSpec> store_commands() noexcept;

// A command ready to run where the realm's data are. It holds all it needs, and may run more than once: each time with an empty echo.
using Work = std::function<admin::Result(store::Database&, Echo&)>;

// What `command` (one of char.*, guild.*, ticket.*) does on `realm`; an error when its arguments make no sense. `kept`: for how many seconds a deleted
// character can be given back.
[[nodiscard]] cm::expected<Work, admin::ApiError> prepare(
    admin::CommandSpec const& command, admin::Args const& args, std::int64_t realm, CreationRules const& rules, std::int64_t now, std::int64_t kept);

} // namespace cm::vault::api
