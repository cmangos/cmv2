// SPDX-License-Identifier: MIT
// `cm log level <target> <level> [--for <duration> | --keep]` and `cm log status [<target>]`: the level of the logs, changed at
// once, over the links that exist already. One line for each process; one that cannot be reached is a line in error, and does not
// hold the others up.
#include "cli/Cli.h"
#include "cli/Terminal.h"

#include <cm/admin/Client.h>
#include <cm/link/Text.h>
#include <cm/link/msg/Supervision.h>

#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <format>

namespace cm::cli
{

namespace json = boost::json;

namespace
{

constexpr std::string_view usage_text = R"(usage: cm log level <target> <level> [--for <duration> | --keep] [--json]
         changes the level of logs at once, without a restart. Without --for or --keep, each process decides: a level more
         detailed than its configured one (the setting log.level) comes back by itself after 10 minutes; another is kept until
         the next order or a restart.
         --for <duration> (90s, 30m, 2h... at most 7 days): back after that time; --keep: until the next order or a restart
       cm log status [<target>] [--json]
         each process: its configured level, its level now, the time left
       cm log follow <target> [--level <level>]
         the lines as they are logged, each with its process, until Ctrl-C. --level: the least important ones shown (info by
         default); what the processes write elsewhere does not change. Lines a slow console lost are counted, and said

Targets: supervisor, login, store, social, web, relay, map; all (the default of log status)
Levels: error, warning, info, basic, detail, debug; configured: back to the configured level now
Exit codes: 0 every process answered; 1 some did not (they are listed); 2 bad usage; 3 the supervisor does not answer.
)";

constexpr std::array<std::string_view, 7> levels{"error", "warning", "info", "basic", "detail", "debug", "configured"};

std::string text_of(json::object const& entry, std::string_view key)
{
    auto const* value = entry.if_contains(key);
    if (value == nullptr)
        return {};
    return link::printable_text(value->is_string() ? std::string{std::string_view{value->get_string()}} : json::serialize(*value));
}

bool is_true(json::value const& entry, std::string_view key)
{
    auto const* object = entry.if_object();
    auto const* value = object != nullptr ? object->if_contains(key) : nullptr;
    return value != nullptr && value->is_bool() && value->get_bool();
}

std::string time_left(json::object const& entry)
{
    if (!is_true(entry, "ordered"))
        return "-";
    auto const* left = entry.if_contains("remaining_s");
    if (left == nullptr || !left->is_int64() || left->get_int64() == 0)
        return "kept (until the next order or a restart)";
    return admin::format_duration(left->get_int64()) + " left";
}

std::string render_levels(json::array const& processes)
{
    auto out = std::format("{:<10}  {:<10}  {:<10}  {}\n", "process", "configured", "now", "until");
    for (auto const& one : processes)
        if (auto const* entry = one.if_object())
            out += is_true(one, "ok") ? std::format("{:<10}  {:<10}  {:<10}  {}\n", text_of(*entry, "process"), text_of(*entry, "configured"),
                                            text_of(*entry, "effective"), time_left(*entry))
                                      : std::format("{:<10}  error: {}\n", text_of(*entry, "process"), text_of(*entry, "error"));
    return out;
}

int wrong(std::string_view why)
{
    say(stderr, "cm: log: {}\n\n{}", why, usage_text);
    return exit_usage;
}

} // namespace

std::string_view log_help() noexcept
{
    return usage_text;
}

cm::expected<json::object, std::string> parse_log_target(std::string_view word)
{
    if (word == "all")
        return json::object{};
    if (auto const service = admin::parse_service(word))
        return json::object{{"process", admin::to_string(*service)}};
    return cm::unexpected(std::format("unknown target '{}': supervisor, login, store, social, web, relay, map or all", word));
}

int run_log(std::span<const std::string> words, Options const& options)
{
    if (options.service)
        return wrong("the process is named without --service: cm log status store");
    if (words.size() < 2)
        return wrong("level, status or follow?");
    if (words[1] == "follow")
        return options.json ? wrong("--json does not go with log follow") : run_log_follow(words.subspan(2), options);
    bool const set = words[1] == "level";
    if (!set && words[1] != "status")
        return wrong(std::format("unknown command 'log {}'", words[1]));

    auto rest = words.subspan(2);
    json::object args; // status alone: all
    if (!rest.empty() && !rest.front().starts_with("--"))
    {
        auto target = parse_log_target(rest.front());
        if (!target)
            return wrong(target.error());
        args = std::move(*target);
        rest = rest.subspan(1);
    }
    else if (set)
        return wrong("which process? a target is missing");

    std::optional<std::int64_t> seconds; // 0: kept. Not said: each process decides
    for (std::size_t i = 0; i < rest.size(); ++i)
    {
        std::string_view const word = rest[i];
        if (set && (word == "--keep" || word == "--for" || word.starts_with("--for=")))
        {
            if (seconds)
                return wrong("one of --for and --keep, once");
            if (word == "--keep")
            {
                seconds = 0;
                continue;
            }
            if (word == "--for" && i + 1 == rest.size())
                return wrong("--for takes a duration (90s, 30m, 2h...)");
            auto const value = word == "--for" ? std::string_view{rest[++i]} : word.substr(6);
            auto const duration = admin::parse_duration(value);
            if (!duration || !duration->seconds || *duration->seconds < 1)
                return wrong(std::format("--for: a duration of at least 1 s (90s, 30m, 2h...), not '{}' (for good: --keep)", value));
            if (*duration->seconds > link::max_log_order_s)
                return wrong("--for: at most 7 days (longer: --keep, until the next order or a restart)");
            seconds = duration->seconds;
            continue;
        }
        if (word.starts_with("--"))
            return wrong(std::format("unknown option '{}'", word));
        if (!set || args.contains("level"))
            return wrong(std::format("unexpected argument '{}'", word));
        if (std::ranges::find(levels, word) == levels.end())
            return wrong(std::format("unknown level '{}'", word));
        args["level"] = word;
    }
    if (set && !args.contains("level"))
        return wrong("which level?");
    if (seconds)
        args["seconds"] = *seconds;

    auto const answer = admin::ask(options.data_dir, admin::Service::supervisor,
        admin::Request{1, set ? "log.level" : "log.status", std::move(args)}, admin::quick_timeout);
    if (!answer)
    {
        say(stderr, "cm: {}", answer.error());
        return exit_unreachable;
    }
    if (options.json)
        say(stdout, "{}", answer->line);
    auto const& result = answer->reply.result;
    if (!result)
    {
        if (!options.json)
            say(stderr, "cm: {} ({})", result.error().message, result.error().code);
        return exit_refused;
    }
    auto const* data = result->if_object();
    auto const* processes = data != nullptr ? data->if_contains("processes") : nullptr;
    if (processes == nullptr || !processes->is_array())
    {
        say(stderr, "cm: an answer without its processes");
        return exit_refused;
    }
    if (!options.json)
        put(stdout, render_levels(processes->get_array()));
    return std::ranges::all_of(processes->get_array(), [](auto const& one) { return is_true(one, "ok"); }) ? exit_ok : exit_refused;
}

} // namespace cm::cli
