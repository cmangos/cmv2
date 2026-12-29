// SPDX-License-Identifier: MIT
// Where a command goes, the help, and a command's round trip to its service.
#include "cli/Cli.h"
#include "cli/Terminal.h"

#include <cm/admin/Client.h>
#include <cm/admin/Socket.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>

#include <boost/json/serialize.hpp>

#include <algorithm>
#include <format>
#include <iterator>
#include <thread>
#include <utility>
#include <vector>

namespace cm::cli
{

namespace json = boost::json;
using admin::ArgSpec;
using admin::ArgType;
using admin::CommandSpec;
using admin::Reach;
using admin::Service;

namespace
{

constexpr std::string_view service_choices = "supervisor|login|store|social|web|relay|map";
constexpr int help_width = 28;

std::string option_name(std::string_view name)
{
    std::string out{name};
    std::ranges::replace(out, '_', '-');
    return out;
}

std::string joined(std::span<const std::string> words, std::size_t at_most)
{
    std::string out;
    for (auto const& word : words.first(std::min(words.size(), at_most)))
        out += (out.empty() ? "" : " ") + word;
    return out;
}

std::string placeholder(ArgSpec const& spec)
{
    if (!spec.choices.empty())
    {
        std::string names;
        for (auto const& choice : spec.choices)
        {
            if (!names.empty())
                names += '|';
            names += choice.name;
        }
        return names;
    }
    switch (spec.type)
    {
    case ArgType::integer:
        return std::format("{}..{}", spec.min, spec.max);
    case ArgType::boolean:
        return "on|off";
    default:
        return std::string{spec.name};
    }
}

std::string command_help(CommandSpec const& command)
{
    auto out = std::format("usage: {}\n\n{}.\n", usage_line(command), command.summary);
    if (!command.args.empty())
        out += "\n";
    for (auto const& arg : command.args)
    {
        bool const password = arg.type == ArgType::password;
        auto const name = arg.positional ? std::format("<{}>", arg.name) : std::format("--{}", option_name(arg.name));
        std::string_view const note = password ? (arg.required ? " (asked when it is not given)" : " (optional; alone: asked)") : admin::is_confirmation(arg) ? " (asked when it is not given)" : arg.required ? "" : " (optional)";
        out += std::format("  {:<20} {}{}\n", name, arg.help, note);
    }
    return out;
}

// The commands of a domain, with their usage. Empty if it has none.
std::string domain_commands(std::span<const CommandSpec> table, std::string_view domain)
{
    std::string out;
    for (auto const& command : table)
    {
        if (admin::domain_of(command.name) != domain)
            continue;
        if (out.empty())
            out = std::format("Commands of '{}':\n\n", domain);
        bool const password =
            std::ranges::any_of(command.args, [](auto const& arg) { return arg.type == ArgType::password && arg.required; });
        out += std::format("  {}\n      {}{}\n", usage_line(command), command.summary,
            password ? " (the password is asked when it is not given)" : "");
    }
    return out;
}

// Nothing when the service answers on its socket; else why not, for people.
std::optional<std::string> unreachable(Service service, Options const& options)
{
    auto const socket = admin::socket_path(options.data_dir, service);
    auto const shown = cm::paths::to_utf8(socket);
    switch (admin::probe_socket(socket))
    {
    case admin::SocketState::answers:
        return std::nullopt;
    case admin::SocketState::refused:
        return std::format("{} cannot be reached: run this as the user of the server", shown);
    case admin::SocketState::not_socket:
        return std::format("{} is not a socket", shown);
    case admin::SocketState::absent:
    case admin::SocketState::stale:
        break;
    }
    return std::format("{} is not running: no answer on {}.\nStart the server: cm --data {}", admin::to_string(service), shown,
        cm::paths::to_utf8(options.data_dir));
}

cm::expected<CommandTable, std::string> read_table(Service service, cm::expected<admin::Reply, std::string> const& reply)
{
    if (!reply)
        return cm::unexpected(reply.error());
    if (!reply->result)
        return cm::unexpected(std::format("{} does not give its commands: {} ({})", admin::to_string(service),
            reply->result.error().message, reply->result.error().code));
    auto table = CommandTable::from_json(*reply->result);
    if (!table)
        return cm::unexpected(std::format("unreadable commands from {}: {}", admin::to_string(service), table.error()));
    return table;
}

cm::expected<CommandTable, std::string> fetch_table(Service service, Options const& options)
{
    if (auto const why = unreachable(service, options))
        return cm::unexpected(*why);
    auto const answer = admin::ask(options.data_dir, service, admin::Request{1, "api.commands", {}}, admin::quick_timeout);
    if (!answer)
        return cm::unexpected(answer.error());
    return read_table(service, answer->reply);
}

constexpr std::string_view general_usage = R"(usage: cm [--data <dir>] [--logs <dir>]
         the whole server: starts the login service, the store, the social service, the map, the relay and the web page, and watches
         them.
         Ctrl-C, or cm stop from elsewhere, stops everything in order
       cm login|store|social|web|relay|map [--data <dir>]
         one of its services, alone
       cm status [--json]
         every service in one view
       cm stop
         stops the whole server in order; returns once it has ended
       cm log level|status|follow ...
         the level of the logs, changed at once; their lines as they come (cm log help)
       cm <domain> <verb> [arguments...] [--service <name>] [--json]
         a command to a running service: they are listed below

Options:
  --data <dir>      its databases, keys, sockets and logs (default: the folder data, beside the program).
                    A relative folder is read from the folder of the program, never from the current one
  --logs <dir>      where the logs go from now on (default: logs, in the data)
  --service <name>  the service meant, for the commands every service has: supervisor, login, store, social, relay, map
                    or web
  --json            the reply as one JSON line, for scripts
  --version, --help
)";

constexpr std::string_view general_footer = R"(
A password is asked on the terminal, or read as one line from stdin when it is not a terminal. --password <it> gives it at once,
but the history of the terminal keeps it.
Details: cm <domain> help, cm <domain> <verb> --help.
Exit codes: 0 done; 1 refused (the reason is printed); 2 bad usage; 3 the service does not answer.
)";

