// SPDX-License-Identifier: MIT
#include "vault/server/VaultService.h"

#include "vault/api/Commands.h"
#include "vault/db/Database.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Later.h>
#include <cm/admin/Services.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/store/Settings.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <optional>
#include <thread>
#include <utility>
#include <variant>

namespace cm::vault
{

namespace asio = boost::asio;
namespace json = boost::json;
using cm::log::Level;

namespace
{

constexpr std::chrono::milliseconds longest_beat{1000}; // between two signs of life of a thread

namespace setting
{
using store::SettingDef;
using store::SettingType;
constexpr std::array<std::string_view, 6> log_levels{"error", "warning", "info", "basic", "detail", "debug"};
constexpr SettingDef log_level{.key = "log.level", .type = SettingType::text, .default_value = "info",
    .description = "Least important lines written: error, warning, info, basic, detail or debug", .choices = log_levels};
constexpr SettingDef readers{.key = "database.readers", .type = SettingType::integer, .default_value = "2",
    .description = "Connections that read each database, besides the one that writes", .min = 1, .max = 32};
constexpr SettingDef per_realm{.key = "characters.per_realm", .type = SettingType::integer, .default_value = "10",
    .description = "Characters an account may have on a realm (the clients show 10)", .min = 1, .max = 10};
constexpr std::array all{log_level, readers, per_realm};
} // namespace setting

std::int64_t number(auto value)
{
    return static_cast<std::int64_t>(value);
}

std::int64_t unix_now()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

struct VaultService::Impl
{
    explicit Impl(VaultServiceOptions given) : options(std::move(given)), log(*options.log) {}

    VaultServiceOptions options;
    cm::log::Log& log;
    asio::io_context io{1};
    std::unique_ptr<store::Database> db; // the start's connection; not written afterwards
    std::unique_ptr<store::Settings> settings;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api_server;
    std::unique_ptr<Bases> bases;
    asio::steady_timer beat_timer{io};
    supervise::Watchdog::Watch control_watch;
    supervise::Watchdog::Watch writer_watch;
    store::Ticket last_committed = 0;
    std::uint64_t last_retries = 0;
    std::uint64_t commands = 0;
    std::atomic<bool> stopping{false};

    [[nodiscard]] cm::expected<void, std::string> open();
    void add_commands();
    void run_command(admin::CommandSpec const& command, admin::Args const& args, admin::Dispatcher::Done done);
    [[nodiscard]] cm::expected<std::int64_t, admin::ApiError> realm_of(admin::Args const& args) const;
    void status(admin::Dispatcher::Done done);
    void apply_log_level() const;
    void beat();
    void do_stop();
};

cm::expected<void, std::string> VaultService::Impl::open()
{
    if (auto const* file = std::get_if<std::filesystem::path>(&options.database))
        if (auto const made = cm::paths::make_private_dir(file->parent_path()); !made)
            return cm::unexpected(made.error());
    auto opened = open_database(options.database, options.software, unix_now());
    if (!opened)
        return cm::unexpected("the database: " + store::describe(opened.error()));
    if (auto const& done = opened->migration; done.from != done.to)
        log.info("the database is at version {}{}", done.to, done.from == 0 ? ", new" : std::format(" (it was at {})", done.from));
    db = std::make_unique<store::Database>(std::move(opened->db));
    auto loaded = store::Settings::load(*db, setting::all);
    if (!loaded)
        return cm::unexpected("a setting (correct or delete its row in the table `setting`): " + store::describe(loaded.error()));
    settings = std::make_unique<store::Settings>(std::move(*loaded));
    for (auto const& key : settings->unknown_keys())
        log.warning("setting {} is unknown to this version: ignored", key);
    apply_log_level();

    BasesOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.software = options.software;
    wanted.now = unix_now;
    wanted.retry = options.base_retry;
    wanted.readers = static_cast<std::size_t>(settings->integer(setting::readers));
    wanted.writer = options.writer;
    auto started = Bases::open(options.database, io, log, std::move(wanted));
    if (!started)
        return cm::unexpected("the database: " + store::describe(started.error()));
    bases = std::move(*started);
    log.info("{} realms", bases->realms().size());

    add_commands();
    if (auto const listening = api_server->listen(admin::socket_path(options.data_dir, admin::Service::store)); !listening)
        return cm::unexpected(listening.error());
    if (options.watchdog != nullptr)
    {
        control_watch = options.watchdog->watch("commands", options.limits.control);
        writer_watch = options.watchdog->watch("database", options.limits.writer);
    }
    asio::post(io, [this] { beat(); });
    return {};
}

void VaultService::Impl::apply_log_level() const
{
    if (options.on_log_level)
        options.on_log_level(cm::log::parse_level(settings->text(setting::log_level)).value_or(Level::info));
}

void VaultService::Impl::add_commands()
{
    dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::store), api::store_commands());
    for (auto const& command : api::store_commands())
        if (admin::domain_of(command.name) == "char")
            dispatcher->add_async(command.name, [this, &command](admin::Args const& args, admin::Caller const&, admin::Dispatcher::Done done) {
                run_command(command, args, std::move(done));
            });
    dispatcher->add_async("status", [this](admin::Args const&, admin::Caller const&, admin::Dispatcher::Done done) { status(std::move(done)); });
    admin::add_setting_commands(*dispatcher,
        admin::SettingsContext{.db = *db,
            .settings = *settings,
            .now = unix_now,
            .applies_live = [](std::string_view key) { return key != setting::readers.key; },
            .on_changed = [this](std::string_view key) -> std::vector<std::string> {
                if (key == setting::log_level.key)
                    apply_log_level();
                return {};
            },
            .write_later = [this](admin::SettingWrite write, std::function<void(Bases::Status)> done) {
                bases->change_common(std::move(write), std::move(done));
            }});
    dispatcher->set_observer([this](admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller,
                                 admin::Result const& result) {
        // Only the character or the name it is about.
        auto const about = args.text("character").value_or(args.text("name").value_or(std::string_view{}));
        log.print(command.writes ? Level::info : Level::debug, "command of {}: {}{}{}{}", caller.name, command.name, about.empty() ? "" : " ", about,
            result ? std::string{} : std::format(": refused ({}: {})", result.error().code, result.error().message));
    });
    api_server = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
}

