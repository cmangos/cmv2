// SPDX-License-Identifier: MIT
// Replies for people: objects as "key: value" lines, lists as tables, times as local dates. A few commands have columns chosen for
// them; any other one, a new service's too, is shown whole.
#include "cli/Cli.h"

#include <cm/link/Expansion.h>
#include <cm/link/Text.h>

#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <ctime>
#include <format>
#include <vector>

namespace cm::cli
{

namespace json = boost::json;

namespace
{

bool is_time(std::string_view key) noexcept
{
    return key.ends_with("_at") || key.ends_with("_until") || key == "at";
}

// A list of objects, or of lists: no place for it in one cell.
bool is_nested(json::value const& value)
{
    auto const* list = value.if_array();
    return value.is_object() || (list != nullptr && std::ranges::any_of(*list, [](auto const& one) { return one.is_structured(); }));
}

// The numbers of a realm's type that have a name (its icon in the client's list).
std::string realm_type(std::int64_t value)
{
    switch (value)
    {
    case 0:
        return "normal";
    case 1:
        return "pvp";
    case 6:
        return "rp";
    case 8:
        return "rppvp";
    default:
        return std::to_string(value);
    }
}

std::string expansion(std::int64_t value)
{
    return value < 0 || value > static_cast<std::int64_t>(link::last_expansion)
        ? std::to_string(value)
        : std::string{link::to_string(static_cast<link::Expansion>(value))};
}

// One value in one cell, or after "key: ". A text may come from anywhere: it never drives the terminal.
std::string scalar(std::string_view key, json::value const& value)
{
    if (value.is_null())
        return key == "expires_at" ? "permanent" : "-";
    if (auto const* flag = value.if_bool())
        return *flag ? "yes" : "no";
    if (auto const* text = value.if_string())
        return link::printable_text(std::string_view{*text});
    if (auto const* number = value.if_int64())
    {
        if (is_time(key))
            return *number == 0 ? "-" : local_time(*number);
        if (key == "uptime")
            return admin::format_duration(*number);
        if (key == "expansion")
            return expansion(*number);
        if (key == "type")
            return realm_type(*number);
        return std::to_string(*number);
    }
    if (auto const* list = value.if_array(); list != nullptr && !is_nested(value))
    {
        std::string out;
        for (auto const& item : *list)
            out += (out.empty() ? "" : " ") + scalar(key, item);
        return out.empty() ? "-" : out;
    }
    return link::printable_text(json::serialize(value));
}

// A table of objects: these columns, or all those that hold one value.
std::string table(json::array const& rows, std::span<const std::string_view> wanted, std::string_view indent)
{
    if (rows.empty())
        return std::format("{}(none)\n", indent);
    std::vector<std::string> columns{wanted.begin(), wanted.end()};
    if (wanted.empty())
        for (auto const& row : rows)
            if (auto const* fields = row.if_object())
                for (auto const& member : *fields)
                    if (!is_nested(member.value()) && std::ranges::find(columns, std::string_view{member.key()}) == columns.end())
                        columns.emplace_back(member.key());
    std::vector<std::vector<std::string>> lines{columns};
    std::vector<std::size_t> widths(columns.size());
    for (auto const& row : rows)
    {
        auto const* fields = row.if_object();
        auto& line = lines.emplace_back();
        for (auto const& column : columns)
        {
            auto const* value = fields != nullptr ? fields->if_contains(column) : nullptr;
            line.push_back(value != nullptr ? scalar(column, *value) : std::string{});
        }
    }
    for (auto const& line : lines)
        for (std::size_t c = 0; c < line.size(); ++c)
            widths[c] = std::max(widths[c], line[c].size());
    std::string out;
    for (auto const& line : lines)
    {
        std::string text{indent};
        for (std::size_t c = 0; c < line.size(); ++c)
            text += std::format("{:<{}}  ", line[c], widths[c]);
        text.erase(text.find_last_not_of(' ') + 1);
        out += text + "\n";
    }
    return out;
}

std::string tree(json::object const& object, std::string const& indent)
{
    auto const is_table = [](json::value const& value) {
        auto const* list = value.if_array();
        return list != nullptr && !list->empty() && list->front().is_object();
    };
    // The keys of the values written on their line, aligned.
    std::size_t width = 0;
    for (auto const& member : object)
        if (!member.value().is_object() && !is_table(member.value()))
            width = std::max(width, member.key().size() + 1);
    std::string out;
    for (auto const& member : object)
    {
        auto const key = link::printable_text(member.key());
        auto const& value = member.value();
        if (auto const* nested = value.if_object())
            out += std::format("{}{}:\n{}", indent, key, tree(*nested, indent + "  "));
        else if (is_table(value))
            out += std::format("{}{}:\n{}", indent, key, table(value.get_array(), {}, indent + "  "));
        else
            out += std::format("{}{:<{}}  {}\n", indent, key + ":", width, scalar(member.key(), value));
    }
    return out;
}

json::array const* list_in(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    return value != nullptr ? value->if_array() : nullptr;
}

constexpr std::array<std::string_view, 9> service_columns{
    "service", "state", "pid", "memory_mb", "failures", "restarts", "link", "changed_at", "detail"};

} // namespace

std::string local_time(std::int64_t unix_time)
{
    auto const seconds = static_cast<std::time_t>(unix_time);
    std::tm parts{};
#ifdef _WIN32
    bool const known = ::localtime_s(&parts, &seconds) == 0;
#else
    bool const known = ::localtime_r(&seconds, &parts) != nullptr;
#endif
    if (!known)
        return std::to_string(unix_time);
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour,
        parts.tm_min, parts.tm_sec);
}

