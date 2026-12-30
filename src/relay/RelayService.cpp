// SPDX-License-Identifier: MIT
#include "relay/RelayService.h"

#include "rules/Watch.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <array>
#include <atomic>
#include <optional>
#include <thread>
#include <utility>

namespace cm::relay
{

namespace asio = boost::asio;
namespace json = boost::json;
using namespace std::chrono_literals;

namespace
{

constexpr std::array packets_start_args{admin::ArgSpec{.name = "account", .type = admin::ArgType::text, .help = "this account alone; else all", .positional = true},
    admin::ArgSpec{.name = "for", .type = admin::ArgType::duration, .help = "for how long: 1h when it is not said, 7d at most"}};
constexpr std::array<admin::CommandSpec, 3> own{{
    {"packets.start", "write what the clients send and are sent, what players whisper too: a .pkt file for each session, in <data>/packets", packets_start_args, true},
    {"packets.stop", "write no more packets", {}, true},
    {"packets.status", "whether packets are written, and to which files", {}, false},
}};
constexpr auto table = admin::with_generic_commands(own);
constexpr std::chrono::seconds packets_usual = 1h;
constexpr std::chrono::seconds packets_most = 7 * 24h;

} // namespace

struct RelayService::Impl
{
    explicit Impl(RelayServiceOptions given) : options(std::move(given)), log(*options.log) {}
    ~Impl()
    {
        if (reader.joinable())
            reader.join();
    }
    Impl(Impl const&) = delete;
    Impl& operator=(Impl const&) = delete;

    RelayServiceOptions options;
    cm::log::Log& log;
    asio::io_context io{1};
    std::unique_ptr<Relay> relay;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api;
    asio::steady_timer beat_timer{io};
    asio::steady_timer look_timer{io};
    supervise::Watchdog::Watch watch;
    std::thread reader;
    bool reading = false;
    using Seen = std::array<std::optional<std::filesystem::file_time_type>, 1>;
    std::optional<Seen> read_at; // the files as they were when they were read
    std::atomic<bool> stopping{false};
    std::vector<rules::Change> changes; // of the rules of the game
    std::shared_ptr<Creation> creations;
    std::unique_ptr<rules::Watch> rules_watch;

    [[nodiscard]] cm::expected<void, std::string> open()
    {
        auto opened = Relay::open(io, log, options.relay);
        if (!opened)
            return cm::unexpected(opened.error());
        relay = std::move(*opened);
        rules_watch = std::make_unique<rules::Watch>(options.data_dir / rules::file_name, 1s,
            rules::Watch::Handlers{.on_changes = [this](std::vector<rules::Change> read) {
                                       asio::post(io, [this, read = std::move(read)]() mutable {
                                           changes = std::move(read);
                                           if (creations)
                                               creations->set_rules(changes);
                                       });
                                   },
                .on_trouble = [this](std::string const& why) { log.warning("the rules of the game cannot be read, those known hold: {}", why); }});
        dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::relay), table);
        admin::add_status_command(*dispatcher,
            {.db = nullptr, .schema = {}, .service_part = [this]() -> cm::expected<json::object, admin::ApiError> {
                 auto out = options.program_status ? options.program_status() : json::object{};
                 for (auto& [key, value] : relay->status())
                     out[key] = value;
                 return out;
             }});
        dispatcher->add("packets.start", [this](admin::Args const& args, admin::Caller const&) -> admin::Result {
            auto lasts = packets_usual;
            if (args.has("for"))
            {
                auto const asked = args.duration("for");
                if (!asked.seconds || *asked.seconds > packets_most.count())
                    return cm::unexpected(admin::ApiError{"invalid_argument", "for: 7d at most"});
                lasts = std::chrono::seconds{*asked.seconds};
            }
            // The accounts are in capitals here, as their clients say them.
            std::string account{args.text("account").value_or("")};
            for (auto& c : account)
                c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
            if (auto const started = relay->packets().start(std::move(account), lasts); !started)
                return cm::unexpected(admin::ApiError{"unavailable", started.error()});
            return relay->packets().status();
        });
        dispatcher->add("packets.stop", [this](admin::Args const&, admin::Caller const&) -> admin::Result {
            relay->packets().stop();
            return relay->packets().status();
        });
        dispatcher->add("packets.status", [this](admin::Args const&, admin::Caller const&) -> admin::Result { return relay->packets().status(); });
        api = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
        if (auto const listening = api->listen(admin::socket_path(options.data_dir, admin::Service::relay)); !listening)
            return cm::unexpected(listening.error());
        if (options.watchdog != nullptr)
            watch = options.watchdog->watch("players", 10s);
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