// The one that was named, or the only one.
cm::expected<std::int64_t, admin::ApiError> VaultService::Impl::realm_of(admin::Args const& args) const
{
    if (auto const given = args.integer("realm"))
    {
        if (bases->knows(*given))
            return *given;
        return cm::unexpected(admin::make_error(admin::code::not_found, std::format("no realm {} (cm realm list)", *given)));
    }
    auto const all = bases->realms();
    if (all.size() == 1)
        return all.front().realm;
    return cm::unexpected(admin::make_error(admin::code::invalid_argument,
        all.empty() ? "no realm yet: cm realm create <name>" : "which realm? --realm <number> (cm realm list)"));
}

// A command works on the threads of its realm's base: a change on the writer's, a read on a reader's. Its answer comes back here.
void VaultService::Impl::run_command(admin::CommandSpec const& command, admin::Args const& args, admin::Dispatcher::Done done)
{
    ++commands;
    auto const realm = realm_of(args);
    if (!realm)
        return done(cm::unexpected(realm.error()));
    CreationRules rules;
    rules.per_realm = settings->integer(setting::per_realm);
    auto work = api::prepare(command, args, *realm, rules, unix_now());
    if (!work)
        return done(cm::unexpected(work.error()));

    auto const later = admin::Later::start(io, std::move(done), "the database");
    auto const result = std::make_shared<std::optional<admin::Result>>();
    auto body = [later, result, work = std::move(*work)](store::Database& on) -> Bases::Status {
        if (later->given_up())
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0, "too late"});
        result->emplace(work(on));
        return {};
    };
    auto finished = [later, result](Bases::Status const& status) {
        if (!status)
            return later->answer(cm::unexpected(admin::from_store(status.error())));
        later->answer(*result ? std::move(**result) : cm::unexpected(admin::make_error(admin::code::internal, "the command did not run")));
    };
    if (command.writes)
        bases->change(*realm, std::move(body), std::move(finished));
    else
        bases->look(*realm, std::move(body), std::move(finished));
}

