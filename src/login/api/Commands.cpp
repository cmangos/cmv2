// SPDX-License-Identifier: MIT
#include "login/api/Commands.h"

#include <cm/link/Limits.h>

#include <array>
#include <cstdint>

namespace cm::login::api
{

namespace
{

using admin::ArgSpec;
using admin::ArgType;
using admin::Choice;
using admin::CommandSpec;

// One definition, shared with the link: what the login challenge carries, and what the game clients let a player
// type.
constexpr std::size_t max_account_name = link::limits::account_name;
constexpr std::size_t max_password = link::limits::password;
constexpr std::int64_t max_u32 = 4294967295;

constexpr std::array<Choice, 4> expansions{{{"classic", 0}, {"vanilla", 0}, {"tbc", 1}, {"wotlk", 2}}};
constexpr std::array<Choice, 4> realm_types{{{"normal", 0}, {"pvp", 1}, {"rp", 6}, {"rppvp", 8}}};
constexpr std::array<Choice, 2> ban_kinds{{{"account", 1}, {"ip", 2}}};
constexpr std::array<Choice, 4> account_list_kinds{{{"all", 0}, {"gm", 1}, {"banned", 2}, {"trash", 3}}};
constexpr std::array<Choice, 3> ban_list_kinds{{{"all", 0}, {"account", 1}, {"ip", 2}}};

// --- Arguments shared by several commands ---------------------------------------------------------------------

constexpr ArgSpec account_name{.name = "name",
    .type = ArgType::text,
    .help = "account name (case does not matter)",
    .required = true,
    .positional = true,
    .max_length = max_account_name};
constexpr ArgSpec password{.name = "password",
    .type = ArgType::password,
    .help = "password, 1 to 16 characters (ASCII; case does not matter)",
    .required = true,
    .max_length = max_password};
constexpr ArgSpec gm{.name = "gm", .type = ArgType::integer, .help = "GM level, 0 (player) to 3", .min = 0, .max = 3};
constexpr ArgSpec clients{.name = "clients",
    .type = ArgType::text,
    .help = "the clients it may use: classic, tbc, wotlk, several with commas, or any (the default)",
    .max_length = 64};
constexpr ArgSpec email{.name = "email", .type = ArgType::text, .help = "e-mail address", .max_length = 254};
constexpr ArgSpec realm_ref{.name = "realm",
    .type = ArgType::text,
    .help = "realm id or name",
    .required = true,
    .positional = true,
    .max_length = link::limits::name};
constexpr ArgSpec reason{.name = "reason", .type = ArgType::text, .help = "why", .positional = true, .rest = true};
constexpr ArgSpec duration{.name = "duration",
    .type = ArgType::duration,
    .help = "how long: 90m, 12h, 7d, 1w2d... or permanent",
    .required = true,
    .positional = true};

// --- account ------------------------------------------------------------------------------------------------

constexpr std::array account_create_args{account_name, password, clients,
    ArgSpec{.name = "gm", .type = ArgType::integer, .help = "GM level, 0 (default) to 3", .min = 0, .max = 3}, email};
constexpr std::array account_name_only{account_name};
constexpr std::array account_erase_args{account_name, admin::confirmation};
constexpr std::array account_empty_trash_args{admin::confirmation,
    ArgSpec{.name = "count",
        .type = ArgType::integer,
        .help = "how many are thought to be there: nothing is done if there are more, or fewer",
        .min = 0,
        .max = max_u32}};
constexpr std::array account_password_args{account_name, password};
constexpr std::array account_set_args{account_name, gm, clients,
    ArgSpec{.name = "locked", .type = ArgType::boolean, .help = "allow logins from locked_ip only"},
    ArgSpec{.name = "locked_ip",
        .type = ArgType::text,
        .help = "the address of a locked account (default: its last login's)",
        .max_length = 64},
    email,
    ArgSpec{.name = "mute",
        .type = ArgType::text,
        .help = "silence it for this long from now (30m, 2h, 7d...), or off",
        .max_length = 32},
    ArgSpec{.name = "mute_until",
        .type = ArgType::integer,
        .help = "silence it until this Unix time (0: not silenced)",
        .min = 0,
        .max = std::int64_t{1} << 40},
    ArgSpec{.name = "flags", .type = ArgType::integer, .help = "account flags (a 32-bit mask)", .min = 0, .max = max_u32}};
constexpr std::array account_list_args{
    ArgSpec{.name = "pattern",
        .type = ArgType::text,
        .help = "names containing this text, or a pattern with * and ?",
        .positional = true,
        .max_length = 64},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 100)", .min = 1, .max = 10000},
    ArgSpec{.name = "offset", .type = ArgType::integer, .help = "skip this many first", .min = 0, .max = max_u32},
    ArgSpec{.name = "only",
        .type = ArgType::choice,
        .help = "all (default), gm: those with a GM level, banned: those under a ban now, trash: the deleted ones, which are in no other list",
        .min = 0,
        .max = 3,
        .choices = account_list_kinds}};
constexpr std::array account_totp_args{account_name,
    ArgSpec{.name = "enable",
        .type = ArgType::boolean,
        .help = "on: make a new secret (shown once); off: remove the authenticator",
        .required = true,
        .positional = true}};

// --- ban ------------------------------------------------------------------------------------------------------

constexpr std::array ban_account_args{account_name, duration, reason};
constexpr std::array ban_ip_args{
    ArgSpec{.name = "ip",
        .type = ArgType::text,
        .help = "IPv4 or IPv6 address",
        .required = true,
        .positional = true,
        .max_length = 64},
    duration, reason};
constexpr std::array ban_lift_args{
    ArgSpec{.name = "kind",
        .type = ArgType::choice,
        .help = "account or ip",
        .required = true,
        .positional = true,
        .min = 1,
        .max = 2,
        .choices = ban_kinds},
    ArgSpec{.name = "target",
        .type = ArgType::text,
        .help = "the account name or the address",
        .required = true,
        .positional = true,
        .max_length = 64}};
constexpr std::array ban_list_args{
    ArgSpec{.name = "kind",
        .type = ArgType::choice,
        .help = "all (default), account or ip",
        .positional = true,
        .min = 0,
        .max = 2,
        .choices = ban_list_kinds},
    ArgSpec{.name = "history",
        .type = ArgType::boolean,
        .help = "also the lifted and expired bans"},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many of each (default 1000)", .min = 1,
        .max = 100000}};

