// SPDX-License-Identifier: MIT
// The commands the tests work on, with every shape of argument.
#pragma once

#include <cm/admin/Commands.h>

#include <array>
#include <initializer_list>
#include <string>
#include <vector>

namespace cm::cli::test
{

using admin::ArgSpec;
using admin::ArgType;
using admin::Choice;
using admin::CommandSpec;

// A service's table with every shape of argument .
inline constexpr std::array<Choice, 4> expansions{{{"classic", 0}, {"vanilla", 0}, {"tbc", 1}, {"wotlk", 2}}};
inline constexpr std::array<Choice, 2> ban_kinds{{{"account", 1}, {"ip", 2}}};
inline constexpr ArgSpec name{.name = "name", .type = ArgType::text, .help = "account name", .required = true,
    .positional = true, .max_length = 16};
inline constexpr ArgSpec password{.name = "password", .type = ArgType::password, .help = "password", .required = true,
    .max_length = 16};
inline constexpr ArgSpec expansion{.name = "expansion", .type = ArgType::choice, .help = "highest expansion", .min = 0,
    .max = 2, .choices = expansions};
inline constexpr ArgSpec gm{.name = "gm", .type = ArgType::integer, .help = "GM level", .min = 0, .max = 3};
inline constexpr ArgSpec email{.name = "email", .type = ArgType::text, .help = "e-mail", .max_length = 254};
inline constexpr ArgSpec duration{
    .name = "duration", .type = ArgType::duration, .help = "how long", .required = true, .positional = true};
inline constexpr ArgSpec reason{.name = "reason", .type = ArgType::text, .help = "why", .positional = true, .rest = true};
inline constexpr ArgSpec realm{.name = "realm", .type = ArgType::text, .help = "realm", .required = true, .positional = true};
inline constexpr ArgSpec key{.name = "key", .type = ArgType::text, .help = "key", .required = true, .positional = true};
inline constexpr ArgSpec value{
    .name = "value", .type = ArgType::text, .help = "value", .required = true, .positional = true, .rest = true};

inline constexpr std::array create_args{name, password, expansion, gm, email};
inline constexpr std::array name_only{name};
inline constexpr std::array erase_args{name, admin::confirmation};
inline constexpr std::array set_args{name, gm, expansion,
    ArgSpec{.name = "locked", .type = ArgType::boolean, .help = "locked"},
    ArgSpec{.name = "locked_ip", .type = ArgType::text, .help = "address"},
    ArgSpec{.name = "flags", .type = ArgType::integer, .help = "flags", .min = 0, .max = 4294967295}};
inline constexpr std::array totp_args{name,
    ArgSpec{.name = "enable", .type = ArgType::boolean, .help = "on or off", .required = true, .positional = true}};
inline constexpr std::array ban_account_args{name, duration, reason};
inline constexpr std::array ban_ip_args{
    ArgSpec{.name = "ip", .type = ArgType::text, .help = "address", .required = true, .positional = true}, duration,
    reason};
inline constexpr std::array ban_lift_args{
    ArgSpec{.name = "kind", .type = ArgType::choice, .help = "account or ip", .required = true, .positional = true,
        .min = 1, .max = 2, .choices = ban_kinds},
    ArgSpec{.name = "target", .type = ArgType::text, .help = "target", .required = true, .positional = true}};
inline constexpr std::array realm_set_args{realm,
    ArgSpec{.name = "online", .type = ArgType::boolean, .help = "shown online"},
    ArgSpec{.name = "allowed_security", .type = ArgType::integer, .help = "lowest GM level", .min = 0, .max = 3},
    ArgSpec{.name = "motd", .type = ArgType::text, .help = "message of the day", .lines = true}};
inline constexpr std::array realm_setting_set_args{realm, key, value};
inline constexpr std::array realm_key_args{realm, key};

inline constexpr std::array place_args{name,
    ArgSpec{.name = "location", .type = ArgType::text, .help = "where", .positional = true},
    ArgSpec{.name = "secret", .type = ArgType::password, .help = "of the server"}};

inline constexpr std::array<CommandSpec, 13> own{{
    {"service.database", "where it keeps its data", place_args, true},
    {"account.create", "create an account", create_args, true},
    {"account.show", "show an account", name_only, false},
    {"account.erase", "erase an account", erase_args, true},
    {"account.set", "change an account", set_args, true},
    {"account.totp", "an authenticator", totp_args, true},
    {"ban.account", "ban an account", ban_account_args, true},
    {"ban.ip", "ban an address", ban_ip_args, true},
    {"ban.lift", "lift a ban", ban_lift_args, true},
    {"realm.set", "change a realm", realm_set_args, true},
    {"realm.list", "list the realms", {}, false},
    {"realm.setting.set", "set a game setting", realm_setting_set_args, true},
    {"realm.setting.get", "show a game setting", realm_key_args, false},
}};
inline constexpr auto table = admin::with_generic_commands(own);

inline std::vector<std::string> words(std::initializer_list<char const*> list)
{
    return {list.begin(), list.end()};
}

} // namespace cm::cli::test