constexpr std::string_view status_help = R"(usage: cm status [--json]
         every service, asked at once, in one view; one that does not answer is shown so
       cm status --service <name> [--json]
         all that one service says of itself

Exit codes: 0 at least one service answered; 3 none did.
)";

std::string general_help(Options const& options)
{
    std::string out{general_usage};

    // The commands of the services that run, asked all at once.
    std::vector<admin::Exchange> exchanges;
    std::vector<Service> asked;
    for (auto const service : admin::all_services)
    {
        auto const socket = admin::socket_path(options.data_dir, service);
        if (admin::probe_socket(socket) != admin::SocketState::answers)
            continue;
        exchanges.push_back({socket, admin::to_string(service), admin::encode_request(admin::Request{1, "api.commands", {}})});
        asked.push_back(service);
    }
    admin::exchange_all(exchanges, admin::quick_timeout);

    for (auto const service : admin::all_services)
    {
        auto table = cm::expected<CommandTable, std::string>{cm::unexpected(std::string{})};
        if (auto const at = std::ranges::find(asked, service); at != asked.end())
            if (auto const& reply = exchanges[static_cast<std::size_t>(at - asked.begin())].reply)
                table = read_table(service, admin::parse_reply(*reply));
        out += std::format("\n{}{}:\n", admin::to_string(service), table ? "" : " (not running: its commands are listed while it runs)");
        bool any = false;
        for (auto const& domain : admin::domains)
        {
            if (domain.reach != Reach::one || domain.service != service)
                continue;
            if (!table)
                out += std::format("  {:<{}} {}\n", domain.name, help_width, domain.summary);
            else
                for (auto const& command : table->commands())
                    // The two that have words of their own are told above.
                    if (admin::domain_of(command.name) == domain.name && domain.name != "log" && command.name != "service.shutdown")
                    {
                        out += std::format("  {:<{}} {}\n", command_words(command), help_width, command.summary);
                        any = true;
                    }
        }
        if (table && !any)
            out += "  (none yet)\n";
    }

    out += std::format("\nEvery service has these (--service {}):\n", service_choices);
    for (auto const& command : admin::generic::commands)
        out += std::format("  {:<{}} {}\n", command_words(command), help_width, command.summary);
    return out += general_footer;
}

std::string help(std::span<const std::string> words, Options const& options)
{
    if (words.empty())
        return general_help(options);
    if (words.front() == "log")
        return std::string{log_help()};
    if (words.front() == "stop")
        return "usage: cm stop [--data <dir>]\n\nstops the whole server in order, and returns once it has ended.\n";
    auto const* domain = admin::find_domain(words.front());
    if (domain == nullptr)
    {
        auto const service = admin::parse_service(words.front()).has_value(); // `cm login --help`
        return (service ? std::string{} : std::format("cm: no command '{}'\n\n", words.front())) + general_help(options);
    }
    if (domain->reach != Reach::one)
    {
        if (domain->reach == Reach::every)
            return std::string{status_help};
        auto const found = find_command(admin::generic::commands, words);
        return (found.command != nullptr ? command_help(*found.command) : domain_commands(admin::generic::commands, domain->name)) +
               std::format("\nEvery service has its own: name it with --service {}.\n", service_choices);
    }
    auto const table = fetch_table(domain->service, options);
    if (!table)
        return std::format("{}: {}.\nAnswered by {}, whose commands are listed while it runs.\ncm: {}\n", domain->name,
            domain->summary, admin::to_string(domain->service), table.error());
    if (auto const found = find_command(table->commands(), words); found.command != nullptr)
        return command_help(*found.command);
    auto const listed = domain_commands(table->commands(), domain->name);
    return !listed.empty() ? listed
                           : std::format("{}: {}.\n{} has no '{}' command yet.\n", domain->name, domain->summary,
                                 admin::to_string(domain->service), domain->name);
}