// --- realm ----------------------------------------------------------------------------------------------------

constexpr ArgSpec realm_expansion{
    .name = "expansion", .type = ArgType::choice, .help = "classic (1.12.1), tbc (2.4.3) or wotlk (3.3.5a, the default)",
    .min = 0, .max = 2, .choices = expansions};
constexpr ArgSpec realm_type{.name = "type",
    .type = ArgType::choice,
    .help = "icon: normal, pvp, rp, rppvp or a number",
    .min = 0,
    .max = 255,
    .choices = realm_types};
constexpr ArgSpec realm_timezone{
    .name = "timezone", .type = ArgType::integer, .help = "time zone (realm category)", .min = 0, .max = 255};
constexpr ArgSpec realm_flags{.name = "flags",
    .type = ArgType::integer,
    .help = "realm list flags (4: show the version after the name)",
    .min = 0,
    .max = 4};
constexpr std::array<Choice, 5> realm_states{{{"normal", 0}, {"recommended", 1}, {"new", 2}, {"full", 3}, {"locked", 4}}};
constexpr ArgSpec realm_state{.name = "state",
    .type = ArgType::choice,
    .help = "what the players are told: its real load (normal), recommended, new, full, or locked (seen, but closed to them)",
    .min = 0,
    .max = 4,
    .choices = realm_states};
constexpr ArgSpec realm_max_players{.name = "max_players", .type = ArgType::integer, .help = "full from this many players on: only game masters, and who was just there, still come in (0: no limit)", .min = 0, .max = 100000};
constexpr ArgSpec realm_security{.name = "allowed_security",
    .type = ArgType::integer,
    .help = "lowest GM level let in (above 0: hidden from players)",
    .min = 0,
    .max = 3};
