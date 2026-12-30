// SPDX-License-Identifier: MIT
#include "vault/server/VaultService.h"

#include "vault/api/Commands.h"
#include "vault/db/Database.h"
#include "vault/server/Eraser.h"
#include "vault/server/Maps.h"
#include "vault/server/RuleKeeper.h"
#include "vault/server/Screens.h"
#include "vault/server/Social.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Later.h>
#include <cm/admin/Services.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/link/Text.h>
#include <cm/store/Settings.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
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
constexpr std::chrono::milliseconds after_the_drain{3000}; // of the time it has to stop: the last writes, the end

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
constexpr SettingDef drain{.key = "store.drain_seconds", .type = SettingType::integer, .default_value = "30",
    .description = "When it stops: how long the maps have to send their last saves", .min = 0, .max = 600};
constexpr SettingDef degraded_fall{.key = "store.degraded_fall_s", .type = SettingType::integer, .default_value = "60",
    .description = "Its database refuses every write for this long: it stops, and the server starts again (0: never)", .min = 0, .max = 86400};
constexpr SettingDef trash_days{.key = "characters.trash_days", .type = SettingType::integer, .default_value = "30",
    .description = "How long a deleted character can be given back, in days; then it is erased for good, with all it had", .min = 1, .max = 3650};
constexpr std::array all{log_level, readers, per_realm, trash_days, drain, degraded_fall};
} // namespace setting

std::int64_t number(auto value)
{
    return static_cast<std::int64_t>(value);
}

