// SPDX-License-Identifier: MIT
// The database of the web service, apart from that of the game: the page works while the login service is stopped.
//
//   setting       the settings of the service
//   web_account   who may open the page. Nothing in common with the accounts of the players
//   web_session   who is logged in, by the fingerprint of the token their browser holds: a restart logs nobody out
//
// Dates are Unix seconds (UTC).
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace cm::web
{

inline constexpr std::uint32_t application_id = 0x434D5745; // "CMWE"

namespace setting
{
using store::SettingDef;
using store::SettingType;

inline constexpr std::array<std::string_view, 6> log_levels{"error", "warning", "info", "basic", "detail", "debug"};
inline constexpr SettingDef log_level{.key = "log.level", .type = SettingType::text, .default_value = "info",
    .description = "Least important lines written: error, warning, info, basic, detail or debug", .choices = log_levels};
inline constexpr SettingDef address{.key = "web.address", .type = SettingType::text, .default_value = "127.0.0.1",
    .description = "Address the page is served on: 127.0.0.1, this machine only; 0.0.0.0 (or ::), every network it is on. Passwords "
                   "are not encrypted on the way: beyond this machine, put it behind HTTPS"};
inline constexpr SettingDef port{.key = "web.port", .type = SettingType::integer, .default_value = "8090",
    .description = "Port of the page", .min = 1, .max = 65535};
inline constexpr SettingDef names{.key = "web.names", .type = SettingType::text, .default_value = "",
    .description = "Names of this machine the page may be opened by, separated by commas (cm.example.org). An address and localhost "
                   "always work; any other name is refused, for a hostile site could take it"};
inline constexpr SettingDef proxies{.key = "web.proxies", .type = SettingType::text, .default_value = "",
    .description = "Addresses of the HTTPS proxy in front of the page, separated by commas (127.0.0.1 when it is on this machine): who "
                   "asks is then the address it gives in X-Forwarded-For. Without it, everyone has the proxy's address, and the "
                   "wrong passwords of one keep the others out. Never an address that is not a proxy of yours"};
inline constexpr SettingDef pages{.key = "web.pages", .type = SettingType::text, .default_value = "web",
    .description = "Folder of the built page, from the folder of the program"};
inline constexpr std::array all{log_level, address, port, names, proxies, pages};
} // namespace setting

[[nodiscard]] store::Schema schema();

struct Opened
{
    store::Database db;
    store::MigrationReport migration;
};

// Opens the database (made if there is none) and brings it to the latest migration, an existing one backed up first.
[[nodiscard]] cm::expected<Opened, store::Error> open_database(store::Place const& place, std::string_view software, std::int64_t now);

} // namespace cm::web