constexpr ArgSpec realm_address{
    .name = "address", .type = ArgType::text,
    .help = "game server address, as clients reach it (with \":\" and the port, 31 characters at most)", .max_length = 253};
constexpr ArgSpec realm_port{.name = "port", .type = ArgType::integer, .help = "game server port", .min = 1, .max = 65535};
constexpr ArgSpec realm_builds{.name = "builds",
    .type = ArgType::text,
    .help = "client builds served, e.g. \"12340\" (empty: those of the expansion)",
    .max_length = 128};
constexpr ArgSpec realm_online{.name = "online",
    .type = ArgType::boolean,
    .help = "shown online in the realm list (default on)"};
constexpr ArgSpec realm_motd{.name = "motd",
    .type = ArgType::text,
    .help = "message of the day, for who enters the world: \\n begins a new line, a line of over 99 bytes goes on in the next (empty: none; a new realm has a word of welcome)",
    .max_length = link::limits::motd,
    .lines = true};

constexpr std::array realm_create_args{
    ArgSpec{.name = "name",
        .type = ArgType::text,
        .help = "realm name (unique, not only digits)",
        .required = true,
        .positional = true,
        .max_length = link::limits::name},
    ArgSpec{.name = "id", .type = ArgType::integer, .help = "realm id (default: the first free one)", .min = 1, .max = 255},
    realm_expansion, realm_type, realm_timezone, realm_flags, realm_state, realm_max_players, realm_security, realm_address, realm_port, realm_builds,
    realm_online, realm_motd,
    ArgSpec{.name = "database", .type = ArgType::text,
        .help = "keep its characters in a database of its own: a file, or mysql://user@host/name, postgresql://... (default: the common one)",
        .max_length = link::limits::text},
    ArgSpec{.name = "password", .type = ArgType::password, .help = "the password of that server's account", .max_length = link::limits::text}};
constexpr std::array realm_set_args{realm_ref,
    ArgSpec{.name = "name", .type = ArgType::text, .help = "new name", .max_length = link::limits::name}, realm_expansion,
    realm_type, realm_timezone, realm_flags, realm_state, realm_max_players, realm_security, realm_address, realm_port, realm_builds, realm_online, realm_motd};
constexpr std::array realm_ref_only{realm_ref};

constexpr ArgSpec rule_name{.name = "name", .type = ArgType::text, .help = "its name (cm rule list)", .required = true, .positional = true, .max_length = 64};
constexpr ArgSpec for_realm{.name = "realm", .type = ArgType::text, .help = "for this realm alone, by its name or its id (otherwise for all of them)",
    .max_length = link::limits::name};
constexpr std::array rule_list_args{ArgSpec{.name = "begins", .type = ArgType::text, .help = "the beginning of the name", .positional = true, .max_length = 64}, for_realm,
    ArgSpec{.name = "details", .type = ArgType::boolean, .help = "their bounds too, and who changed each, for which realm: for a program"}};
constexpr std::array rule_args{rule_name, for_realm};
constexpr std::array rule_set_args{rule_name,
    ArgSpec{.name = "value", .type = ArgType::text, .help = "a number", .required = true, .positional = true, .max_length = 32}, for_realm};
constexpr ArgSpec rule_table{.name = "table", .type = ArgType::text, .help = "its name (cm rule tables)", .required = true, .positional = true, .max_length = link::limits::rule_word};
constexpr ArgSpec rule_row{.name = "row", .type = ArgType::text, .help = "its keys (cm rule tables), the game first: 1/10 is 2.4.3, level 10", .required = true, .positional = true,
    .max_length = link::limits::rule_row};