int run_status(std::span<const std::string> words, Options const& options)
{
    if (words.size() > 1)
    {
        say(stderr, "cm: status: unexpected argument '{}'\n{}", words[1], status_help);
        return exit_usage;
    }
    auto const states = gather_status(options.data_dir, admin::quick_timeout);
    if (options.json)
        say(stdout, "{}", json::serialize(json::object{{"ok", true}, {"data", status_json(options.data_dir, states)}}));
    else
        put(stdout, render_status(options.data_dir, states));
    if (std::ranges::any_of(states, [](auto const& state) { return state.state == ServiceState::State::running; }))
        return exit_ok;
    say(stderr, "cm: the server is not running (start it: cm --data {})", cm::paths::to_utf8(options.data_dir));
    return exit_unreachable;
}

// service.shutdown to the supervisor, then waits for it to end (an init system waits with it).
int run_stop(std::span<const std::string> words, Options const& options)
{
    if (words.size() > 1 || options.service)
    {
        say(stderr, "cm: stop takes nothing: it stops the whole server (one service: cm service stop <service>)");
        return exit_usage;
    }
    if (auto const why = unreachable(Service::supervisor, options))
    {
        say(stderr, "cm: {}", *why);
        return exit_unreachable;
    }
    auto const answer =
        admin::ask(options.data_dir, Service::supervisor, admin::Request{1, "service.shutdown", {}}, admin::quick_timeout);
    if (!answer)
    {
        say(stderr, "cm: {}", answer.error());
        return exit_unreachable;
    }
    if (!answer->reply.result)
    {
        say(stderr, "cm: {} ({})", answer->reply.result.error().message, answer->reply.result.error().code);
        return exit_refused;
    }
    auto const* data = answer->reply.result->if_object();
    auto const integer = [&](std::string_view key, std::int64_t fallback) {
        auto const* value = data != nullptr ? data->if_contains(key) : nullptr;
        return value != nullptr && value->is_int64() ? value->get_int64() : fallback;
    };
    auto const pid = static_cast<supervise::platform::Pid>(integer("pid", 0));
    auto const deadline = std::chrono::seconds{integer("deadline_s", 180)};
    // Its pid may be another's once it has ended.
    auto const tag = supervise::platform::process_tag(pid);
    if (options.json)
        say(stdout, "{}", answer->line);
    else
        say(stdout, "stopping the server on {}: relay, map, social, login, store, web in this order, each with {} s to end; then the supervisor (pid {})",
            cm::paths::to_utf8(options.data_dir), integer("grace_s", 0), pid);
    auto const until = std::chrono::steady_clock::now() + deadline;
    while (tag && supervise::platform::process_tag(pid) == tag)
    {
        if (std::chrono::steady_clock::now() >= until)
        {
            say(stderr, "cm: the supervisor (pid {}) still runs {} s after it was told to stop", pid, deadline.count());
            return exit_refused;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }
    if (!options.json)
        say(stdout, "stopped");
    return exit_ok;
}

int run_on_service(Route const& where, std::span<const std::string> words, Options const& options)
{
    if (auto const why = unreachable(where.service, options))
    {
        say(stderr, "cm: {}", *why);
        return exit_unreachable;
    }
    auto const table = where.generic ? cm::expected<CommandTable, std::string>{CommandTable{admin::generic::commands}}
                                     : fetch_table(where.service, options);
    if (!table)
    {
        say(stderr, "cm: {}", table.error());
        return exit_unreachable;
    }
    auto const commands = table->commands();
    auto const found = find_command(commands, words);
    if (words.size() == 1 && found.command == nullptr)
    {
        // A domain alone: its commands.
        if (auto const listed = domain_commands(commands, words.front()); !listed.empty())
            put(stdout, listed);
        else
            say(stderr, "cm: {} has no '{}' command yet", admin::to_string(where.service), words.front());
        return exit_usage;
    }
    auto invocation = parse_invocation(commands, words);
    if (!invocation)
    {
        say(stderr, "cm: {}", invocation.error());
        if (found.command != nullptr)
            say(stderr, "usage: {}", usage_line(*found.command));
        return exit_usage;
    }
    auto const& command = *invocation->command;

    if (invocation->confirmation != nullptr)
    {
        std::string subject;
        for (auto const& spec : command.args)
            if (auto const* const given = spec.positional ? invocation->args.if_contains(spec.name) : nullptr)
                subject += " " + (given->is_string() ? link::printable_text(std::string_view{given->get_string()}) : json::serialize(*given));
        if (auto const agreed = read_yes(std::format("{}{}\n{}.\nThis cannot be undone. Type yes to do it: ", command_words(command), subject, command.summary)); !agreed)
        {
            say(stderr, "cm: {}", agreed.error());
            return exit_usage;
        }
        invocation->args[invocation->confirmation->name] = true;
    }
    for (auto const* spec : invocation->passwords)
    {
        auto const password = read_password(std::format("{}: ", spec->name), command.writes);
        if (!password)
        {
            say(stderr, "cm: {}", password.error());
            return exit_usage;
        }
        invocation->args[spec->name] = *password;
    }

    auto const answer = admin::ask(options.data_dir, where.service,
        admin::Request{1, std::string{command.name}, std::move(invocation->args)}, admin::command_timeout);
    if (!answer)
    {
        say(stderr, "cm: {}", answer.error());
        return exit_unreachable;
    }
    auto const& result = answer->reply.result;
    if (options.json)
        say(stdout, "{}", answer->line);
    else if (result)
        put(stdout, render(command, *result));
    else
        say(stderr, "cm: {} ({})", result.error().message, result.error().code);
    return result ? exit_ok : exit_refused;
}

} // namespace