link::msg::CharacterCounts message_of(std::int64_t realm, std::vector<std::pair<std::int64_t, std::int64_t>> const& counts)
{
    link::msg::CharacterCounts out;
    out.counts.reserve(counts.size());
    for (auto const& [account, count] : counts)
        out.counts.push_back({static_cast<std::uint32_t>(account), static_cast<std::uint8_t>(realm), static_cast<std::uint8_t>(std::min<std::int64_t>(count, 255))});
    return out;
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
    std::unique_ptr<RuleKeeper> rule_keeper;
    std::unique_ptr<Bases> bases;
    std::unique_ptr<Holders> holders;
    std::unique_ptr<Maps> maps;
    std::unique_ptr<Screens> screens;
    std::unique_ptr<Social> social;
    std::unique_ptr<Eraser> eraser;
    std::unique_ptr<Door> door;
    std::vector<std::uint8_t> told_ready; // what the login service knows
    std::set<std::uint8_t> counted;       // the realms whose numbers of characters it was given
    asio::steady_timer beat_timer{io};
    supervise::Watchdog::Watch control_watch;
    supervise::Watchdog::Watch writer_watch;
    store::Ticket last_committed = 0;
    std::uint64_t last_retries = 0;
    std::uint64_t commands = 0;
    bool fallen = false;
    std::atomic<bool> stopping{false};

    [[nodiscard]] cm::expected<void, std::string> open();
    void add_commands();
    void run_command(admin::CommandSpec const& command, admin::Args const& args, admin::Dispatcher::Done done);
    [[nodiscard]] cm::expected<std::int64_t, admin::ApiError> realm_of(admin::Args const& args) const;
    void status(bool brief, admin::Dispatcher::Done done);
    void apply_log_level() const;
    [[nodiscard]] CreationRules rules() const;
    void place(link::msg::RealmPlace const& wanted, std::function<void(link::msg::RealmPlaced)> const& answer);
    void tell_login(bool everything);
    void tell_all_counts(std::uint8_t realm);
    void tell_echo(std::int64_t realm, Echo const& echo);
    void tell_count(std::int64_t realm, std::int64_t account, std::int64_t count);
    void beat();
    void look_at_the_disk(store::WriterState const& state);
    void do_stop(std::optional<std::chrono::milliseconds> within);
    void end();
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

    auto kept_rules = RuleKeeper::open(io, options.data_dir, options.software, unix_now);
    if (!kept_rules)
        return cm::unexpected("the database of the rules: " + kept_rules.error());
    rule_keeper = std::move(*kept_rules);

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

    holders = std::make_unique<Holders>(*bases, log, options.holder_times, unix_now,
        [this](ProcessId process, std::uint32_t character, Epoch epoch, link::msg::ReturnReason reason) {
            maps->ask_back(process, character, epoch, reason);
        });
    auto const era = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    maps = std::make_unique<Maps>(io, log, *bases, *holders, static_cast<std::uint64_t>(era), unix_now, options.old_mail_every);
    social = std::make_unique<Social>(*bases, log, unix_now);
    holders->set_on_news([this](News const& news) { social->tell(news); });
    screens = std::make_unique<Screens>(*bases, log,
        Screens::Handlers{.rules = [this] { return rules(); },
            .now = unix_now,
            .on_count = [this](std::int64_t realm, std::int64_t account, std::int64_t count) { tell_count(realm, account, count); },
            .on_news = [this](News const& news) { social->tell(news); }});
    eraser = std::make_unique<Eraser>(*bases, log, options.old_mail_every,
        Eraser::Handlers{.now = unix_now,
            .days = [this] { return settings->integer(setting::trash_days); },
            .plays = [this](std::uint32_t account) { return screens->plays(account); },
            .send_away = [this](std::uint32_t account, std::function<void(bool)> const& done) { holders->send_away(account, done); },
            .on_echo = [this](std::int64_t realm, Echo const& echo) { tell_echo(realm, echo); },
            .on_count = [this](std::int64_t realm, std::int64_t account, std::int64_t count) { tell_count(realm, account, count); }});
    if (options.door)
    {
        Door::Handlers handlers;
        handlers.on_place = [this](link::msg::RealmPlace const& realm, Door::Say<link::msg::RealmPlaced> const& say) { place(realm, say); };
        handlers.on_erase = [this](link::msg::AccountErase const& one, Door::Say<link::msg::AccountErased> say) {
            eraser->account(one.account, std::move(say));
        };
        handlers.on_login = [this] { tell_login(true); };
        handlers.on_sessions = [this](link::msg::SessionTable const& table) { return screens->apply(table); };
        handlers.on_relay = [this](std::shared_ptr<link::Connection> connection) { screens->accept(std::move(connection)); };
        handlers.on_social = [this](std::shared_ptr<link::Connection> connection) { social->accept(std::move(connection)); };
        handlers.on_reserve = [this](link::msg::LeaseReserve const& one, Door::Say<link::msg::Reserved> say) {
            holders->reserve(one, std::move(say));
        };
        handlers.on_grant = [this](link::msg::LeaseGrant const& one, std::optional<std::int64_t> realm, Door::Say<link::msg::Granted> say) {
            holders->grant(one, realm, std::move(say));
        };
        handlers.on_find = [this](link::msg::HolderOf const& one, Door::Say<std::optional<link::msg::Holder>> say) {
            holders->find(one, std::move(say));
        };
        handlers.on_dead = [this](ProcessId process, Door::Say<bool> const& say) {
            maps->dead(process);
            holders->dead(process, [this, process, say](bool written) {
                if (written)
                    maps->forget(process);
                say(written);
            });
        };
        handlers.on_map = [this](std::shared_ptr<link::Connection> const& connection, link::RegisteredProcess const& process) {
            maps->accept(connection, process);
        };
        auto opened_door = Door::open(io, log, *options.door, std::move(handlers));
        if (!opened_door)
            return cm::unexpected("the door of the other services: " + opened_door.error());
        door = std::move(*opened_door);
    }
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
        if (auto const domain = admin::domain_of(command.name); domain == "char" || domain == "guild" || domain == "ticket")
            dispatcher->add_async(command.name, [this, &command](admin::Args const& args, admin::Caller const&, admin::Dispatcher::Done done) {
                run_command(command, args, std::move(done));
            });
        else if (domain == "rule")
            dispatcher->add_async(command.name, [this, &command](admin::Args const& args, admin::Caller const& caller, admin::Dispatcher::Done done) {
                ++commands;
                rule_keeper->run(command, args, caller, std::move(done));
            });
    dispatcher->add_async("status", [this](admin::Args const& args, admin::Caller const&, admin::Dispatcher::Done done) {
        status(args.boolean("brief").value_or(false), std::move(done));
    });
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
        // Only the character, the guild or the name it is about.
        auto const about = args.text("guild").value_or(args.text("character").value_or(args.text("name").value_or(std::string_view{})));
        auto const number = args.integer("number");
        log.print(command.writes ? Level::info : Level::debug, "command of {}: {}{}{}{}", caller.name, command.name, about.empty() && !number ? "" : " ",
            about.empty() && number ? std::to_string(*number) : std::string{about},
            result ? std::string{} : std::format(": refused ({}: {})", result.error().code, result.error().message));
    });
    api_server = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
}