constexpr std::array rule_tables_args{for_realm};
constexpr std::array rule_rows_args{rule_table,
    ArgSpec{.name = "row", .type = ArgType::text, .help = "this row, or those whose keys begin so", .positional = true, .max_length = link::limits::rule_row},
    ArgSpec{.name = "version", .type = ArgType::choice, .help = "of this version of the game alone (default: that of the realm)", .min = 0, .max = 2, .choices = expansions}, for_realm,
    ArgSpec{.name = "changed", .type = ArgType::boolean, .help = "only those that somebody changed"},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 100); `next` says where the rest begins", .min = 1, .max = 1000},
    ArgSpec{.name = "offset", .type = ArgType::integer, .help = "skip this many", .min = 0, .max = 1'000'000'000}};
constexpr std::array rule_cell_set_args{rule_table, rule_row,
    ArgSpec{.name = "column", .type = ArgType::text, .help = "which of its values; '*' is the whole row, that 0 takes out", .required = true, .positional = true, .max_length = link::limits::rule_word},
    ArgSpec{.name = "value", .type = ArgType::text, .help = "a number", .required = true, .positional = true, .max_length = 32}, for_realm};
constexpr std::array rule_cell_reset_args{rule_table, rule_row,
    ArgSpec{.name = "column", .type = ArgType::text, .help = "which of its values (default: all of them)", .positional = true, .max_length = link::limits::rule_word}, for_realm};

constexpr std::array<CommandSpec, 27> own_commands{{
    {"account.create", "create an account", account_create_args, true},
    {"account.delete", "put an account in the trash: it can be given back for account.trash_days, then it is erased", account_name_only, true},
    {"account.restore", "take an account back from the trash, with its characters", account_name_only, true},
    {"account.erase", "erase an account for good, with its characters on every realm, in the trash or not", account_erase_args, true},
    {"account.empty_trash", "erase all the accounts of the trash for good, with their characters", account_empty_trash_args, true},
    {"account.password", "change an account's password", account_password_args, true},
    {"account.set", "change an account's GM level, clients, lock, e-mail, silence or flags", account_set_args, true},
    {"account.show", "show an account", account_name_only, false},
    {"account.history", "the last logons of an account, all its bans, and the other accounts of its addresses", account_name_only, false},
    {"account.list", "list accounts", account_list_args, false},
    {"account.totp", "add an authenticator to an account (shows its secret once), or remove it", account_totp_args,
        true},
    {"ban.account", "ban an account", ban_account_args, true},
    {"ban.ip", "ban an address (an IPv6 one with its whole /64)", ban_ip_args, true},
    {"ban.lift", "lift the bans of an account, or an address's ban", ban_lift_args, true},
    {"ban.list", "list the bans in force", ban_list_args, false},
    {"realm.create", "create a realm", realm_create_args, true},
    {"realm.set", "change a realm", realm_set_args, true},
    {"realm.list", "list the realms", {}, false},
    {"realm.delete", "delete a realm (and what is changed of the rules for it)", realm_ref_only, true},
    {"rule.list", "list the rules of the game that can be changed, with what they are worth", rule_list_args, false},
    {"rule.show", "show a rule, and who changed it", rule_args, false},
    {"rule.set", "change a rule; the original is kept", rule_set_args, true},
    {"rule.reset", "take back what was changed of a rule by hand", rule_args, true},
    {"rule.tables", "list the rules that are tables: their keys, their columns, how many rows and changes they have", rule_tables_args, false},
    {"rule.rows", "show the rows of such a table: what they are worth, the original, who changed them", rule_rows_args, false},
    {"rule.cell.set", "change a value of such a table; the original is kept. A row that is not in it is there once all its values are given", rule_cell_set_args, true},
    {"rule.cell.reset", "take back what was changed of a row by hand, or of one of its values", rule_cell_reset_args, true},
}};

// The generic commands (setting.*, status, api.*) after its own.
constexpr auto all_commands = admin::with_generic_commands(own_commands);

} // namespace

std::span<const CommandSpec> login_commands() noexcept
{
    return all_commands;
}

bool is_long_read(std::string_view command) noexcept
{
    return command == "account.list" || command == "account.history" || command == "ban.list" || command == "status" || command == "rule.tables" ||
           command == "rule.rows";
}

} // namespace cm::login::api
