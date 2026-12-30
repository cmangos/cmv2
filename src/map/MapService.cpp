// SPDX-License-Identifier: MIT
#include "map/MapService.h"

#include "extract/manifest/Manifest.h"
#include "map/Players.h"

#include "rules/Watch.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <array>
#include <atomic>
#include <optional>
#include <thread>
#include <utility>

namespace cm::map
{

namespace asio = boost::asio;
namespace json = boost::json;
using namespace std::chrono_literals;

namespace
{

constexpr std::string_view not_yet = "the worlds are not open yet: try again in a moment";

} // namespace

struct MapService::Impl
{
    explicit Impl(MapServiceOptions given) : options(std::move(given)), log(*options.log) {}
    ~Impl()
    {
        if (reader.joinable())
            reader.join();
    }
    Impl(Impl const&) = delete;
    Impl& operator=(Impl const&) = delete;

    MapServiceOptions options;
    cm::log::Log& log;
    asio::io_context io{1};
    std::unique_ptr<Map> map;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api;
    asio::steady_timer beat_timer{io};
    asio::steady_timer look_timer{io};
    supervise::Watchdog::Watch watch;
    std::unique_ptr<rules::Watch> rules_watch;
    std::thread reader;
    bool reading = false;
    using Seen = std::array<std::optional<std::filesystem::file_time_type>, 10>;
    std::optional<Seen> read_at; // the files as they were when they were read
    bool stopping = false;

    [[nodiscard]] cm::expected<void, std::string> open()
    {
        dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::map), map_commands());
        admin::add_status_command(*dispatcher,
            {.db = nullptr, .schema = {}, .service_part = [this]() -> cm::expected<json::object, admin::ApiError> {
                 auto out = options.program_status ? options.program_status() : json::object{};
                 if (map)
                     for (auto& [key, value] : map->status())
                         out[key] = value;
                 return out;
             }});
        dispatcher->add("player.list", [this](admin::Args const& args, admin::Caller const&) -> admin::Result {
            return map ? map->players(args) : cm::unexpected(admin::make_error(admin::code::unavailable, std::string{not_yet}));
        });
        dispatcher->add("player.kick", [this](admin::Args const& args, admin::Caller const& caller) -> admin::Result {
            auto done = map ? map->kick(args) : cm::unexpected(admin::make_error(admin::code::unavailable, std::string{not_yet}));
            if (done)
                log.info("command of {}: player.kick {}: {} is disconnected", caller.name, link::printable_text(args.required_text("character")),
                    std::string_view{done->at("name").as_string()});
            return done;
        });
        api = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
        if (auto const listening = api->listen(admin::socket_path(options.data_dir, admin::Service::map)); !listening)
            return cm::unexpected(listening.error());
        // The first time, before anyone comes: what a character is made of must be known.
        auto first = Tables::read(options.client_data, options.start_stats, options.items);
        read_at = files();
        auto opened = Map::open(io, log, std::move(first), options.map);
        if (!opened)
            return cm::unexpected(opened.error());
        map = std::move(*opened);
        rules_watch = std::make_unique<rules::Watch>(options.data_dir / rules::file_name, 1s,
            rules::Watch::Handlers{.on_changes = [this](std::vector<rules::Change> changes) {
                                       asio::post(io, [this, changes = std::move(changes)]() mutable {
                                           if (stopping)
                                               return;
                                           log.info("the rules of the game: {} changes of the original", changes.size());
                                           map->set_rules(std::move(changes));
                                       });
                                   },
                .on_trouble = [this](std::string const& why) { log.warning("the rules of the game cannot be read, those known hold: {}", why); }});
        if (options.watchdog != nullptr)
            watch = options.watchdog->watch("worlds", 10s);
        asio::post(io, [this] {
            beat();
            look();
        });
        return {};
    }

    void beat()
    {
        if (stopping)
            return;
        watch.pet();
        beat_timer.expires_after(1s);
        beat_timer.async_wait([this](boost::system::error_code const& error) {
            if (!error)
                beat();
        });
    }

    [[nodiscard]] Seen files() const
    {
        auto const at = [](std::filesystem::path const& file) {
            std::error_code error;
            auto const time = std::filesystem::last_write_time(file, error);
            return error ? std::nullopt : std::optional{time};
        };
        auto const items = [&](link::Expansion version) { return at(item_file(options.items, version)); };
        auto const terrain = [&](link::Expansion version) { return at(extract::manifest_path(options.client_data, version, extract::parts::terrain)); };
        return {at(options.client_data / "client.db"), at(options.start_stats), items(link::Expansion::classic), items(link::Expansion::tbc), items(link::Expansion::wotlk),
            at(options.client_data / graveyards_file), at(options.client_data / spell_masks_file),
            terrain(link::Expansion::classic), terrain(link::Expansion::tbc), terrain(link::Expansion::wotlk)};
    }

    // Made while we run, they are taken: who comes next has them.
    void look()
    {
        if (stopping)
            return;
        if (auto const now = files(); !reading && read_at != now)
        {
            read_at = now;
            reading = true;
            if (reader.joinable())
                reader.join();
            reader = std::thread{[this] {
                auto tables = Tables::read(options.client_data, options.start_stats, options.items);
                asio::post(io, [this, tables = std::move(tables)] {
                    reading = false;
                    if (!stopping)
                        map->set_tables(tables);
                });
            }};
        }
        look_timer.expires_after(options.look_again);
        look_timer.async_wait([this](boost::system::error_code const& error) {
            if (!error)
                look();
        });
    }

    void do_stop(std::chrono::milliseconds within)
    {
        if (std::exchange(stopping, true))
            return;
        watch = {};
        beat_timer.cancel();
        look_timer.cancel();
        rules_watch.reset();
        map->stop(within, [this] { api->stop(); });
    }
};

MapService::MapService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

MapService::~MapService() = default;

cm::expected<std::unique_ptr<MapService>, std::string> MapService::open(MapServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<MapService>{new MapService(std::move(impl))};
}

void MapService::run()
{
    m_impl->io.run();
}

void MapService::stop(std::chrono::milliseconds within)
{
    asio::post(m_impl->io, [impl = m_impl.get(), within] { impl->do_stop(within); });
}

int run_map(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    auto const relay = runtime.keys().peer(link::ProcessKind::relay);
    if (!relay)
        host->log().warning("the key of the relay is not known: it cannot come");
    auto const& directory = runtime.directory();
    MapServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.client_data = options.data_dir / "client";
    wanted.start_stats = cm::paths::executable_dir() / "tables" / "start_stats.txt";
    wanted.items = options.data_dir / "items";
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.program_status = [&host] { return host->status(); };
    wanted.map.login = {directory.login.host, directory.login.port};
    wanted.map.social = {directory.social.host, directory.social.port};
    wanted.map.key = runtime.keys().client;
    wanted.map.server_key = runtime.keys().server;
    wanted.map.relay = relay.value_or(link::Fingerprint{});
    wanted.map.store.host = directory.store.host;
    wanted.map.store.port = directory.store.port;
    wanted.map.store.centre_key = directory.centre_key;
    wanted.map.store.software = std::string{centre::ServiceHost::software};
    wanted.map.store.transport = runtime.transport();
    auto const service = MapService::open(std::move(wanted));
    if (!service)
    {
        host->log().error("cannot start: {}", service.error());
        runtime.fail(link::NotReadyCause::failed, service.error());
        return 1;
    }
    host->ready();
    std::thread waiter{[&] {
        auto const stop = runtime.wait();
        (*service)->stop(stop.grace / 4 * 3); // the rest is to end
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the map stopped");
    return 0;
}

} // namespace cm::map