CreationRules VaultService::Impl::rules() const
{
    CreationRules out;
    out.per_realm = settings->integer(setting::per_realm);
    return out;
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
    auto work = api::prepare(command, args, *realm, rules(), unix_now(), settings->integer(setting::trash_days) * 86'400);
    if (!work)
        return done(cm::unexpected(work.error()));

    auto const later = admin::Later::start(io, std::move(done), "the database");
    auto const result = std::make_shared<std::optional<admin::Result>>();
    // How many characters the account has after a change: counted with it, so that the login service hears them in the order of
    // the changes.
    using Counts = std::vector<std::pair<std::int64_t, std::int64_t>>;
    auto const counts = std::make_shared<Counts>();
    auto const echo = std::make_shared<Echo>();
    auto body = [later, result, counts, echo, realm = *realm, writes = command.writes, work = std::move(*work)](store::Database& on) -> Bases::Status {
        if (later->given_up())
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0, "too late"});
        *echo = {};
        result->emplace(work(on, *echo));
        if (!**result)
            *echo = {}; // undone
        counts->clear();
        auto const* const about = **result ? (**result)->if_object() : nullptr;
        auto const* const account = about != nullptr ? about->if_contains("account") : nullptr;
        if (writes && account != nullptr && account->is_int64())
        {
            auto counted_now = accounts_of(on, realm, account->as_int64());
            if (!counted_now)
                return cm::unexpected(counted_now.error());
            *counts = std::move(*counted_now);
        }
        return {};
    };
    auto finished = [this, later, result, counts, echo, realm = *realm](Bases::Status const& status) {
        if (status)
            tell_echo(realm, *echo);
        if (status && door && !counts->empty())
            door->tell_counts(message_of(realm, *counts));
        if (!status)
            return later->answer(cm::unexpected(admin::from_store(status.error())));
        later->answer(*result ? std::move(**result) : cm::unexpected(admin::make_error(admin::code::internal, "the command did not run")));
    };
    if (command.writes)
        bases->change(*realm, std::move(body), std::move(finished));
    else
        bases->look(*realm, std::move(body), std::move(finished));
}

// A realm the login service has, or is about to create.
void VaultService::Impl::place(link::msg::RealmPlace const& wanted, std::function<void(link::msg::RealmPlaced)> const& answer)
{
    auto const done = [this, answer, wanted](cm::expected<void, std::string> const& result) {
        if (!result)
            log.warning("realm {}: {}", wanted.realm, result.error());
        else if (wanted.is_new)
            log.info("realm {} has its place: {}", wanted.realm, wanted.place.empty() ? "the common database" : "a database of its own");
        answer({result.has_value(), result ? std::string{} : link::sanitize_text(result.error(), link::limits::text)});
        tell_login(false);
    };
    if (!wanted.is_new && bases->knows(wanted.realm))
        return bases->change_game(wanted.realm, wanted.expansion, done);
    auto place = wanted.place;
    if (!wanted.password.empty())
    {
        auto parsed = supervise::parse_place(place, options.data_dir);
        if (!parsed)
            return done(cm::unexpected(parsed.error()));
        auto* const server = std::get_if<store::ServerOptions>(&*parsed);
        if (server == nullptr)
            return done(cm::unexpected(std::string{"a file has no password"}));
        server->password = wanted.password;
        place = supervise::to_text(*parsed);
    }
    bases->place_realm(wanted.realm, wanted.expansion, std::move(place), done);
}