// The program, the realms, the databases. It answers even when a disk does not.
void VaultService::Impl::status(admin::Dispatcher::Done done)
{
    auto out = options.program_status ? options.program_status() : json::object{};
    out["service"] = admin::to_string(admin::Service::store);
    out["api_version"] = admin::version;
    out["commands"] = number(commands);
    json::array realms;
    for (auto const& one : bases->realms())
    {
        json::object row{{"realm", one.realm}, {"expansion", number(one.expansion)}, {"database", one.place.empty() ? "common" : one.place},
            {"ready", !one.why_not.has_value()}};
        if (one.why_not)
            row["why_not"] = *one.why_not;
        realms.push_back(std::move(row));
    }
    out["realms"] = std::move(realms);
    json::array databases;
    for (auto const& one : bases->bases())
    {
        json::object row{{"database", one.place}, {"common", one.common}, {"realms", number(one.realms.size())},
            {"health", one.writer.committed == 0 && one.why_not ? "closed" : store::to_string(one.writer.state.health)},
            {"waiting", number(one.writer.waiting_jobs)}, {"committed", number(one.writer.committed)}, {"failed", number(one.writer.failed_jobs)},
            {"retries", number(one.writer.retries)}, {"commit_us_p50", number(one.writer.commit_ms_p50 * 1000)},
            {"commit_us_p99", number(one.writer.commit_ms_p99 * 1000)}};
        databases.push_back(std::move(row));
    }
    out["databases"] = std::move(databases);

    auto const later = admin::Later::start(io, [out = std::move(out), done = std::move(done)](admin::Result part) mutable {
        if (part)
            out["database"] = std::move(*part);
        else
            out["database_error"] = part.error().message;
        done(std::move(out));
    }, "the database", std::chrono::seconds{3});
    auto const result = std::make_shared<std::optional<admin::Result>>();
    bases->glance_common(
        [result](store::Database& on) -> Bases::Status {
            auto described = admin::database_status(on, schema());
            result->emplace(described ? admin::Result{std::move(*described)} : cm::unexpected(described.error()));
            return {};
        },
        [later, result](Bases::Status const& status) {
            later->answer(status && *result ? std::move(**result)
                                            : cm::unexpected(status ? admin::make_error(admin::code::internal, "no answer") : admin::from_store(status.error())));
        });
}

// Alive, and the writer of the common base as seen from here: it commits, tries again, or has nothing to do.
void VaultService::Impl::beat()
{
    if (stopping)
        return;
    control_watch.pet();
    auto const stats = bases->common_stats();
    if (stats.committed != last_committed || stats.retries != last_retries || stats.waiting_jobs == 0 ||
        stats.state.health != store::WriterHealth::healthy)
        writer_watch.pet();
    last_committed = stats.committed;
    last_retries = stats.retries;
    beat_timer.expires_after(std::min({longest_beat, options.limits.control / 4, options.limits.writer / 4}));
    beat_timer.async_wait([this](boost::system::error_code const& error) {
        if (!error)
            beat();
    });
}

// Nobody comes in any more. One that stops is not watched: its supervisor counts its time.
void VaultService::Impl::do_stop()
{
    if (stopping.exchange(true))
        return;
    api_server->stop();
    beat_timer.cancel();
    control_watch = {};
    writer_watch = {};
    bases->stop();
}

VaultService::VaultService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

VaultService::~VaultService() = default;

cm::expected<std::unique_ptr<VaultService>, std::string> VaultService::open(VaultServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<VaultService>{new VaultService(std::move(impl))};
}

void VaultService::run()
{
    m_impl->io.run();
}

void VaultService::stop()
{
    asio::post(m_impl->io, [impl = m_impl.get()] { impl->do_stop(); });
}

void VaultService::place_realm(
    std::int64_t realm, link::Expansion expansion, std::string place, std::function<void(cm::expected<void, std::string>)> done)
{
    asio::post(m_impl->io, [impl = m_impl.get(), realm, expansion, place = std::move(place), done = std::move(done)]() mutable {
        impl->bases->place_realm(realm, expansion, std::move(place), done);
    });
}

int run_store(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    VaultServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.database = runtime.storage().database;
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.software = centre::ServiceHost::software;
    wanted.program_status = [&host] { return host->status(); };
    wanted.on_log_level = [&runtime](Level level) { runtime.set_log_level(level); };
    auto const service = VaultService::open(std::move(wanted));
    if (!service)
    {
        runtime.fail(link::NotReadyCause::failed, service.error());
        return 1;
    }
    host->ready();
    std::thread waiter{[&] {
        static_cast<void>(runtime.wait());
        (*service)->stop();
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the store service stopped");
    return 0;
}

} // namespace cm::vault
