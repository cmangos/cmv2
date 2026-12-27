// SPDX-License-Identifier: MIT
// The supervision settings, the same for every supervisor (the supervisor, a node): each has a default compiled in, so an
// empty store works. A program lists these definitions in its own settings table (next to its own), keeps the values
// that differ from the defaults in its database, and reads them at start. Keys and definitions follow lib/store
// (lower case, dotted).
//
//   process.heartbeat_ms         1000   heartbeat interval on the links with the children
//   process.connect_timeout_ms  30000   a launched child must connect within this time (its token's validity too)
//   process.freeze_timeout_ms   30000   no life sign this long, or not back this long after a cut: frozen
//   process.stop_grace_ms       10000   stop message → killed, unless the order says otherwise
//   restart.delay_min_ms         1000   for a child that is restarted (the supervisor's services): the first delay...
//   restart.delay_max_ms        60000   ...doubles up to this...
//   restart.max_failures            5   ...and after this many failures...
//   restart.window_s              600   ...within this window, it is given up (reported, forgotten)
//   memory.alert_mb              8192   resident memory above it: an alarm (0: never)
//   memory.sample_ms             5000   how often the children's memory is sampled
//   process.listen_port             0   the supervision link's port on loopback; 0: chosen at the first start outside
//                                       the system's ephemeral ports (a restart finds it free), then kept
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Settings.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace cm::supervise
{

struct Settings
{
    std::chrono::milliseconds heartbeat{1'000};
    std::chrono::milliseconds connect_timeout{30'000};
    std::chrono::milliseconds freeze_timeout{30'000};
    std::chrono::milliseconds stop_grace{10'000};
    std::chrono::milliseconds restart_delay_min{1'000};
    std::chrono::milliseconds restart_delay_max{60'000};
    std::uint32_t restart_max_failures = 5;
    std::chrono::seconds restart_window{600};
    std::uint64_t memory_alert_mb = 8'192;
    std::chrono::milliseconds memory_sample{5'000};
    std::uint16_t listen_port = 0; // 0: the port kept in the store, or one chosen outside the ephemeral ports
};

// The definitions above, for a program's settings table.
[[nodiscard]] std::span<const store::SettingDef> setting_table() noexcept;
[[nodiscard]] const store::SettingDef* find_setting(std::string_view key) noexcept;

// The supervision settings from a program's stored values (keys without case; other keys are not ours and are
// ignored). An invalid stored value is an error that names the setting and how to fix it with `program`'s command
// line ("<program> setting set <key> <value>"). Values are kept consistent: min <= max, a freeze timeout of at least
// two heartbeats.
[[nodiscard]] cm::expected<Settings, std::string> make_settings(const std::map<std::string, std::string>& stored,
                                                                std::string_view program);

// Growing delay: min, 2 min, 4 min... capped at max. `attempt` counts from 0.
[[nodiscard]] std::chrono::milliseconds backoff(std::chrono::milliseconds min, std::chrono::milliseconds max,
                                                std::uint32_t attempt) noexcept;

} // namespace cm::supervise
