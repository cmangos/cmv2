// SPDX-License-Identifier: MIT
#include "cli/Table.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <utility>

namespace cm::cli
{

namespace json = boost::json;
using admin::ArgSpec;
using admin::ArgType;
using admin::CommandSpec;

namespace
{

std::vector<std::string_view> split_name(std::string_view name)
{
    std::vector<std::string_view> parts;
    while (true)
    {
        auto const dot = name.find('.');
        parts.push_back(name.substr(0, dot));
        if (dot == std::string_view::npos)
            break;
        name.remove_prefix(dot + 1);
    }
    return parts;
}

std::string option_name(std::string_view name)
{
    std::string out{name};
    std::ranges::replace(out, '_', '-');
    return out;
}

std::string lower(std::string_view text)
{
    std::string out{text};
    for (auto& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::optional<std::int64_t> parse_integer(std::string_view text) noexcept
{
    int base = 10;
    bool negative = false;
    if (text.starts_with('-'))
    {
        negative = true;
        text.remove_prefix(1);
        if (text.starts_with('-'))
            return std::nullopt;
    }
    if (text.starts_with("0x") || text.starts_with("0X"))
    {
        base = 16;
        text.remove_prefix(2);
    }
    std::int64_t value = 0;
    auto const [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    return negative ? -value : value;
}

std::optional<bool> parse_boolean(std::string_view text)
{
    auto const word = lower(text);
    if (word == "true" || word == "yes" || word == "on" || word == "1" || word == "enable")
        return true;
    if (word == "false" || word == "no" || word == "off" || word == "0" || word == "disable")
        return false;
    return std::nullopt;
}

// What is typed on one line: \n begins another.
std::string with_lines(std::string_view text)
{
    std::string out{text};
    for (std::size_t at = 0; (at = out.find("\\n", at)) != std::string::npos; ++at)
        out.replace(at, 2, "\n");
    return out;
}

// A command-line word → the argument's JSON value.
cm::expected<json::value, std::string> convert(ArgSpec const& spec, std::string_view text)
{
    switch (spec.type)
    {
    case ArgType::integer:
        if (auto const value = parse_integer(text))
            return *value;
        return cm::unexpected(std::format("{}: an integer, not '{}'", spec.name, text));
    case ArgType::boolean:
        if (auto const value = parse_boolean(text))
            return *value;
        return cm::unexpected(std::format("{}: on or off (true/false, yes/no), not '{}'", spec.name, text));
    case ArgType::choice:
    case ArgType::duration:
        // A number as a number; a name or "7d" as text: the service checks it.
        if (auto const value = parse_integer(text))
            return *value;
        return json::value(text);
    case ArgType::text:
        if (spec.lines)
            return json::value(with_lines(text));
        return json::value(text);
    case ArgType::password:
        return json::value(text);
    }
    return cm::unexpected(std::string{"unknown argument type"});
}

std::optional<ArgType> parse_type(std::string_view text) noexcept
{
    for (auto const type :
        {ArgType::text, ArgType::password, ArgType::integer, ArgType::boolean, ArgType::choice, ArgType::duration})
    {
        if (admin::to_string(type) == text)
            return type;
    }
    return std::nullopt;
}

// Readers of the members of api.commands' reply: nothing when absent, an error when of the wrong type.
struct Fields
{
    json::object const& object;
    std::string_view where;

    [[nodiscard]] cm::expected<std::string_view, std::string> text(std::string_view key) const
    {
        auto const* value = object.if_contains(key);
        if (value == nullptr || !value->is_string())
            return cm::unexpected(std::format("{}: no text '{}'", where, key));
        return std::string_view{value->get_string()};
    }
    [[nodiscard]] cm::expected<bool, std::string> flag(std::string_view key) const
    {
        auto const* value = object.if_contains(key);
        if (value == nullptr)
            return false;
        if (!value->is_bool())
            return cm::unexpected(std::format("{}: '{}' is not true or false", where, key));
        return value->get_bool();
    }
    [[nodiscard]] cm::expected<std::optional<std::int64_t>, std::string> integer(std::string_view key) const
    {
        auto const* value = object.if_contains(key);
        if (value == nullptr)
            return std::nullopt;
        if (value->is_int64())
            return value->get_int64();
        if (value->is_uint64() && value->get_uint64() <= std::uint64_t{std::numeric_limits<std::int64_t>::max()})
            return static_cast<std::int64_t>(value->get_uint64());
        return cm::unexpected(std::format("{}: '{}' is not an integer", where, key));
    }
};

} // namespace

std::string_view CommandTable::keep(std::string_view text)
{
    return m_texts.emplace_back(text);
}

cm::expected<CommandTable, std::string> CommandTable::from_json(json::value const& described)
{
    auto const* root = described.if_object();
    auto const* list = root != nullptr ? root->if_contains("commands") : nullptr;
    if (list == nullptr || !list->is_array())
        return cm::unexpected(std::string{"not a command table (no 'commands' list)"});

    CommandTable table;
    table.m_owned.reserve(list->as_array().size());
    for (auto const& item : list->as_array())
    {
        auto const* command = item.if_object();
        if (command == nullptr)
            return cm::unexpected(std::string{"a command is not an object"});
        Fields const fields{*command, "a command"};
        auto const name = fields.text("name");
        auto const summary = fields.text("summary");
        auto const writes = fields.flag("writes");
        auto const* args = command->if_contains("args");
        if (!name || !summary || !writes)
            return cm::unexpected(!name ? name.error() : !summary ? summary.error() : writes.error());
        if (name->empty())
            return cm::unexpected(std::string{"a command without a name"});
        std::string const where{*name};
        if (args != nullptr && !args->is_array())
            return cm::unexpected(std::format("{}: 'args' is not a list", where));

        static json::array const no_args;
        std::vector<ArgSpec> specs;
        for (auto const& arg_item : args != nullptr ? args->as_array() : no_args)
        {
            auto const* arg = arg_item.if_object();
            if (arg == nullptr)
                return cm::unexpected(std::format("{}: an argument is not an object", where));
            Fields const arg_fields{*arg, where};
            auto const arg_name = arg_fields.text("name");
            auto const type_name = arg_fields.text("type");
            auto const help = arg_fields.text("help");
            if (!arg_name || !type_name || !help)
                return cm::unexpected(!arg_name ? arg_name.error() : !type_name ? type_name.error() : help.error());
            auto const type = parse_type(*type_name);
            if (!type)
                return cm::unexpected(std::format("{}: unknown argument type '{}'", where, *type_name));
            ArgSpec spec{.name = table.keep(*arg_name), .type = *type, .help = table.keep(*help)};
            auto const required = arg_fields.flag("required");
            auto const positional = arg_fields.flag("positional");
            auto const rest = arg_fields.flag("rest");
            auto const lines = arg_fields.flag("lines");
            auto const min = arg_fields.integer("min");
            auto const max = arg_fields.integer("max");
            auto const max_length = arg_fields.integer("max_length");
            for (auto const* failed : {&required, &positional, &rest, &lines})
            {
                if (!*failed)
                    return cm::unexpected(failed->error());
            }
            for (auto const* failed : {&min, &max, &max_length})
            {
                if (!*failed)
                    return cm::unexpected(failed->error());
            }
            spec.required = *required;
            spec.positional = *positional;
            spec.rest = *rest;
            spec.lines = *lines;
            spec.min = min->value_or(spec.min);
            spec.max = max->value_or(spec.max);
            if (*max_length)
            {
                if (**max_length < 0)
                    return cm::unexpected(std::format("{}: a negative max_length", where));
                spec.max_length = static_cast<std::size_t>(**max_length);
            }
            if (auto const* choices = arg->if_contains("choices"))
            {
                if (!choices->is_object())
                    return cm::unexpected(std::format("{}: 'choices' is not an object", where));
                std::vector<admin::Choice> list_of_choices;
                for (auto const& choice : choices->as_object())
                {
                    if (!choice.value().is_int64())
                        return cm::unexpected(std::format("{}: the choice '{}' is not a number", where,
                            std::string_view{choice.key()}));
                    list_of_choices.push_back(admin::Choice{table.keep(choice.key()), choice.value().get_int64()});
                }
                spec.choices = table.m_choices.emplace_back(std::move(list_of_choices));
            }
            specs.push_back(spec);
        }
        auto const& kept = table.m_args.emplace_back(std::move(specs));
        table.m_owned.push_back(CommandSpec{table.keep(*name), table.keep(*summary), kept, *writes});
    }
    table.m_commands = table.m_owned;
    return table;
}

std::string command_words(CommandSpec const& command)
{
    std::string out{command.name};
    std::ranges::replace(out, '.', ' ');
    return out;
}

Found find_command(std::span<const CommandSpec> table, std::span<const std::string> words) noexcept
{
    Found best;
    for (auto const& command : table)
    {
        auto const parts = split_name(command.name);
        if (parts.size() > words.size() || parts.size() <= best.words)
            continue;
        if (std::equal(parts.begin(), parts.end(), words.begin(),
                [](std::string_view part, std::string const& word) { return part == word; }))
            best = Found{&command, parts.size()};
    }
    return best;
}

cm::expected<Invocation, std::string> parse_invocation(
    std::span<const CommandSpec> table, std::span<const std::string> words)
{
    auto const found = find_command(table, words);
    if (found.command == nullptr)
    {
        std::string given;
        for (auto const& word : words.first(std::min<std::size_t>(words.size(), 3)))
            given += (given.empty() ? "" : " ") + word;
        return cm::unexpected(std::format("unknown command '{}' (cm {} help lists them)", given,
            words.empty() ? std::string{} : words.front()));
    }
    auto const& command = *found.command;
    Invocation out;
    out.command = &command;

    auto const given = [&](ArgSpec const& spec) { return out.args.contains(spec.name); };
    auto const store = [&](ArgSpec const& spec, std::string_view text) -> cm::expected<void, std::string> {
        if (given(spec))
            return cm::unexpected(std::format("{} given twice", spec.name));
        auto value = convert(spec, text);
        if (!value)
            return cm::unexpected(std::move(value).error());
        out.args[spec.name] = std::move(*value);
        return {};
    };

    std::size_t next_positional = 0;
    std::vector<ArgSpec const*> positionals;
    for (auto const& spec : command.args)
    {
        if (spec.positional)
            positionals.push_back(&spec);
    }
    bool options_done = false;
    for (std::size_t i = found.words; i < words.size(); ++i)
    {
        std::string_view const word = words[i];
        if (!options_done && word == "--")
        {
            options_done = true;
            continue;
        }
        if (!options_done && word.size() > 2 && word.starts_with("--"))
        {
            auto name = std::string{word.substr(2)};
            std::optional<std::string> value;
            if (auto const equal = name.find('='); equal != std::string::npos)
            {
                value = name.substr(equal + 1);
                name.resize(equal);
            }
            std::ranges::replace(name, '-', '_');
            auto const* spec = admin::find_arg(command, name);
            if (spec == nullptr)
                return cm::unexpected(std::format("{}: unknown option --{}", command_words(command), option_name(name)));
            if (spec->type == ArgType::password)
            {
                // Alone, it asks for it; one that begins with "--" is written --password=--x.
                if (!value && (i + 1 == words.size() || words[i + 1].starts_with("--")))
                {
                    if (std::ranges::find(out.passwords, spec) == out.passwords.end())
                        out.passwords.push_back(spec);
                    continue;
                }
                if (!value)
                    value = words[++i];
            }
            if (!value)
            {
                if (spec->type == ArgType::boolean &&
                    (i + 1 >= words.size() || !parse_boolean(words[i + 1]).has_value()))
                    value = "true";
                else if (i + 1 < words.size())
                    value = words[++i];
                else
                    return cm::unexpected(std::format("--{}: a value is missing", option_name(name)));
            }
            if (auto const stored = store(*spec, *value); !stored)
                return cm::unexpected(stored.error());
            continue;
        }
        while (next_positional < positionals.size() && given(*positionals[next_positional]))
            ++next_positional;
        if (next_positional == positionals.size())
            return cm::unexpected(std::format("{}: unexpected argument '{}'", command_words(command), word));
        auto const& spec = *positionals[next_positional++];
        std::string text{word};
        if (spec.rest)
        {
            for (++i; i < words.size(); ++i)
                text += " " + words[i];
        }
        if (auto const stored = store(spec, text); !stored)
            return cm::unexpected(stored.error());
    }
    for (auto const& spec : command.args)
    {
        if (!spec.required)
            continue;
        if (given(spec))
            continue;
        if (spec.type == ArgType::password)
        {
            if (std::ranges::find(out.passwords, &spec) == out.passwords.end())
                out.passwords.push_back(&spec);
        }
        else if (admin::is_confirmation(spec))
            out.confirmation = &spec;
        else
            return cm::unexpected(std::format("{}: {} is missing", command_words(command),
                spec.positional ? std::format("<{}>", spec.name) : std::format("--{}", option_name(spec.name))));
    }
    std::erase_if(out.passwords, [&](ArgSpec const* spec) { return given(*spec); });
    return out;
}

} // namespace cm::cli
