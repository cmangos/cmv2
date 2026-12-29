// SPDX-License-Identifier: MIT
// The login service's settings: kept in its database (the `setting` table), each with a default compiled here, so that a new
// installation needs no setting at all. Changed by `cm setting set --service login`: most apply to the running service at once,
// the others at its next start (applies_live).
//
// Keys: lower case, dotted; a duration carries its unit (`_s`, `_ms`), a count none. A stored value that is not valid stops the
// service at start, with the key named.
#pragma once

#include "login/protocol/LoginSession.h"
#include "login/protocol/Sources.h"

#include <cm/store/Settings.h>

#include <array>
#include <cstdint>
#include <string_view>

namespace cm::login::setting
{

using store::SettingDef;
using store::SettingType;

inline constexpr std::array<std::string_view, 2> ban_targets{"ip", "account"};

inline constexpr SettingDef login_address{.key = "login.address",
    .type = SettingType::text,
    .default_value = "0.0.0.0",
    .description = "Address the login server listens on (0.0.0.0: every IPv4 address, ::: every address)"};

inline constexpr SettingDef login_port{.key = "login.port",
    .type = SettingType::integer,
    .default_value = "3724",
    .description = "TCP port of the login server",
    .min = 1,
    .max = 65535};

inline constexpr SettingDef login_step_timeout{.key = "login.step_timeout_s",
    .type = SettingType::integer,
    .default_value = "30",
    .description = "Seconds a client may stay silent at each step before it is authenticated",
    .min = 1,
    .max = 3600};

inline constexpr SettingDef login_challenge_timeout{.key = "login.challenge_timeout_s",
    .type = SettingType::integer,
    .default_value = "10",
    .description = "Seconds a new connection has to send its first request (a real client sends it at once; never "
                   "more than login.step_timeout_s)",
    .min = 1,
    .max = 3600};

inline constexpr SettingDef login_idle_timeout{.key = "login.idle_timeout_s",
    .type = SettingType::integer,
    .default_value = "120",
    .description = "Seconds an authenticated client may stay silent between realm list requests",
    .min = 1,
    .max = 86400};

inline constexpr SettingDef login_refused_timeout{.key = "login.refused_timeout_s",
    .type = SettingType::integer,
    .default_value = "5",
    .description = "Seconds a refused client (wrong password, ban...) keeps its connection to read the answer (a real "
                   "client closes it itself once it has shown the message)",
    .min = 1,
    .max = 60};

inline constexpr SettingDef session_key_lifetime{.key = "login.session_key_lifetime_s",
    .type = SettingType::integer,
    .default_value = "86400",
    .description = "Seconds a session key stays valid for reconnects (kept in memory only)",
    .min = 60,
    .max = std::int64_t{30} * 86400};

inline constexpr SettingDef totp_window{.key = "login.totp_window",
    .type = SettingType::integer,
    .default_value = "1",
    .description = "Authenticator codes accepted before and after the current one (30 s each)",
    .min = 0,
    .max = 10};

inline constexpr SettingDef strict_version_check{.key = "login.strict_version_check",
    .type = SettingType::boolean,
    .default_value = "false",
    .description = "Refuse clients whose files do not match the known fingerprint of their build"};

inline constexpr SettingDef first_realms_made{.key = "login.first_realms_made",
    .type = SettingType::boolean,
    .default_value = "false",
    .description = "Set by the server itself: it has made its first realms, one for each version of the game. Put back to "
                   "false: a server without any realm makes them again at its next start"};

// The admission of the login port: who is served, who waits, who is refused.
inline constexpr SettingDef login_max_pending{.key = "login.max_pending",
    .type = SettingType::integer,
    .default_value = "1000",
    .description = "Logins in progress at once (connections not authenticated yet); a connection beyond waits "
                   "login.queue_wait_ms for a place, then is refused (busy)",
    .min = 1,
    .max = 100000};

inline constexpr SettingDef login_queue_wait{.key = "login.queue_wait_ms",
    .type = SettingType::integer,
    .default_value = "3000",
    .description = "Milliseconds a connection waits for a place among login.max_pending before it is refused (busy); "
                   "8 x login.max_pending wait at most, the others are refused at once (0: no wait)",
    .min = 0,
    .max = 60000};

inline constexpr SettingDef login_max_per_address{.key = "login.max_per_address",
    .type = SettingType::integer,
    .default_value = "20",
    .description = "Connections at once from one address (an IPv4 address, or an IPv6 /64), authenticated or not; "
                   "beyond, refused (0: no limit)",
    .min = 0,
    .max = 100000};

inline constexpr SettingDef login_per_address_per_minute{.key = "login.per_address_per_minute",
    .type = SettingType::integer,
    .default_value = "60",
    .description = "New connections per minute from one address, after a burst of as many; beyond, refused (0: no "
                   "limit)",
    .min = 0,
    .max = 100000};

inline constexpr SettingDef login_exempt_loopback{.key = "login.exempt_loopback",
    .type = SettingType::boolean,
    .default_value = "true",
    .description = "Connections from this machine (127.0.0.0/8, ::1) skip the per-address limits and the automatic bans of "
                   "addresses (load tests, a proxy in front of the port); login.max_pending still applies"};

inline constexpr SettingDef wrong_pass_max_count{.key = "wrong_pass.max_count",
    .type = SettingType::integer,
    .default_value = "10",
    .description = "Wrong passwords (or authenticator codes) from one address before an automatic ban, whatever the accounts "
                   "(0: never); each counts for as long as a ban lasts, 10 minutes at least",
    .min = 0,
    .max = 1000};

inline constexpr SettingDef wrong_pass_ban_time{.key = "wrong_pass.ban_time_s",
    .type = SettingType::integer,
    .default_value = "600",
    .description = "Seconds an automatic ban lasts",
    .min = 1,
    .max = std::int64_t{365} * 86400};

inline constexpr SettingDef wrong_pass_ban_type{.key = "wrong_pass.ban_type",
    .type = SettingType::text,
    .default_value = "ip",
    .description = "What an automatic ban closes: ip, the address they came from (an IPv6 /64), or account, after as many in a row "
                   "on it: anyone can then close the account of another player",
    .choices = ban_targets};

inline constexpr SettingDef game_address{.key = "game.address",
    .type = SettingType::text,
    .default_value = "0.0.0.0",
    .description = "Address the relay waits for the game clients on; its ports are those of the realms (cm realm list)"};

inline constexpr SettingDef game_port{.key = "game.port",
    .type = SettingType::integer,
    .default_value = "8085",
    .description = "Port a new realm gets when none is given, or the next one that no realm of its version has",
    .min = 1,
    .max = 65535};

inline constexpr SettingDef game_max_clients{.key = "game.max_clients",
    .type = SettingType::integer,
    .default_value = "5000",
    .description = "Game clients connected to the relay at once, whatever their realm; beyond, refused",
    .min = 1,
    .max = 65535};

inline constexpr SettingDef game_max_per_address{.key = "game.max_per_address",
    .type = SettingType::integer,
    .default_value = "60",
    .description = "Game clients at once from one address (an IPv4 address, or an IPv6 /64); beyond, refused (0: no limit)",
    .min = 0,
    .max = 65535};

inline constexpr SettingDef game_per_address_per_minute{.key = "game.per_address_per_minute",
    .type = SettingType::integer,
    .default_value = "120",
    .description = "New game connections per minute from one address, after a burst of as many; beyond, refused (0: no limit)",
    .min = 0,
    .max = 100000};

inline constexpr SettingDef hide_offline_realms{.key = "realm_list.hide_offline",
    .type = SettingType::boolean,
    .default_value = "false",
    .description = "Leave offline realms out of the realm list instead of showing them offline"};

inline constexpr SettingDef totp_issuer{.key = "account.totp_issuer",
    .type = SettingType::text,
    .default_value = "CMaNGOS",
    .description = "Name an authenticator app shows next to the account (otpauth:// issuer)"};

inline constexpr SettingDef trash_days{.key = "account.trash_days",
    .type = SettingType::integer,
    .default_value = "30",
    .description = "How long a deleted account can be given back, in days; then it is erased for good, with its characters",
    .min = 1,
    .max = 3650};

inline constexpr std::array<std::string_view, 6> log_levels{"error", "warning", "info", "basic", "detail", "debug"};
inline constexpr SettingDef log_level{.key = "log.level",
    .type = SettingType::text,
    .default_value = "info",
    .description = "Least important lines written: error, warning, info, basic, detail or debug",
    .choices = log_levels};

inline constexpr std::array all{login_address, login_port, login_step_timeout, login_challenge_timeout,
    login_idle_timeout, login_refused_timeout, session_key_lifetime, totp_window, strict_version_check, login_max_pending,
    login_queue_wait, login_max_per_address, login_per_address_per_minute, login_exempt_loopback, hide_offline_realms,
    wrong_pass_max_count, wrong_pass_ban_time, wrong_pass_ban_type, totp_issuer, trash_days, first_realms_made, game_address, game_port, game_max_clients, game_max_per_address,
    game_per_address_per_minute, log_level};

// Whether a change applies to the running server at once (true) or at its next start (false: the listening
// address and port).
[[nodiscard]] bool applies_live(std::string_view key) noexcept;

} // namespace cm::login::setting

namespace cm::login
{

// The login state machine's settings, from the stored ones and the installation's secret.
[[nodiscard]] LoginSettings login_settings(store::Settings const& settings, std::array<std::uint8_t, 32> const& secret);

[[nodiscard]] WrongPassPolicy wrong_pass_policy(store::Settings const& settings);

} // namespace cm::login