// Which realms can be used, and the numbers of characters of those it has not heard of yet. `everything`: it just came.
void VaultService::Impl::tell_login(bool everything)
{
    if (!door || !door->connected())
        return;
    std::vector<std::uint8_t> ready;
    for (auto const& one : bases->realms())
        if (!one.why_not)
            ready.push_back(static_cast<std::uint8_t>(one.realm));
    if (everything)
    {
        counted.clear();
        door->tell_counts({.full = true, .counts = {}}); // what it knew of an earlier time goes
    }
    if (everything || ready != told_ready)
        door->tell_ready(ready);
    told_ready = ready;
    for (auto const realm : ready)
        if (counted.insert(realm).second)
            tell_all_counts(realm);
}

void VaultService::Impl::tell_all_counts(std::uint8_t realm)
{
    auto const counts = std::make_shared<std::vector<std::pair<std::int64_t, std::int64_t>>>();
    // By the writer: in the order of the changes, as each change tells its own.
    bases->change(realm,
        [realm, counts](store::Database& on) -> Bases::Status {
            auto found = accounts_of(on, realm);
            if (!found)
                return cm::unexpected(found.error());
            *counts = std::move(*found);
            return {};
        },
        [this, realm, counts](Bases::Status const& status) {
            if (!status)
                counted.erase(realm); // at the next beat
            else if (door)
                door->tell_counts(message_of(realm, *counts));
        });
}

void VaultService::Impl::tell_echo(std::int64_t realm, Echo const& echo)
{
    social->tell(echo.news);
    screens->tell(echo.news);
    for (auto const& one : echo.told)
        maps->tell(realm, one);
}

void VaultService::Impl::tell_count(std::int64_t realm, std::int64_t account, std::int64_t count)
{
    if (door)
        door->tell_counts(message_of(realm, {{account, count}}));
}

// The program, the realms, the databases. It answers even when a disk does not (brief: none is read).
void VaultService::Impl::status(bool brief, admin::Dispatcher::Done done)
{
    auto out = options.program_status ? options.program_status() : json::object{};
    out["service"] = admin::to_string(admin::Service::store);
    out["api_version"] = admin::version;
    out["commands"] = number(commands);
    if (door)
        out["login"] = door->connected() ? "connected" : "not connected";
    auto const players = holders->stats();
    out["maps"] = number(maps->connected());
    out["in_world"] = number(players.held);
    out["saves"] = json::object{{"written", number(players.writes)}, {"refused", number(players.refused)}, {"loads", number(players.loads)}};
    if (door && options.door && options.door->relay)
        out["relay"] = screens->connected() ? "connected" : "not connected";
    if (door && options.door && options.door->social)
        out["social"] = social->connected() ? "connected" : "not connected";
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
    out["database"] = admin::database_place(options.database);
    if (brief)
        return done(std::move(out));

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
    look_at_the_disk(stats.state);
    holders->tick();
    maps->tick();
    eraser->tick();
    tell_login(false); // a database that fell, or came back
    beat_timer.expires_after(std::min({longest_beat, options.limits.control / 4, options.limits.writer / 4}));
    beat_timer.async_wait([this](boost::system::error_code const& error) {
        if (!error)
            beat();
    });
}

