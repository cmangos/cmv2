// SPDX-License-Identifier: MIT
// The commands of the rules of the game (rule.*): what a server wants otherwise, for all its realms or for one. The original is kept beside.
//
//   rule.list, show, set, reset        those that are a number (rules/Rules.h), by their names
//   rule.tables, rows, cell.set, reset those that are tables, whichever there are in rules/Tables.h: a value is the column of a row, a row is its keys
//                                      ("1/10": 2.4.3, level 10). A row that is not in the original is there once all its values are given; the column
//                                      "*" at 0 takes a row out
#pragma once

#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace cm::login::api
{

struct RealmFound
{
    std::int64_t id = 0;
    std::optional<std::int64_t> game; // the version it plays: the first key of every table
};
// A realm, by its name or its number.
using RealmFinder = std::function<cm::expected<RealmFound, admin::ApiError>(store::Database&, std::string_view)>;

// What the command does where the database is, or why its arguments make no sense. `who`: the administrator.
[[nodiscard]] cm::expected<std::function<admin::Result(store::Database&)>, admin::ApiError> prepare_rule(
    admin::CommandSpec const& command, admin::Args const& args, std::string who, RealmFinder realm_of, std::int64_t now);

} // namespace cm::login::api
