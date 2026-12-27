// SPDX-License-Identifier: MIT
#include <cm/supervise/Settings.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <system_error>

namespace cm::supervise
{

namespace
{

using std::chrono::milliseconds;
using store::SettingDef;
using store::SettingType;

constexpr std::int64_t day_ms = 24LL * 3600 * 1000;

constexpr std::array settings{
    SettingDef{"process.heartbeat_ms", SettingType::integer, "1000",
               "heartbeat interval on the links with the supervised processes", 10, 60'000},
    SettingDef{"process.connect_timeout_ms", SettingType::integer, "30000",
               "a launched process must connect within this time", 100, day_ms},
    SettingDef{"process.freeze_timeout_ms", SettingType::integer, "30000",
               "a process silent this long (or not back this long after a cut) is frozen: stopped", 100, day_ms},
    SettingDef{"process.stop_grace_ms", SettingType::integer, "10000",
               "after a stop message, wait this long before killing", 0, day_ms},
    SettingDef{"restart.delay_min_ms", SettingType::integer, "1000",
               "first delay before restarting a failed process (when it is restarted)", 0, day_ms},
    SettingDef{"restart.delay_max_ms", SettingType::integer, "60000", "the restart delay doubles up to this", 0,
               day_ms},
    SettingDef{"restart.max_failures", SettingType::integer, "5", "give up after this many failures...", 1, 1'000},
    SettingDef{"restart.window_s", SettingType::integer, "600", "...within this many seconds", 1, 86'400},
    SettingDef{"memory.alert_mb", SettingType::integer, "8192",
               "alarm when a process's resident memory is above (0: never)", 0, 1LL << 30},
    SettingDef{"memory.sample_ms", SettingType::integer, "5000", "how often the processes' memory is sampled", 10,
               day_ms},
    SettingDef{"process.listen_port", SettingType::integer, "0",
               "port of the supervision link on loopback (0: chosen at the first start outside the system's "
               "ephemeral ports, then kept); applies at the next start, with no process running",
               0, 65'535},
};

bool same_key(std::string_view a, std::string_view b) noexcept
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        return lower(x) == lower(y);
    });
}

std::int64_t number(std::string_view text) noexcept
{
    std::int64_t value = 0;
    (void)std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

} // namespace

std::span<const store::SettingDef> setting_table() noexcept
{
    return settings;
}

const store::SettingDef* find_setting(std::string_view key) noexcept
{
    for (auto const& setting : settings)
        if (same_key(setting.key, key))
            return &setting;
    return nullptr;
}

cm::expected<Settings, std::string> make_settings(const std::map<std::string, std::string>& stored,
                                                  std::string_view program)
{
    std::map<std::string_view, std::int64_t> values;
    for (auto const& setting : settings)
        values[setting.key] = number(setting.default_value);
    for (auto const& [key, text] : stored)
    {
        auto const* setting = find_setting(key);
        if (!setting)
            continue; // not a supervision setting
        auto const value = store::normalise_setting(*setting, text);
        if (!value)
            return cm::unexpected(std::format("setting {}: stored value \"{}\" is invalid ({}): {} setting set {} <value>, or {} "
                                              "setting reset {}",
                key, text, value.error().message, program, setting->key, program, setting->key));
        values[setting->key] = number(*value);
    }
    auto ms = [&](std::string_view key) { return milliseconds{values[key]}; };

    Settings result;
    result.heartbeat = ms("process.heartbeat_ms");
    result.connect_timeout = ms("process.connect_timeout_ms");
    result.freeze_timeout = std::max(ms("process.freeze_timeout_ms"), 2 * result.heartbeat);
    result.stop_grace = ms("process.stop_grace_ms");
    result.restart_delay_min = ms("restart.delay_min_ms");
    result.restart_delay_max = std::max(ms("restart.delay_max_ms"), result.restart_delay_min);
    result.restart_max_failures = static_cast<std::uint32_t>(values["restart.max_failures"]);
    result.restart_window = std::chrono::seconds{values["restart.window_s"]};
    result.memory_alert_mb = static_cast<std::uint64_t>(values["memory.alert_mb"]);
    result.memory_sample = ms("memory.sample_ms");
    result.listen_port = static_cast<std::uint16_t>(values["process.listen_port"]);
    return result;
}

milliseconds backoff(milliseconds min, milliseconds max, std::uint32_t attempt) noexcept
{
    auto delay = min;
    for (std::uint32_t i = 0; i < attempt && delay < max; ++i)
        delay *= 2;
    return std::min(delay, max);
}

} // namespace cm::supervise