std::string render(admin::CommandSpec const& command, json::value const& data)
{
    auto const name = command.name;
    auto const* object = data.if_object();
    if (object == nullptr)
        return data.is_null() ? std::string{} : scalar("", data) + "\n";

    if (name == "api.ping")
    {
        auto const* service = object->if_contains("service");
        return std::format("{} answers\n", service != nullptr ? scalar("", *service) : "the service");
    }
    if (name == "service.list")
        if (auto const* rows = list_in(*object, "services"))
            return table(*rows, service_columns, "");
    if (name == "service.start" || name == "service.stop" || name == "service.restart")
    {
        auto out = table(json::array{data}, service_columns, "");
        if (object->contains("already"))
            out += "(nothing to do: it was so already)\n";
        else
            out += "(under way: cm service list shows it)\n";
        return out;
    }
    if (name == "account.list")
        if (auto const* rows = list_in(*object, "accounts"))
        {
            constexpr std::array<std::string_view, 8> columns{
                "id", "name", "gm", "clients", "banned", "locked", "totp", "last_logon_at"};
            constexpr std::array<std::string_view, 6> of_trash{"id", "name", "characters", "deleted_at", "erase_at", "erasing"};
            auto out = object->contains("to_empty") ? table(*rows, of_trash, "") : table(*rows, columns, "");
            if (auto const* total = object->if_contains("total"))
                out += std::format("{} shown, {} matching\n", rows->size(), scalar("", *total));
            return out;
        }
    if (name == "realm.list")
        if (auto const* rows = list_in(*object, "realms"))
        {
            constexpr std::array<std::string_view, 12> columns{"id", "name", "expansion", "type", "address", "port",
                "served_builds", "online", "state", "players", "max_players", "allowed_security"};
            auto out = table(*rows, columns, "");
            for (auto const& row : *rows)
                if (auto const* realm = row.if_object())
                    if (auto const* motd = realm->if_contains("motd"); motd != nullptr && motd->is_string() && !motd->get_string().empty())
                        out += std::format("message of the day of {}: {}\n", scalar("", realm->at("name")), scalar("", *motd));
            return out;
        }
    if (name == "account.history")
    {
        std::string out;
        for (auto const& [title, key] : {std::pair{"Logons", "logons"}, std::pair{"Bans", "bans"}, std::pair{"Other accounts of its addresses", "others"}})
            if (auto const* rows = list_in(*object, key))
                out += std::format("{}:\n{}", title, table(*rows, {}, "  "));
        return out;
    }
    if (name == "ban.list")
    {
        std::string out;
        if (auto const* rows = list_in(*object, "accounts"))
            out += "Account bans:\n" + table(*rows, {}, "  ");
        if (auto const* rows = list_in(*object, "ips"))
            out += "Address bans:\n" + table(*rows, {}, "  ");
        return out;
    }
    if (name == "setting.list")
        if (auto const* rows = list_in(*object, "settings"))
        {
            constexpr std::array<std::string_view, 4> columns{"key", "value", "is_default", "applies"};
            auto out = table(*rows, columns, "");
            if (auto const* unknown = list_in(*object, "unknown"); unknown != nullptr && !unknown->empty())
                out += std::format("unknown to this version (ignored): {}\n", scalar("", *unknown));
            return out;
        }
    if (name == "api.commands")
        if (auto const* rows = list_in(*object, "commands"))
        {
            constexpr std::array<std::string_view, 3> columns{"name", "writes", "summary"};
            return table(*rows, columns, "");
        }
    auto out = tree(*object, "");
    if (name == "account.totp" && object->contains("uri"))
        out += "\nScan the uri (as a QR code) or type the secret in the authenticator app: it is shown only this once.\n";
    if (auto const* applies = object->if_contains("applies"); applies != nullptr && *applies == "next_start")
        out += "(applies at the service's next start)\n";
    else if (applies != nullptr && *applies == "live_or_next_start")
        out += "(each program of the realm applies it live where it can, otherwise at its next start)\n";
    return out;
}

} // namespace cm::cli