    // The client's data are read by a thread of their own: the players do not wait for them. Made while we run, they are taken.
    void look()
    {
        if (stopping)
            return;
        auto const at = [](std::filesystem::path const& file) {
            std::error_code error;
            auto const time = std::filesystem::last_write_time(file, error);
            return error ? std::nullopt : std::optional{time};
        };
        Seen const now{at(options.client_data / "client.db")};
        if (!reading && read_at != now)
        {
            read_at = now;
            reading = true;
            if (reader.joinable())
                reader.join();
            reader = std::thread{[this] {
                auto creation = Creation::read(options.client_data);
                auto names = std::make_shared<ChannelNames>();
                for (std::size_t i = 0; i < names->size(); ++i) // what lacks is said by the creation already
                    if (auto its = gamedata::GameChannels::read(options.client_data, static_cast<link::Expansion>(i)))
                        names->at(i) = std::move(*its);
                auto zones = std::make_shared<AllZoneNames>();
                for (std::size_t i = 0; i < zones->size(); ++i)
                    if (auto its = ZoneNames::read(options.client_data, static_cast<link::Expansion>(i)))
                        zones->at(i) = std::move(*its);
                asio::post(io, [this, creation = std::move(creation), names = std::move(names), zones = std::move(zones)] { take(creation, names, zones); });
            }};
        }
        look_timer.expires_after(options.look_again);
        look_timer.async_wait([this](boost::system::error_code const& error) {
            if (!error)
                look();
        });
    }

    void take(std::shared_ptr<Creation> const& creation, std::shared_ptr<ChannelNames const> const& names,
        std::shared_ptr<AllZoneNames const> const& zones)
    {
        reading = false;
        if (stopping)
            return;
        creations = creation;
        creations->set_rules(changes);
        relay->set_creation(creation);
        relay->set_channels(names);
        relay->set_zones(zones);
    }

    void do_stop()
    {
        if (stopping.exchange(true))
            return;
        rules_watch.reset();
        relay->stop();
        api->stop();
        beat_timer.cancel();
        look_timer.cancel();
        watch = {};
    }
};

RelayService::RelayService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

RelayService::~RelayService() = default;

cm::expected<std::unique_ptr<RelayService>, std::string> RelayService::open(RelayServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<RelayService>{new RelayService(std::move(impl))};
}

void RelayService::run()
{
    m_impl->io.run();
}

void RelayService::stop()
{
    asio::post(m_impl->io, [impl = m_impl.get()] { impl->do_stop(); });
}

int run_relay(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    static_cast<void>(supervise::platform::raise_open_files()); // one for each player
    RelayServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.client_data = options.data_dir / "client";
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.program_status = [&host] { return host->status(); };
    wanted.relay = RelayOptions{.login = {runtime.directory().login.host, runtime.directory().login.port},
        .store = {runtime.directory().store.host, runtime.directory().store.port},
        .social = {runtime.directory().social.host, runtime.directory().social.port},
        .key = runtime.keys().client,
        .centre_key = runtime.directory().centre_key,
        .software = std::string{centre::ServiceHost::software},
        .transport = runtime.transport(),
        .on_ports = [&runtime](std::string const& why_not) {
            if (why_not.empty())
                runtime.ready();
            else
                runtime.not_ready(link::NotReadyCause::failed, why_not);
        },
        .packets = options.data_dir / "packets"};
    auto const service = RelayService::open(std::move(wanted));
    if (!service)
    {
        host->log().error("cannot start: {}", service.error());
        runtime.fail(link::NotReadyCause::failed, service.error());
        return 1;
    }
    host->ready(); // its ports are opened once the login service says them
    std::thread waiter{[&] {
        static_cast<void>(runtime.wait());
        (*service)->stop();
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the relay stopped");
    return 0;
}

} // namespace cm::relay
