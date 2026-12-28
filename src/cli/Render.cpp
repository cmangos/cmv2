// SPDX-License-Identifier: MIT
// Replies for people: objects as "key: value" lines, lists as tables, times as local dates. A few commands have columns chosen for
// them; any other one, a new service's too, is shown whole.
#include "cli/Cli.h"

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
    if (auto const* applies = object->if_contains("applies"); applies != nullptr && *applies == "next_start")
        out += "(applies at the service's next start)\n";
    return out;
}

} // namespace cm::cli