// A disk that refuses everything, and not one that is slow (a full queue): what is confirmed is on it, the maps keep the rest. Not
// for ever: they would play on what may never be written.
void VaultService::Impl::look_at_the_disk(store::WriterState const& state)
{
    std::chrono::seconds const limit{settings->integer(setting::degraded_fall)};
    if (fallen || limit.count() == 0 || state.health != store::WriterHealth::degraded || state.reason == store::DegradedReason::queue_full ||
        std::chrono::steady_clock::now() - state.since < limit)
        return;
    fallen = true;
    auto const why = std::format("its database has refused every write for {} s ({}{}{})", limit.count(), store::to_string(state.reason),
        state.detail.empty() ? "" : ": ", state.detail);
    log.error("{}", why);
    if (options.on_fall)
        options.on_fall(why);
}

// Nobody takes a character any more; the maps finish. One that stops is not watched: its supervisor counts its time.
void VaultService::Impl::do_stop(std::optional<std::chrono::milliseconds> within)
{
    if (stopping.exchange(true))
        return;
    api_server->stop();
    if (screens)
        screens->stop();
    if (social)
        social->stop();
    if (eraser)
        eraser->stop();
    beat_timer.cancel();
    control_watch = {};
    writer_watch = {};
    holders->close();
    std::chrono::milliseconds limit = std::chrono::seconds{settings->integer(setting::drain)};
    if (within)
        limit = std::clamp(*within - after_the_drain, std::chrono::milliseconds{0}, limit);
    if (maps->connected() == 0)
        return end();
    maps->drain(limit, [this] { end(); });
}

void VaultService::Impl::end()
{
    if (door)
        door->stop();
    maps->stop();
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

void VaultService::stop(std::optional<std::chrono::milliseconds> within)
{
    asio::post(m_impl->io, [impl = m_impl.get(), within] { impl->do_stop(within); });
}

void VaultService::place_realm(
    std::int64_t realm, link::Expansion expansion, std::string place, std::function<void(cm::expected<void, std::string>)> done)
{
    asio::post(m_impl->io, [impl = m_impl.get(), realm, expansion, place = std::move(place), done = std::move(done)]() mutable {
        impl->bases->place_realm(realm, expansion, std::move(place), done);
    });
}

std::uint16_t VaultService::door_port() const
{
    return m_impl->door ? m_impl->door->endpoint().port() : std::uint16_t{0};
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
    // As a fall would end it, at once: what it confirmed is on the disk, what it could not write was never confirmed.
    wanted.on_fall = [&host](std::string const& why) {
        host->log().error("the store service ends, the server starts again: {}", why);
        static_cast<void>(host->log().flush(std::chrono::seconds{2}));
        std::_Exit(supervise::exit_code::disk_refused);
    };
    if (auto const login = runtime.keys().peer(link::ProcessKind::login))
    {
        // On the machine itself, or where the directory says it is: relays and maps will come from others.
        boost::system::error_code not_an_address;
        auto address = asio::ip::make_address(runtime.directory().store.host, not_an_address);
        if (not_an_address)
            address = asio::ip::address_v4::loopback();
        wanted.door = DoorOptions{.listen = {address, runtime.own_port().value_or(runtime.directory().store.port)},
            .key = runtime.keys().server,
            .login = *login,
            .relay = runtime.keys().peer(link::ProcessKind::relay),
            .social = runtime.keys().peer(link::ProcessKind::social),
            .software = std::string{centre::ServiceHost::software},
            .transport = runtime.transport()};
    }
    else
        host->log().warning("the key of the login service is not known: it cannot come");
    auto const service = VaultService::open(std::move(wanted));
    if (!service)
    {
        runtime.fail(link::NotReadyCause::failed, service.error());
        return 1;
    }
    host->ready();
    std::thread waiter{[&] {
        auto const stop = runtime.wait();
        (*service)->stop(stop.source == supervise::ServiceRuntime::Stop::Source::supervisor ? std::optional{stop.grace} : std::nullopt);
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the store service stopped");
    return 0;
}

} // namespace cm::vault
