// SPDX-License-Identifier: MIT
#include "social/server/SocialService.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <array>
#include <chrono>
#include <optional>
#include <thread>
#include <utility>

namespace cm::social
{

namespace asio = boost::asio;
namespace json = boost::json;
using namespace std::chrono_literals;

namespace
{

constexpr auto table = admin::with_generic_commands(std::array<admin::CommandSpec, 0>{});

} // namespace

struct SocialService::Impl
{
    explicit Impl(SocialServiceOptions given) : options(std::move(given)), log(*options.log) {}
    ~Impl()
    {
        if (reader.joinable())
            reader.join();
    }
    Impl(Impl const&) = delete;
    Impl& operator=(Impl const&) = delete;

    SocialServiceOptions options;
    cm::log::Log& log;
    asio::io_context io{1};
    std::unique_ptr<Social> social;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api;
    asio::steady_timer beat_timer{io};
    asio::steady_timer look_timer{io};
    std::thread reader;
    bool reading = false;
    using Seen = std::optional<std::filesystem::file_time_type>;
    std::optional<Seen> read_at; // the file as it was when it was read
    supervise::Watchdog::Watch watch;
    bool stopping = false;

    [[nodiscard]] cm::expected<void, std::string> open()
    {
        dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::social), table);
        admin::add_status_command(*dispatcher,
            {.db = nullptr, .schema = {}, .service_part = [this]() -> cm::expected<json::object, admin::ApiError> {
                 auto out = options.program_status ? options.program_status() : json::object{};
                 if (social)
                     for (auto& [key, value] : social->status())
                         out[key] = value;
                 return out;
             }});
        api = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
        if (auto const listening = api->listen(admin::socket_path(options.data_dir, admin::Service::social)); !listening)
            return cm::unexpected(listening.error());
        auto opened = Social::open(io, log, options.social);
        if (!opened)
            return cm::unexpected(opened.error());
        social = std::move(*opened);
        if (options.watchdog != nullptr)
            watch = options.watchdog->watch("people", 10s);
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

    // The client's data are read by a thread of their own: nobody waits for them. Made while we run, they are taken.
    void look()
    {
        if (stopping)
            return;
        std::error_code error;
        auto const time = std::filesystem::last_write_time(options.client_data / "client.db", error);
        Seen const now = error ? std::nullopt : std::optional{time};
        if (!reading && read_at != now)
        {
            read_at = now;
            reading = true;
            if (reader.joinable())
                reader.join();
            reader = std::thread{[this] {
                auto its = gamedata::Dungeons::read(options.client_data);
                asio::post(io, [this, its = std::move(its)]() mutable { take(std::move(its)); });
            }};
        }
        look_timer.expires_after(options.look_again);
        look_timer.async_wait([this](boost::system::error_code const& why) {
            if (!why)
                look();
        });
    }

    void take(cm::expected<gamedata::Dungeons, std::string> its)
    {
        reading = false;
        if (stopping)
            return;
        if (its)
            log.info("the dungeon finder of 3.3.5a: {} dungeons and raids", its->all().size());
        else
            log.info("nobody can look for a dungeon in 3.3.5a, for want of the client's data: {}", its.error());
        social->set_dungeons(its ? std::make_shared<gamedata::Dungeons const>(std::move(*its)) : nullptr);
    }

    void do_stop()
    {
        if (std::exchange(stopping, true))
            return;
        watch = {};
        beat_timer.cancel();
        look_timer.cancel();
        social->stop();
        api->stop();
    }
};

SocialService::SocialService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

SocialService::~SocialService() = default;

cm::expected<std::unique_ptr<SocialService>, std::string> SocialService::open(SocialServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<SocialService>{new SocialService(std::move(impl))};
}

void SocialService::run()
{
    m_impl->io.run();
}

void SocialService::stop()
{
    asio::post(m_impl->io, [impl = m_impl.get()] { impl->do_stop(); });
}

int run_social(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    auto const fail = [&](std::string const& why) {
        host->log().error("cannot start: {}", why);
        runtime.fail(link::NotReadyCause::failed, why);
        return 1;
    };
    auto const relay = runtime.keys().peer(link::ProcessKind::relay);
    auto const map = runtime.keys().peer(link::ProcessKind::map);
    if (!relay || !map)
        host->log().warning("the key of the {} is not known: it cannot come", relay ? "map" : "relay");
    auto const& directory = runtime.directory();
    boost::system::error_code not_an_address;
    auto const address = asio::ip::make_address(directory.social.host, not_an_address);
    if (not_an_address)
        return fail(directory.social.host + " is not an address");
    SocialServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.client_data = options.data_dir / "client";
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.program_status = [&host] { return host->status(); };
    wanted.social.listen = {address, runtime.own_port().value_or(directory.social.port)};
    wanted.social.server_key = runtime.keys().server;
    wanted.social.relay = relay.value_or(link::Fingerprint{});
    wanted.social.map = map.value_or(link::Fingerprint{});
    wanted.social.store = {.host = directory.store.host, .port = directory.store.port, .key = runtime.keys().client, .centre_key = directory.centre_key};
    wanted.social.software = std::string{centre::ServiceHost::software};
    wanted.social.transport = runtime.transport();
    auto const service = SocialService::open(std::move(wanted));
    if (!service)
        return fail(service.error());
    host->ready();
    std::thread waiter{[&] {
        static_cast<void>(runtime.wait());
        (*service)->stop();
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the social service stopped");
    return 0;
}

} // namespace cm::social
