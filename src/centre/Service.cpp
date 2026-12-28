// SPDX-License-Identifier: MIT
#include "Service.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace cm::centre
{

namespace asio = boost::asio;
namespace json = boost::json;
using namespace std::chrono_literals;

namespace
{

constexpr std::string_view software = "cm " CM_VERSION;
constexpr auto table = admin::with_generic_commands(std::array<admin::CommandSpec, 0>{});

} // namespace

int run_service(ServiceOptions const& options)
{
    auto const name = std::string{link::to_string(options.kind)};
    auto const service = admin::parse_service(name);
    auto const started = std::chrono::steady_clock::now();
    cm::log::Log log;
    // Supervised, the screen is a file beside the logs, for what comes before the log or outside it; its supervisor shows the rest.
    auto const screen = log.add_screen({.level = options.supervised ? cm::log::Level::error : cm::log::Level::info});
    if (!service)
    {
        log.error("{} is not a service of the centre", name);
        return 2;
    }

    supervise::ServiceRuntime::Options wanted;
    wanted.kind = options.kind;
    wanted.data_dir = options.data_dir;
    wanted.supervised = options.supervised;
    wanted.software = software;
    wanted.log = &log;
    // Its file is where the runtime says: made below, at the level the orders change.
    auto opened = supervise::ServiceRuntime::open(std::move(wanted));
    if (!opened)
    {
        log.error("cannot start: {}", opened.error());
        return 1;
    }
    auto& runtime = **opened;
    auto const& log_dir = runtime.storage().log_dir;
    std::string why;
    if (auto const made = cm::paths::make_private_dir(log_dir); !made)
        log.warning("no log file: {}", made.error());
    else if (auto const file = log.add_file({.path = log_dir / (name + ".log"), .rotation = cm::log::BySize{}, .private_file = true}, &why))
        runtime.set_log_outputs(options.supervised ? std::vector{*file} : std::vector{screen, *file});
    else
        log.warning("no log file: {}", why);
    for (auto const& note : runtime.keys().notes)
        log.info("{}", note);

    asio::io_context io{1};
    admin::Dispatcher dispatcher{name, table};
    admin::add_status_command(dispatcher,
        {.db = nullptr, .schema = {}, .service_part = [&]() -> cm::expected<json::object, admin::ApiError> {
             auto const memory = supervise::platform::resident_memory(supervise::platform::own_pid());
             return json::object{{"version", software}, {"pid", std::int64_t{supervise::platform::own_pid()}},
                 {"uptime", std::int64_t{std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count()}},
                 {"memory_kb", static_cast<std::int64_t>(memory.value_or(0) / 1024)},
                 {"state", link::to_string(runtime.state())}, {"supervised", runtime.supervised()}, {"connected", runtime.connected()},
                 {"link", !runtime.connected() ? "none" : runtime.link_stats().local ? "local" : "network"}};
         }});
    admin::ApiServer api{io, dispatcher, log};
    if (auto const listening = api.listen(admin::socket_path(options.data_dir, *service)); !listening)
    {
        runtime.fail(link::NotReadyCause::failed, listening.error());
        return 1;
    }
    // The thread that answers: watched, so that a stuck one is known.
    auto watch = runtime.watchdog().watch("commands", 10s);
    asio::steady_timer beat{io};
    std::function<void()> const pet = [&] {
        watch.pet();
        beat.expires_after(1s);
        beat.async_wait([&](boost::system::error_code const& error) {
            if (!error)
                pet();
        });
    };
    pet();
    std::thread answers{[&io] { io.run(); }};

    log.info("the {} service is ready, pid {}", name, supervise::platform::own_pid());
    runtime.ready();
    static_cast<void>(runtime.wait());
    asio::post(io, [&] {
        beat.cancel();
        api.stop();
    });
    answers.join();
    log.info("the {} service stopped", name);
    return 0;
}

} // namespace cm::centre
