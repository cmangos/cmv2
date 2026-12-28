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

constexpr auto table = admin::with_generic_commands(std::array<admin::CommandSpec, 0>{});

} // namespace

std::unique_ptr<ServiceHost> ServiceHost::open(ServiceOptions const& options)
{
    std::unique_ptr<ServiceHost> host{new ServiceHost};
    auto& log = host->m_log;
    auto const& name = host->m_name = std::string{link::to_string(options.kind)};
    // Supervised, the screen is a file beside the logs, for what comes before the log or outside it; its supervisor shows the rest.
    auto const screen = log.add_screen({.level = options.supervised ? cm::log::Level::error : cm::log::Level::info});
    if (!admin::parse_service(name))
    {
        log.error("{} is not a service of the centre", name);
        return nullptr;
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
        return nullptr;
    }
    host->m_runtime = std::move(*opened);
    auto& runtime = *host->m_runtime;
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
    return host;
}

json::object ServiceHost::status() const
{
    auto const memory = supervise::platform::resident_memory(supervise::platform::own_pid());
    auto const uptime = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - m_started).count();
    return json::object{{"version", software}, {"pid", std::int64_t{supervise::platform::own_pid()}}, {"uptime", std::int64_t{uptime}},
        {"memory_kb", static_cast<std::int64_t>(memory.value_or(0) / 1024)}, {"state", link::to_string(m_runtime->state())},
        {"supervised", m_runtime->supervised()}, {"connected", m_runtime->connected()},
        {"link", !m_runtime->connected() ? "none" : m_runtime->link_stats().local ? "local" : "network"}};
}

void ServiceHost::ready()
{
    m_log.info("the {} service is ready, pid {}", m_name, supervise::platform::own_pid());
    m_runtime->ready();
}

int run_service(ServiceOptions const& options)
{
    auto const host = ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    std::string const name{link::to_string(options.kind)};
    asio::io_context io{1};
    admin::Dispatcher dispatcher{name, table};
    admin::add_status_command(dispatcher,
        {.db = nullptr, .schema = {}, .service_part = [&]() -> cm::expected<json::object, admin::ApiError> { return host->status(); }});
    admin::ApiServer api{io, dispatcher, host->log()};
    auto const service = admin::parse_service(name);
    if (!service)
        return 1; // not one of the services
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

    host->ready();
    static_cast<void>(runtime.wait());
    asio::post(io, [&] {
        beat.cancel();
        api.stop();
    });
    answers.join();
    host->log().info("the {} service stopped", name);
    return 0;
}

} // namespace cm::centre
