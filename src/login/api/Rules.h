// SPDX-License-Identifier: MIT
// The commands of the rules of the game (rule.*): what a server wants otherwise, for all its realms or for one. The original is kept beside.
#pragma once

#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace cm::login::api
{

// The number of a realm, by its name or its number.
using RealmFinder = std::function<cm::expected<std::int64_t, admin::ApiError>(store::Database&, std::string_view)>;

// What the command does where the database is, or why its arguments make no sense. `who`: the administrator.
[[nodiscard]] cm::expected<std::function<admin::Result(store::Database&)>, admin::ApiError> prepare_rule(
    admin::CommandSpec const& command, admin::Args const& args, std::string who, RealmFinder realm_of, std::int64_t now);

} // namespace cm::login::api
