// SPDX-License-Identifier: MIT
// The commands of the login service (account, ban, realm), with the generic ones every service answers (setting.*, status,
// api.*): the table its dispatcher checks the requests against, and that the command line asks for (cm/admin/Commands.h).
#pragma once

#include <cm/admin/Commands.h>

#include <span>
#include <string_view>

namespace cm::login::api
{

// The whole table, the generic commands last.
[[nodiscard]] std::span<const admin::CommandSpec> login_commands() noexcept;

// Whether a command may read much of the database: to run on a reader (store::ReadPool), away from the writer.
[[nodiscard]] bool is_long_read(std::string_view command) noexcept;

} // namespace cm::login::api
