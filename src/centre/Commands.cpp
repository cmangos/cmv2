// SPDX-License-Identifier: MIT
#include "Commands.h"

#include <cm/admin/Generic.h>
#include <cm/admin/Later.h>
#include <cm/supervise/LogFollowers.h>
#include <cm/supervise/LogOrders.h>

#include <array>
#include <vector>

namespace cm::centre
{

namespace json = boost::json;
using admin::ArgSpec;
using admin::ArgType;
using admin::CommandSpec;

namespace
{

// The choice's value is the service's ProcessKind.
constexpr std::array<admin::Choice, 6> service_choices{{
    {"login", static_cast<std::int64_t>(link::ProcessKind::login)},
    {"store", static_cast<std::int64_t>(link::ProcessKind::store)},
    {"social", static_cast<std::int64_t>(link::ProcessKind::social)},
    {"web", static_cast<std::int64_t>(link::ProcessKind::web)},
    {"relay", static_cast<std::int64_t>(link::ProcessKind::relay)},
    {"map", static_cast<std::int64_t>(link::ProcessKind::map)},
}};

constexpr ArgSpec service_arg{.name = "service",
                              .type = ArgType::choice,
                              .help = "the service: login, store, social, web, relay or map",
                              .required = true,
                              .positional = true,
                              .choices = service_choices};
constexpr std::array service_args{service_arg};
constexpr std::array database_args{
    service_arg,
    ArgSpec{.name = "location",
            .type = ArgType::text,
            .help = "a file (relative to the data directory, or absolute), mysql://user@host:port/name, or postgresql://... (?tls=verify or "
                    "?ca=<file.pem> at the end: the server must prove who it is)",
            .positional = true,
            .max_length = 1024},
    ArgSpec{.name = "password", .type = ArgType::password, .help = "of the account on the server", .max_length = 256},
};

// The levels of a log level order (): the choice's value is link::LogLevel's.
constexpr std::array<admin::Choice, 7> level_choices{{
    {"configured", static_cast<std::int64_t>(link::LogLevel::configured)},
    {"error", static_cast<std::int64_t>(link::LogLevel::error)},
    {"warning", static_cast<std::int64_t>(link::LogLevel::warning)},
    {"info", static_cast<std::int64_t>(link::LogLevel::info)},
    {"basic", static_cast<std::int64_t>(link::LogLevel::basic)},
    {"detail", static_cast<std::int64_t>(link::LogLevel::detail)},
    {"debug", static_cast<std::int64_t>(link::LogLevel::debug)},
}};
// Which of the centre's processes: the choice's value is admin::Service's.
constexpr std::array<admin::Choice, 7> process_choices{{
    {"supervisor", static_cast<std::int64_t>(admin::Service::supervisor)},
    {"login", static_cast<std::int64_t>(admin::Service::login)},
    {"store", static_cast<std::int64_t>(admin::Service::store)},
    {"social", static_cast<std::int64_t>(admin::Service::social)},
    {"web", static_cast<std::int64_t>(admin::Service::web)},
    {"relay", static_cast<std::int64_t>(admin::Service::relay)},
    {"map", static_cast<std::int64_t>(admin::Service::map)},
}};
constexpr ArgSpec process_arg{.name = "process",
                              .type = ArgType::choice,
                              .help = "supervisor, login, store, social, web, relay or map (none: all of them)",
                              .max = 6,
                              .choices = process_choices};
constexpr std::array log_level_args{
    ArgSpec{.name = "level",
            .type = ArgType::choice,
            .help = "error, warning, info, basic, detail, debug; configured: back to the configured level",
            .required = true,
            .positional = true,
            .choices = level_choices},
    ArgSpec{.name = "seconds",
            .type = ArgType::integer,
            .help = "how long, then back to the configured level by itself; 0: until the next order or a restart "
                    "(none: each process decides, 600 for a level above its configured one, else kept)",
            .min = 0,
            .max = link::max_log_order_s},
    process_arg,
};
constexpr std::array log_status_args{process_arg};
// The levels a console follows: the choice's value is link::LogLevel's.
constexpr std::array<admin::Choice, 6> follow_choices{{
    {"error", static_cast<std::int64_t>(link::LogLevel::error)},
    {"warning", static_cast<std::int64_t>(link::LogLevel::warning)},
    {"info", static_cast<std::int64_t>(link::LogLevel::info)},
    {"basic", static_cast<std::int64_t>(link::LogLevel::basic)},
    {"detail", static_cast<std::int64_t>(link::LogLevel::detail)},
    {"debug", static_cast<std::int64_t>(link::LogLevel::debug)},
}};
constexpr std::array log_follow_args{
    ArgSpec{.name = "level",
            .type = ArgType::choice,
            .help = "the least important lines shown: error, warning, info (none: info), basic, detail, debug; what the "
                    "process writes elsewhere does not change",
            .choices = follow_choices},
    process_arg,
};

constexpr std::array<CommandSpec, 11> own{{
    {"service.list", "the services of the centre: state, pid, memory, failures, held", {}, false},
    {"service.start", "start a service (and stop holding it stopped)", service_args, true},
    {"service.stop", "stop a service (it drains, then ends); it stays stopped until service start", service_args,
     true},
    {"service.restart", "stop a service, then start it again; the others are not touched", service_args, true},
    {"service.shutdown", "stop every service in order (relay, map, social, login, store, web), then the supervisor (cm stop)", {}, true},
    {"service.resume", "after the store fell too often (the centre halted): start the whole centre again", {}, true},
    {"service.storage", "where each service keeps its database, and the directory of the logs (log.dir)", {}, false},
    {"service.database", "where a service keeps its database, from its next start (the file is moved by hand)",
     database_args, true},
    {"log.level", "the log level of the supervisor and its services, changed at once, back by itself after its time",
     log_level_args, true},
    {"log.status", "the log level of the supervisor and its services: configured, effective, time left", log_status_args,
     false},
    {"log.follow", "a subscription (op sub): the lines of the supervisor and its services as they are logged, events \"log\"",
     log_follow_args, false},
}};

constexpr auto table = admin::with_generic_commands(own);

link::ProcessKind kind_of(admin::Args const& args)
{
    return static_cast<link::ProcessKind>(args.required_integer("service"));
}

admin::Result not_running()
{
    return cm::unexpected(admin::make_error(admin::code::unavailable, "the supervisor is starting"));
}

} // namespace

std::span<const admin::CommandSpec> centre_commands()
{
    return table;
}

void add_commands(admin::Dispatcher& dispatcher, CommandContext context)
{
    auto const shared = std::make_shared<CommandContext>(std::move(context));
    auto with_centre = [shared](auto&& body) {
        return [shared, body](admin::Args const& args, admin::Caller const&) -> admin::Result {
            auto const centre = shared->centre ? shared->centre() : nullptr;
            if (!centre)
                return not_running();
            return body(*centre, args);
        };
    };
    // Answered once it is written, or that the disk did not answer in time.
    auto with_answer = [shared](auto&& body) {
        return [shared, body](admin::Args const& args, admin::Caller const&, admin::Dispatcher::Done done) {
            auto const centre = shared->centre ? shared->centre() : nullptr;
            if (!centre)
                return done(not_running());
            if (shared->io == nullptr)
                return body(*centre, args, std::move(done));
            auto const later = admin::Later::start(*shared->io, std::move(done), "supervisor.db");
            body(*centre, args, [later](admin::Result result) { later->answer(std::move(result)); });
        };
    };
    dispatcher.add("service.list", with_centre([](Centre& centre, admin::Args const&) { return centre.list(); }));
    dispatcher.add_async("service.start", with_answer([](Centre& centre, admin::Args const& args, Centre::Answer answer) {
                             centre.start_service(kind_of(args), std::move(answer));
                         }));
    dispatcher.add_async("service.stop", with_answer([](Centre& centre, admin::Args const& args, Centre::Answer answer) {
                             centre.stop_service(kind_of(args), std::move(answer));
                         }));
    dispatcher.add_async("service.restart", with_answer([](Centre& centre, admin::Args const& args, Centre::Answer answer) {
                             centre.restart_service(kind_of(args), std::move(answer));
                         }));
    dispatcher.add_async("service.resume", with_answer([](Centre& centre, admin::Args const&, Centre::Answer answer) {
                             centre.resume(std::move(answer));
                         }));
    dispatcher.add("service.storage", with_centre([](Centre& centre, admin::Args const&) { return centre.storage(); }));
    dispatcher.add_async("service.database", with_answer([](Centre& centre, admin::Args const& args, Centre::Answer answer) {
                             centre.set_database(kind_of(args), args.text("location"), args.text("password"), std::move(answer));
                         }));
    dispatcher.add("service.shutdown", with_centre([shared](Centre& centre, admin::Args const&) -> admin::Result {
                       return json::value(centre.shutdown(shared->on_shutdown_done));
                   }));

    // The log domain: answered once every process told its level (each within 3 s).
    auto const log_targets = [](admin::Args const& args) {
        std::vector<admin::Service> out;
        if (auto const one = args.integer("process"))
            out.push_back(static_cast<admin::Service>(*one));
        else
            out.assign(admin::all_services.begin(), admin::all_services.end());
        return out;
    };
    auto const log_reply = [](admin::Dispatcher::Done done) {
        return [done = std::move(done)](json::array processes) {
            done(json::object{{"processes", std::move(processes)}});
        };
    };
    dispatcher.add_async("log.level", [shared, log_targets, log_reply](admin::Args const& args, admin::Caller const&,
                                                                       admin::Dispatcher::Done done) {
        auto const centre = shared->centre ? shared->centre() : nullptr;
        if (!centre)
            return done(not_running());
        link::msg::LogLevelSet order;
        order.level = static_cast<link::LogLevel>(args.required_integer("level"));
        // No time said: each process decides (a level raised comes down after 10 minutes; one lowered is kept).
        order.seconds = args.integer("seconds") ? static_cast<std::uint32_t>(*args.integer("seconds"))
                                                : link::log_order_default;
        centre->log_levels(log_targets(args), order, log_reply(std::move(done)));
    });
    dispatcher.add_async("log.status", [shared, log_targets, log_reply](admin::Args const& args, admin::Caller const&,
                                                                        admin::Dispatcher::Done done) {
        auto const centre = shared->centre ? shared->centre() : nullptr;
        if (!centre)
            return done(not_running());
        centre->log_levels(log_targets(args), std::nullopt, log_reply(std::move(done)));
    });
    // Following the lines: answered with the processes followed, then their events until the client leaves.
    dispatcher.add_subscription("log.follow", [shared, log_targets](admin::Args const& args, admin::Caller const&,
                                                                    admin::Dispatcher::Emit emit,
                                                                    admin::Dispatcher::Subscribed const& subscribed) {
        auto const centre = shared->centre ? shared->centre() : nullptr;
        if (!centre)
            return subscribed(not_running(), nullptr);
        auto const level = supervise::log_level(static_cast<link::LogLevel>(
                               args.integer("level").value_or(static_cast<std::int64_t>(link::LogLevel::info))))
                               .value_or(cm::log::Level::info);
        auto const targets = log_targets(args);
        json::array names;
        for (auto const service : targets)
            names.emplace_back(admin::to_string(service));
        // The console's place: set once it follows; `cancelled` if the client left before.
        struct Console
        {
            std::optional<supervise::LogFollowers::ConsoleId> id;
            bool cancelled = false;
        };
        auto const console = std::make_shared<Console>();
        std::weak_ptr<Centre> const weak = centre;
        subscribed(json::object{{"processes", std::move(names)}}, [weak, console] {
            console->cancelled = true;
            if (auto const self = weak.lock(); self && console->id)
                self->unfollow_logs(*console->id);
        });
        if (console->cancelled)
            return;
        console->id = centre->follow_logs(targets, level, [emit = std::move(emit)](supervise::LogEvent const& event) {
            return emit("log", supervise::log_event_json(event));
        });
    });

    admin::add_setting_commands(
        dispatcher,
        admin::SettingsContext{shared->db.db(), shared->db.settings(), &unix_now,
                               [](std::string_view key) { return key == setting::log_level.key; },
                               [shared](std::string_view key) {
                                   if (key == setting::log_level.key && shared->on_log_level)
                                       shared->on_log_level(cm::log::parse_level(shared->db.settings().text(setting::log_level))
                                                                .value_or(cm::log::Level::info));
                                   return std::vector<std::string>{};
                               },
                               {}, nullptr, [shared](admin::SettingWrite write, std::function<void(cm::expected<void, store::Error>)> done) {
                                   shared->db.ask(std::move(write), std::move(done));
                               }});
    admin::add_status_command(dispatcher,
                              admin::StatusContext{&shared->db.db(), CentreDb::schema(),
                                                   [shared]() -> cm::expected<json::object, admin::ApiError> {
                                                       auto const centre = shared->centre ? shared->centre() : nullptr;
                                                       if (!centre)
                                                           return cm::unexpected(admin::make_error(
                                                               admin::code::unavailable, "the supervisor is starting"));
                                                       return centre->status();
                                                   }});
}

} // namespace cm::centre
