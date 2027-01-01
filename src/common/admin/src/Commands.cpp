// SPDX-License-Identifier: MIT
#include <cm/admin/Commands.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <array>
#include <charconv>
#include <format>
#include <string>

namespace cm::admin
{

namespace json = boost::json;

std::string_view to_string(ArgType type) noexcept
{
    switch (type)
    {
    case ArgType::text:
        return "text";
    case ArgType::password:
        return "password";
    case ArgType::integer:
        return "integer";
    case ArgType::boolean:
        return "boolean";
    case ArgType::choice:
        return "choice";
    case ArgType::duration:
        return "duration";
    }
    return "?";
}

CommandSpec const* find_command(std::span<const CommandSpec> commands, std::string_view name) noexcept
{
    for (auto const& command : commands)
    {
        if (command.name == name)
            return &command;
    }
    return nullptr;
}

std::string_view domain_of(std::string_view command) noexcept
{
    return command.substr(0, command.find('.'));
}

ArgSpec const* find_arg(CommandSpec const& command, std::string_view name) noexcept
{
    for (auto const& arg : command.args)
    {
        if (arg.name == name)
            return &arg;
    }
    return nullptr;
}

json::value describe_commands(std::span<const CommandSpec> commands)
{
    json::array list;
    for (auto const& command : commands)
    {
        json::array args;
        for (auto const& arg : command.args)
        {
            json::object out{{"name", arg.name}, {"type", to_string(arg.type)}, {"help", arg.help},
                {"required", arg.required}, {"positional", arg.positional}, {"rest", arg.rest}};
            if (arg.type == ArgType::integer || arg.type == ArgType::choice)
            {
                out["min"] = arg.min;
                out["max"] = arg.max;
            }
            if (arg.type == ArgType::text || arg.type == ArgType::password)
                out["max_length"] = static_cast<std::int64_t>(arg.max_length);
            if (arg.lines)
                out["lines"] = true;
            if (!arg.choices.empty())
            {
                json::object choices;
                for (auto const& choice : arg.choices)
                    choices[choice.name] = choice.value;
                out["choices"] = std::move(choices);
            }
            args.push_back(std::move(out));
        }
        list.push_back(json::object{{"name", command.name}, {"summary", command.summary}, {"writes", command.writes},
            {"args", std::move(args)}});
    }
    return json::object{{"version", 1}, {"commands", std::move(list)}};
}

std::optional<Duration> parse_duration(std::string_view text) noexcept
{
    constexpr std::int64_t limit = std::int64_t{100} * 366 * 86400;
    if (text == "permanent")
        return Duration{};
    if (text.empty())
        return std::nullopt;
    std::int64_t total = 0;
    while (!text.empty())
    {
        std::int64_t number = 0;
        auto const [end, ec] = std::from_chars(text.data(), text.data() + text.size(), number);
        if (ec != std::errc{} || number < 0 || number > limit)
            return std::nullopt;
        text.remove_prefix(static_cast<std::size_t>(end - text.data()));
        std::int64_t unit = 1;
        if (!text.empty())
        {
            switch (text.front())
            {
            case 's':
                unit = 1;
                break;
            case 'm':
                unit = 60;
                break;
            case 'h':
                unit = 3600;
                break;
            case 'd':
                unit = 86400;
                break;
            case 'w':
                unit = std::int64_t{7} * 86400;
                break;
            default:
                return std::nullopt;
            }
            text.remove_prefix(1);
        }
        else if (total != 0)
            return std::nullopt; // "1h30": a unit is required after the first part
        if (number > limit / unit)
            return std::nullopt;
        total += number * unit;
        if (total > limit)
            return std::nullopt;
    }
    if (total <= 0)
        return std::nullopt;
    return Duration{total};
}

std::string format_duration(std::int64_t seconds)
{
    if (seconds < 60)
        return std::format("{}s", seconds);
    auto const days = seconds / 86400;
    auto const hours = seconds % 86400 / 3600;
    auto const minutes = seconds % 3600 / 60;
    std::string out;
    if (days > 0)
        out += std::format("{}d ", days);
    if (days > 0 || hours > 0)
        out += std::format("{}h ", hours);
    out += std::format("{}m", minutes);
    return out;
}

} // namespace cm::admin
