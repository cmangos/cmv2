// SPDX-License-Identifier: MIT
#include "Run.h"

#include "Centre.h"
#include "CloseWatch.h"
#include "Commands.h"
#include "Database.h"
#include "Notify.h"
#include "SelfWatch.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Services.h>
#include <cm/admin/Socket.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/supervise/LogOrders.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>

#include <chrono>
#include <csignal>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace cm::centre
{

namespace asio = boost::asio;
using cm::log::Level;

namespace
{

constexpr std::string_view software = "cm " CM_VERSION;

// The lines of the services, on the screen only: each one has its own file.
class ServiceLines
{
public:
    ServiceLines(cm::log::Log& log, cm::log::Output screen) : m_log(log), m_screen(std::move(screen))
    {
        for (auto const service : admin::all_services)
        {
            auto const name = std::string{admin::to_string(service)};
            m_channels.emplace(name, log.channel(name, name + ": ", true));
        }
    }

    // The names of the channels, and the main one: what the screen shows.
    [[nodiscard]] static std::vector<std::string> shown()
    {
        std::vector<std::string> names{""};
        for (auto const service : admin::all_services)
            names.emplace_back(admin::to_string(service));
        return names;
    }

    void follow(Centre& centre, Level level)
    {
        if (m_console)
            centre.unfollow_logs(*m_console);
        m_console = centre.follow_logs({admin::Service::store, admin::Service::login, admin::Service::social,
                                             admin::Service::map, admin::Service::relay, admin::Service::web}, level,
            [this](supervise::LogEvent const& event) {
                show(event);
                return true;
            });
    }

private:
    void show(supervise::LogEvent const& event) const
    {
        auto const channel = m_channels.find(event.process);
        if (event.kind != supervise::LogEvent::Kind::lines || channel == m_channels.end())
            return; // that it came or went: the supervisor says it already
        if (event.lost > 0)
            m_log.write(channel->second, Level::warning, std::format("{} lines are missing here", event.lost));
        for (auto const& line : event.lines)
            m_log.write(channel->second, supervise::log_level(line.level).value_or(Level::info), link::printable_text(line.text));
    }

    cm::log::Log& m_log;
    cm::log::Output m_screen;
    std::map<std::string, cm::log::Channel, std::less<>> m_channels;
    std::optional<supervise::LogFollowers::ConsoleId> m_console;
};

void add_signals(asio::signal_set& signals)
{
#ifdef _WIN32
    signals.add(SIGBREAK);
#else
    static_cast<void>(std::signal(SIGPIPE, SIG_IGN));
    // The terminal that closes; unless who started us wants us to outlive it (nohup).
    struct sigaction hangup{};
    if (::sigaction(SIGHUP, nullptr, &hangup) == 0 && hangup.sa_handler != SIG_IGN)
        signals.add(SIGHUP);
#endif
}

} // namespace

int run_centre(RunOptions const& options)
{
    Notify const notify; // takes $NOTIFY_SOCKET out of the environment before any service is launched
    asio::io_context io{1};
    std::shared_ptr<Centre> centre;
    // Before the log: it is written to the end when the system may end us.
    CloseWatch const close_watch{[&io, &centre] {
                                     asio::post(io, [&io, &centre] {
                                         if (centre)
                                             (void)centre->shutdown([&io] { io.stop(); });
                                         else
                                             io.stop();
                                     });
                                 },
        [&io, &centre] {
            asio::post(io, [&centre] {
                if (centre)
                    centre->hurry();
            });
        }};
    cm::log::Log log;
    auto const screen = log.add_screen({.channels = ServiceLines::shown()});
    auto const fail = [&log](std::string const& message) {
        log.error("cannot start: {}", message);
        return 1;
    };

    auto const& dir = options.data_dir;
    if (auto const made = cm::paths::make_private_dir(dir); !made)
        return fail(made.error());
    // A second one on this data directory is refused before it touches anything (and again when it opens the socket).
    auto const socket = admin::socket_path(dir, admin::Service::supervisor);
    if (admin::probe_socket(socket) == admin::SocketState::answers)
        return fail(std::format("cm already runs with the data directory {} (cm status, cm stop)", cm::paths::to_utf8(dir)));
    auto db = CentreDb::open(dir, CM_VERSION);
    if (!db)
        return fail(db.error());
    auto& settings = (*db)->settings();
    if (!options.log_dir.empty())
    {
        auto const wanted = cm::paths::to_utf8(options.log_dir);
        if (settings.text(setting::log_dir) != wanted)
            if (auto const set = settings.set((*db)->db(), setting::log_dir.key, wanted, unix_now()); !set)
                return fail(std::format("--logs: supervisor.db: {}", store::describe(set.error())));
    }
    auto const level = [&settings] { return cm::log::parse_level(settings.text(setting::log_level)).value_or(Level::info); };
    std::vector<cm::log::Output> outputs{screen};
    auto const log_dir = (dir / cm::paths::from_utf8(settings.text(setting::log_dir))).lexically_normal();
    std::string why;
    if (auto const made = cm::paths::make_private_dir(log_dir); !made)
        return fail(made.error());
    if (auto const file = log.add_file({.path = log_dir / "supervisor.log", .level = level(), .rotation = cm::log::BySize{}, .private_file = true}, &why))
        outputs.push_back(*file);
    else
        log.warning("no log file: {}", why);
    for (auto const& key : settings.unknown_keys())
        log.warning("setting {} is unknown to this version: ignored", key);

    // From here on, a thread of its own writes supervisor.db: the one that supervises waits for no disk.
    if (auto const writes = (*db)->start_writer(io.get_executor(), log); !writes)
        return fail(writes.error());
    SelfWatch const self_watch{io, log, std::chrono::seconds{10}};
    ServiceLines lines{log, screen};

    auto const over = [&io] { io.stop(); };
    admin::Dispatcher dispatcher{admin::to_string(admin::Service::supervisor), centre_commands()};
    add_commands(dispatcher, CommandContext{**db, [&centre] { return centre; }, over, [&](Level now) {
                                                if (!centre)
                                                    return;
                                                centre->set_log_level(now);
                                                lines.follow(*centre, now);
                                            }, &io});
    admin::ApiServer api{io, dispatcher, log};
    if (auto const listening = api.listen(socket); !listening)
        return fail(listening.error());

    CentreOptions centre_options;
    centre_options.data_dir = dir;
    centre_options.program = options.program;
    centre_options.software = software;
    centre_options.log = &log;
    centre_options.outputs = outputs;
    centre_options.log_level = level();
    centre_options.notify = &notify;
    auto created = Centre::create(io.get_executor(), **db, std::move(centre_options));
    if (!created)
        return fail(created.error());

    // From here on, whatever asks us to end stops the whole centre: nothing is left behind.
    asio::signal_set signals{io, SIGINT, SIGTERM};
    add_signals(signals);
    std::function<void()> const wait_for_signal = [&] {
        signals.async_wait([&](boost::system::error_code const& error, int signal) {
            if (error)
                return;
            auto const* const name = signal == SIGINT ? "Ctrl-C" : signal == SIGTERM ? "asked to end" : "the terminal closed";
            if (centre->shutting_down())
                log.info("{}: already stopping, the services have a little time to finish", name);
            else
            {
                log.info("{}: the whole centre stops", name);
                (void)centre->shutdown(over);
            }
            wait_for_signal();
        });
    };
    centre = *created;
    wait_for_signal();
    if (auto const started = centre->start(); !started)
    {
        centre->detach();
        return fail(started.error());
    }
    lines.follow(*centre, level());

    log.info("{} (data: {}); Ctrl-C or `cm stop` stops everything", software, cm::paths::to_utf8(dir));
    if (notify.active())
        notify.ready("supervising");
    io.run();
    signals.cancel();
    api.stop();
    centre->detach();
    (*db)->stop_writer();
    log.info("stopped");
    return 0;
}

} // namespace cm::centre