bool is_help(std::string_view word) noexcept
{
    return word == "help" || word == "--help" || word == "-h";
}

bool is_command(std::string_view word) noexcept
{
    return is_help(word) || word == "stop" || admin::find_domain(word) != nullptr;
}

std::string usage_line(CommandSpec const& command)
{
    std::string out = "cm " + command_words(command);
    for (auto const& arg : command.args)
    {
        if (arg.type == ArgType::password || !arg.positional)
            continue;
        auto const shown = arg.type == ArgType::boolean ? std::string_view{"on|off"} : arg.name;
        out += arg.required ? std::format(" <{}>", shown) : std::format(" [{}{}]", shown, arg.rest ? "..." : "");
    }
    for (auto const& arg : command.args)
    {
        if (arg.type == ArgType::password)
            out += std::format(" [--{} [{}]]", option_name(arg.name), arg.name);
        else if (admin::is_confirmation(arg))
            out += std::format(" [--{}]", arg.name);
        else if (!arg.positional)
            out += std::format(" [--{} <{}>]", option_name(arg.name), placeholder(arg));
    }
    if (auto const* domain = admin::domain_of_command(command.name); domain != nullptr && domain->reach == Reach::named)
        out += " --service <name>";
    return out;
}

cm::expected<Route, std::string> route(std::span<const std::string> words, std::optional<Service> service)
{
    auto const* domain = words.empty() ? nullptr : admin::find_domain(words.front());
    if (domain == nullptr)
        return cm::unexpected(std::format("unknown command '{}' (cm help lists them)", joined(words, 3)));
    switch (domain->reach)
    {
    case Reach::every:
        if (!service)
            return Route{.every = true};
        return Route{.service = *service, .generic = true};
    case Reach::named:
        if (!service)
            return cm::unexpected(
                std::format("{} commands: every service has its own: which? --service {}", domain->name, service_choices));
        return Route{.service = *service, .generic = true};
    case Reach::one:
        break;
    }
    if (service && *service != domain->service)
        return cm::unexpected(std::format("{} commands are answered by {}, not {}", domain->name,
            admin::to_string(domain->service), admin::to_string(*service)));
    return Route{.service = domain->service};
}

int run(std::span<const std::string> words, Options const& options)
{
    // What comes after "--" is an argument, whatever it looks like.
    auto const end = std::ranges::find(words, "--");
    bool const wants_help = words.empty() || words.front() == "help" || (words.size() > 1 && words[1] == "help") ||
                            std::any_of(words.begin(), end, [](auto const& word) { return word == "--help" || word == "-h"; });
    if (wants_help)
    {
        std::vector<std::string> topic;
        std::ranges::copy_if(words, std::back_inserter(topic), [](auto const& word) { return !is_help(word); });
        put(stdout, help(topic, options));
        return exit_ok;
    }
    if (words.front() == "stop")
        return run_stop(words, options);
    if (words.front() == "log")
        return run_log(words, options);
    auto const where = route(words, options.service);
    if (!where)
    {
        say(stderr, "cm: {}", where.error());
        return exit_usage;
    }
    return where->every ? run_status(words, options) : run_on_service(*where, words, options);
}

} // namespace cm::cli
