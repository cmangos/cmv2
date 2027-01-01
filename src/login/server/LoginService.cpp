// SPDX-License-Identifier: MIT
#include "login/server/LoginService.h"

#include "login/server/Worlds.h"

#include "login/api/Admin.h"
#include "login/api/Commands.h"
#include "login/db/Accounts.h"
#include "login/db/Database.h"
#include "login/db/Rows.h"
#include "login/db/Settings.h"
#include "login/protocol/MemorySources.h"
#include "login/server/LoginServer.h"
#include "rules/Game.h"
#include "rules/Wire.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Later.h>
#include <cm/admin/Services.h>
#include <cm/crypto/Random.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/supervise/Platform.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace cm::login
{

namespace asio = boost::asio;
namespace json = boost::json;
using boost::system::error_code;
using cm::log::Level;

namespace
{

constexpr auto housekeeping_period = std::chrono::minutes{1};
constexpr std::chrono::milliseconds longest_beat{1000}; // between two signs of life of a thread

std::int64_t number(auto value)
{
    return static_cast<std::int64_t>(value);
}

// Never the arguments (passwords, reasons): only the subject, the first positional text (an account, a realm, an address).
void log_command(cm::log::Log& log, admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller,
    admin::Result const& result)
{
    std::string_view subject;
    for (auto const& spec : command.args)
        if (spec.positional && subject.empty())
            subject = args.text(spec.name).value_or(std::string_view{});
    log.print(command.writes ? Level::info : Level::debug, "command of {}: {}{}{}{}", caller.name, command.name, subject.empty() ? "" : " ",
        subject, result ? std::string{} : std::format(": refused ({}: {})", result.error().code, result.error().message));
}

} // namespace

struct LoginService::Impl
{
    explicit Impl(LoginServiceOptions given) : options(std::move(given)), log(*options.log) {}

    LoginServiceOptions options;
    cm::log::Log& log;
    SystemClock const clock;
    crypto::SystemRandom random;
    std::unique_ptr<store::Database> db; // the start's connection, then that of `status`: never written after the start
    std::unique_ptr<store::Settings> settings; // control thread
    std::array<std::uint8_t, 32> secret{};

    AccountMemory accounts;
    RealmMemory realms;
    RuleMemory rules;
    struct // control thread: the rules of each realm, made again when they or the realms are others
    {
        std::shared_ptr<RuleMemory::Changes const> of;
        std::vector<std::uint8_t> realms;
        RealmRules made;
    } realm_rules;
    MemorySessionKeys session_keys;
    // The network thread's own copies.
    LoginSettings net_login;
    WrongPassPolicy net_policy;
    AdmissionSettings net_admission;

    asio::io_context io_net{1};
    asio::io_context io_control{1};
    std::unique_ptr<Disk> disk; // its last callbacks are posted to the two above
    std::unique_ptr<LoginServer> login;
    struct NetworkState // what its thread alone knows
    {
        ServerCounters counters;
        std::size_t open = 0;
        AdmissionCounters admission;
        AdmissionState now;
    };
    std::unique_ptr<StoreLink> store_link;
    std::unique_ptr<Sessions> sessions; // control thread
    std::unique_ptr<Worlds> worlds; // only with a relay
    std::unique_ptr<RelayDoor> relay_door;
    std::unique_ptr<Trash> trash; // control thread
    bool wants_first_realms = false; // until they are asked for
    std::unique_ptr<api::AdminContext> admin_context;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api_server;
    mutable std::mutex endpoint_mutex;
    asio::ip::tcp::endpoint endpoint; // written by the control thread, read by any
    std::optional<std::string> why_not_listening; // control thread; empty: they are awaited; nothing: not said yet
    bool opening_port = false;
    asio::steady_timer port_timer{io_control};

    asio::steady_timer housekeeping{io_control};
    asio::steady_timer control_timer{io_control};
    asio::steady_timer network_timer{io_net};
    supervise::Watchdog::Watch control_watch; // each touched by its thread
    supervise::Watchdog::Watch network_watch;
    supervise::Watchdog::Watch writer_watch;
    store::Ticket last_committed = 0;
    std::uint64_t last_retries = 0;
    std::atomic<bool> stopping{false};

    [[nodiscard]] cm::expected<void, std::string> open();
    [[nodiscard]] cm::expected<void, std::string> read_memory();
    using Listening = cm::expected<asio::ip::tcp::endpoint, std::string>;
    void open_port();
    void port_opened(Listening const& listening);
    [[nodiscard]] cm::expected<void, std::string> open_store();
    [[nodiscard]] cm::expected<void, std::string> open_relay_door();
    [[nodiscard]] link::msg::RelayRealms realms_for_the_relay() const;
    [[nodiscard]] link::msg::WorldRealms realms_for_the_map() const;
    [[nodiscard]] RealmRules rules_to_tell();
    void tell_realms();
    void make_first_realms();
    void place_realm(api::RealmPlacing const& wanted, std::function<void(cm::expected<void, std::string>)> done);
    void add_commands();
    void run_command(admin::CommandSpec const& command, std::function<admin::Result(store::Database&)> handler,
        std::function<void(admin::Result)> done);
    [[nodiscard]] std::vector<std::string> apply_setting(std::string_view key);
    void status(std::function<void(json::object)> done);
    [[nodiscard]] json::object status_with(std::optional<NetworkState> const& now) const;
    void on_login_event(LoginEvent const& event);
    void succeeded(LoginSucceeded const& login, std::int64_t now);
    void wrong_password(WrongPassword const& wrong, std::int64_t now);
    void keep_house();
    void watch_threads();
    void control_beat();
    void network_beat();
    void do_stop();
};

cm::expected<void, std::string> LoginService::Impl::open()
{
    auto const failed = [](std::string_view what, store::Error const& error) {
        return cm::unexpected(std::format("{}: {}", what, store::describe(error)));
    };
    if (auto const* file = std::get_if<std::filesystem::path>(&options.database))
        if (auto const made = cm::paths::make_private_dir(file->parent_path()); !made)
            return cm::unexpected(made.error());
    auto opened = db::open_database(options.database, options.software, clock.unix_now());
    if (!opened)
        return failed("the database", opened.error());
    db = std::make_unique<store::Database>(std::move(opened->db));
    if (auto const& done = opened->migration; done.from != done.to)
        log.info("the database is at version {}{}", done.to, done.from == 0 ? ", new" : std::format(" (it was at {})", done.from));

    if (auto const written = rules::write_originals(*db, rules::the_originals()); !written)
        return failed("the rules of the game", written.error());
    auto loaded = db::load_settings(*db);
    if (!loaded)
        return failed("a setting (correct or delete its row in the table `setting`)", loaded.error());
    settings = std::make_unique<store::Settings>(std::move(*loaded));
    for (auto const& key : settings->unknown_keys())
        log.warning("setting {} is unknown to this version: ignored", key);
    static_cast<void>(apply_setting(setting::log_level.key));
    auto const made = db::login_secret(*db, random, clock.unix_now());
    if (!made)
        return failed("the login secret", made.error());
    secret = *made;
    net_login = login_settings(*settings, secret);
    net_policy = wrong_pass_policy(*settings);
    net_admission = admission_settings(*settings);

    if (auto const read = read_memory(); !read)
        return read;
    auto on_disk = Disk::open(options.database, accounts, realms, rules, clock, log, std::move(options.disk));
    if (!on_disk)
        return failed("the database", on_disk.error());
    disk = std::move(*on_disk);

    login = std::make_unique<LoginServer>(io_net, LoginServices{accounts, realms, session_keys, clock, random, net_login},
        net_admission, [this](LoginEvent const& event) { on_login_event(event); }, log);
    if (auto const linked = open_store(); !linked)
        return linked;
    if (auto const opened_door = open_relay_door(); !opened_door)
        return opened_door;
    trash = std::make_unique<Trash>(*disk, [this](cm::move_only_function<void()> work) { asio::post(io_control, std::move(work)); }, log, options.trash,
        Trash::Handlers{.now = [this] { return clock.unix_now(); },
            .days = [this] { return settings->integer(setting::trash_days); },
            .plays = [this](std::uint32_t account) { return sessions && sessions->plays(account); },
            .store_is_there = [this] { return !store_link || store_link->connected(); },
            .erase_characters =
                [this](std::uint32_t account, std::function<void(Trash::Erased const&)> done) {
                    if (store_link)
                        store_link->erase(account, std::move(done));
                    else
                        done({}); // nobody keeps characters
                }});
    add_commands();
    if (auto const listening = api_server->listen(admin::socket_path(options.data_dir, admin::Service::login)); !listening)
        return cm::unexpected(listening.error());

    // A connection is an open file on some systems, and few are allowed by default.
    auto const wanted = (waiting_per_pending + 1) * net_admission.max_pending + 256;
    if (auto const files = supervise::platform::raise_open_files(); files && *files < wanted)
        log.warning("only {} files may be open at once: login.max_pending = {} may need {}", *files, net_admission.max_pending, wanted);
    auto const listening =
        login->listen(settings->text(setting::login_address), static_cast<std::uint16_t>(settings->integer(setting::login_port)));
    if (listening)
        endpoint = *listening; // no other thread yet
    asio::post(io_control, [this, listening] { port_opened(listening); });
    watch_threads();
    return {};
}

// Control thread: tries the port as the settings have it now.
void LoginService::Impl::open_port()
{
    if (stopping || opening_port)
        return;
    opening_port = true;
    asio::post(io_net, [this, address = settings->text(setting::login_address),
                           port = static_cast<std::uint16_t>(settings->integer(setting::login_port))] {
        if (stopping)
            return;
        asio::post(io_control, [this, listening = login->listen(address, port)] { port_opened(listening); });
    });
}

void LoginService::Impl::port_opened(Listening const& listening)
{
    opening_port = false;
    if (stopping)
        return;
    std::string const why = listening ? std::string{} : listening.error();
    bool const changed = why_not_listening != why;
    why_not_listening = why;
    if (listening)
    {
        {
            std::lock_guard const lock{endpoint_mutex};
            endpoint = *listening;
        }
        log.info("game clients are awaited on {}:{}", endpoint.address().to_string(), endpoint.port());
    }
    else
    {
        if (changed)
            log.error("no game client can come: {}. Tried again every {} s; for another port: cm setting set login.port <port> --service login",
                why, std::chrono::duration_cast<std::chrono::seconds>(options.port_retry).count());
        port_timer.expires_after(options.port_retry);
        port_timer.async_wait([this](error_code const& error) {
            if (!error)
                open_port();
        });
    }
    if (options.on_listening && changed)
        options.on_listening(why);
}

cm::expected<void, std::string> LoginService::Impl::read_memory()
{
    auto const failed = [](std::string_view what, store::Error const& error) {
        return cm::unexpected(std::format("cannot read the {}: {}", what, store::describe(error)));
    };
    auto const now = clock.unix_now();
    std::vector<db::AccountImage> images;
    if (auto const read = db::read_accounts(*db, now, [&](db::AccountImage image) { images.push_back(std::move(image)); }); !read)
        return failed("accounts", read.error());
    auto ip_bans = db::read_ip_bans(*db, now);
    if (!ip_bans)
        return failed("banned addresses", ip_bans.error());
    auto stored = db::read_realms(*db);
    if (!stored)
        return failed("realms", stored.error());
    log.info("{} accounts, {} banned addresses, {} realms", images.size(), ip_bans->size(), stored->realms.size());
    wants_first_realms = options.first_realms && options.store && !settings->boolean(setting::first_realms_made);
    if (stored->realms.empty() && !wants_first_realms)
        log.info("no realm yet: cm realm create <name>");
    warn_of_realms(log, stored->realms);
    accounts.load(std::move(images), std::move(*ip_bans));
    realms.set(std::move(stored->realms));
    auto changed = rules::changes(*db);
    if (!changed)
        return failed("rules of the game", changed.error());
    if (!changed->empty())
        log.info("the rules of the game: {} changes of the original", changed->size());
    rules.set(std::move(*changed));
    return {};
}

cm::expected<void, std::string> LoginService::Impl::open_store()
{
    if (!options.store)
        return {};
    realms.set_ready({}); // offline until the store says otherwise
    auto linked = StoreLink::open(io_control, log, *options.store,
        {.on_connected =
                [this] {
                    tell_realms();
                    if (relay_door)
                    {
                        relay_door->tell_store_all();
                        worlds->tell_store();
                    }
                    if (trash)
                        trash->soon();
                    if (std::exchange(wants_first_realms, false))
                        make_first_realms();
                },
            .on_lost = [this] { realms.set_ready({}); },
            .on_ready =
                [this](link::msg::RealmsReady const& ready) {
                    std::set<std::uint8_t> now;
                    for (auto const& one : ready.realms)
                        now.insert(one.realm);
                    realms.set_ready(std::move(now));
                },
            .on_counts =
                [this](link::msg::CharacterCounts const& told) {
                    std::vector<RealmMemory::Count> counts;
                    counts.reserve(told.counts.size());
                    for (auto const& one : told.counts)
                        counts.push_back({one.account, one.realm, one.count});
                    realms.set_counts(counts, told.full);
                }});
    if (!linked)
        return cm::unexpected("the link to the store service: " + linked.error());
    store_link = std::move(*linked);
    return {};
}

cm::expected<void, std::string> LoginService::Impl::open_relay_door()
{
    if (!options.relay)
        return {};
    realms.set_doors({}); // offline until the relay opened theirs
    sessions = std::make_unique<Sessions>(accounts, session_keys, realms);
    auto const& listens = options.relay->listen.address();
    worlds = std::make_unique<Worlds>(log, listens.is_unspecified() ? "127.0.0.1" : listens.to_string(),
        Worlds::Handlers{.realms = [this] { return realms_for_the_map(); },
            .rules = [this] { return rules_to_tell(); },
            .store = [this] { return store_link ? store_link->connection() : nullptr; },
            .tell_relay =
                [this](link::msg::ProcessDirectory const& directory) {
                    if (relay_door)
                        relay_door->tell_relay(directory);
                }});
    auto opened = RelayDoor::open(io_control, log, *options.relay, *sessions,
        {.realms = [this] { return realms_for_the_relay(); },
            .rules = [this] { return rules_to_tell(); },
            .on_doors = [this](std::set<std::uint8_t> doors) { realms.set_doors(std::move(doors)); },
            .tell_store =
                [this](link::msg::SessionTable const& table, std::function<void(bool)> done) {
                    if (store_link)
                        store_link->sessions(table, std::move(done));
                    else
                        done(true);
                },
            .now = [this] { return clock.unix_now(); },
            .on_map = [this](std::shared_ptr<link::Connection> connection) { worlds->accept(std::move(connection)); },
            .enter = [this](Sessions::Held const& session, std::uint32_t character,
                         std::function<void(link::msg::WorldEntry const&)> done) { worlds->enter(session, character, std::move(done)); },
            .on_relay = [this] { worlds->tell_relay(); }});
    if (!opened)
        return cm::unexpected("the door of the relay: " + opened.error());
    relay_door = std::move(*opened);
    return {};
}

RealmRules LoginService::Impl::rules_to_tell()
{
    std::vector<std::uint8_t> there;
    for (auto const& realm : realms.realms())
        there.push_back(static_cast<std::uint8_t>(realm.id));
    auto const now = rules.changes();
    if (realm_rules.made && realm_rules.of == now && realm_rules.realms == there)
        return realm_rules.made;
    std::vector<link::msg::RealmRules> made;
    for (auto const id : there)
        made.push_back(rules::to_wire(*now, id));
    realm_rules = {.of = now, .realms = std::move(there), .made = std::make_shared<std::vector<link::msg::RealmRules> const>(std::move(made))};
    return realm_rules.made;
}

link::msg::WorldRealms LoginService::Impl::realms_for_the_map() const
{
    link::msg::WorldRealms out;
    for (auto const& realm : realms.realms())
        out.realms.push_back({.realm = static_cast<std::uint8_t>(realm.id), .expansion = static_cast<link::Expansion>(realm.expansion), .name = realm.name});
    return out;
}

link::msg::RelayRealms LoginService::Impl::realms_for_the_relay() const
{
    link::msg::RelayRealms out;
    out.address = settings->text(setting::game_address);
    out.max_clients = static_cast<std::uint32_t>(settings->integer(setting::game_max_clients));
    out.max_per_address = static_cast<std::uint32_t>(settings->integer(setting::game_max_per_address));
    out.per_address_per_minute = static_cast<std::uint32_t>(settings->integer(setting::game_per_address_per_minute));
    for (auto const& realm : realms.realms())
    {
        std::uint16_t port = 0;
        auto const text = std::string_view{realm.address}.substr(realm.address.rfind(':') + 1);
        std::from_chars(text.data(), text.data() + text.size(), port);
        if (port != 0)
            out.realms.push_back({.realm = static_cast<std::uint8_t>(realm.id), .name = realm.name,
                .expansion = static_cast<link::Expansion>(realm.expansion), .port = port, .open = realm.is_open,
                .motd = link::sanitize_text(realm.motd, link::limits::motd)});
    }
    return out;
}

// Every realm there is: the store may be a new one, or have missed some.
void LoginService::Impl::tell_realms()
{
    auto const all = std::make_shared<std::vector<api::RealmPlacing>>();
    disk->look(
        [all](store::Database& on) -> Disk::Status {
            return db::each_row(on.query("SELECT realm_id, expansion FROM realm ORDER BY realm_id"),
                [&](store::Statement const& row) { all->push_back({.realm = row.int64(0), .expansion = row.int64(1), .is_new = false, .database = {}, .password = {}}); });
        },
        [this, all](Disk::Status const& status) {
            if (!status)
                return log.error("the store was not told the realms: {}", store::describe(status.error()));
            for (auto const& one : *all)
                place_realm(one, [this, realm = one.realm](cm::expected<void, std::string> const& placed) {
                    if (!placed && !stopping)
                        log.warning("the store and realm {}: {}", realm, placed.error());
                });
        },
        [this](cm::move_only_function<void()> work) { asio::post(io_control, std::move(work)); });
}

// A new server can be used at once: whoever logs in sees a realm of their version. Made as by the command, which looks for the
// characters an older server may have left in the store. Once only: those that are deleted do not come back.
void LoginService::Impl::make_first_realms()
{
    auto const run = [this](std::string name, json::object args, std::function<void(admin::Result const&)> done) {
        dispatcher->dispatch_async({.id = 0, .name = std::move(name), .args = std::move(args)}, admin::Caller{"the first start"}, std::move(done));
    };
    auto const noted = [run] { run("setting.set", {{"key", setting::first_realms_made.key}, {"value", "true"}}, [](admin::Result const&) {}); };
    if (!realms.realms().empty())
        return noted(); // a server that is older than this
    struct First
    {
        std::int64_t id;
        std::string_view name;
        std::string_view expansion;
    };
    static constexpr std::array all{First{1, "CM Vanilla", "classic"}, First{2, "CM TBC", "tbc"}, First{3, "CM WoTLK", "wotlk"}};
    auto const left = std::make_shared<std::size_t>(all.size());
    auto const away = std::make_shared<bool>(false);
    for (auto const& one : all)
        run("realm.create", {{"name", one.name}, {"id", one.id}, {"expansion", one.expansion}}, [left, away, noted](admin::Result const& made) {
            *away = *away || (!made && made.error().code == admin::code::unavailable); // the store or the disk: at the next start, then
            if (--*left == 0 && !*away)
                noted();
        });
}

void LoginService::Impl::place_realm(api::RealmPlacing const& wanted, std::function<void(cm::expected<void, std::string>)> done)
{
    link::msg::RealmPlace message;
    message.realm = static_cast<std::uint8_t>(wanted.realm);
    message.expansion = static_cast<link::Expansion>(wanted.expansion);
    message.is_new = wanted.is_new;
    message.place = wanted.database;
    message.password = wanted.password;
    store_link->place(message, std::move(done));
}

void LoginService::Impl::add_commands()
{
    dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::login), api::login_commands());
    admin_context.reset(new api::AdminContext{.db = *db,
        .settings = *settings,
        .clock = clock,
        .random = random,
        .forget_session_key = [this](std::string_view account) { session_keys.erase(account); },
        .on_setting_changed = [this](std::string_view key) { return apply_setting(key); },
        .live_status = [this](std::function<void(json::object)> done) { status(std::move(done)); },
        .run = [this](admin::CommandSpec const& command, std::function<admin::Result(store::Database&)> handler,
                   std::function<void(admin::Result)> done) { run_command(command, std::move(handler), std::move(done)); },
        .write_setting = [this](admin::SettingWrite write, std::function<void(Disk::Status)> done) {
            disk->change(std::move(write), std::move(done), [this](cm::move_only_function<void()> work) { asio::post(io_control, std::move(work)); });
        }});
    if (store_link)
        admin_context->characters = [this](std::int64_t account) { return realms.characters(static_cast<std::uint32_t>(account)); };
    admin_context->why_still_there = [this](std::int64_t account) { return trash->why_still_there(account); };
    admin_context->on_erase = [this] { trash->soon(); };
    if (relay_door)
        admin_context->players = [this](std::int64_t realm) { return realms.players(static_cast<std::uint8_t>(realm)); };
    if (store_link)
        admin_context->place_realm = [this](api::RealmPlacing const& wanted, std::function<void(cm::expected<void, std::string>)> done) {
            place_realm(wanted, std::move(done));
        };
    api::add_admin_commands(*dispatcher, *admin_context);
    dispatcher->set_observer([this](admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller,
                                 admin::Result const& result) { log_command(log, command, args, caller, result); });
    api_server = std::make_unique<admin::ApiServer>(io_control, *dispatcher, log);
}

// A command works where the data is: a change on the writer's thread, a long list on a reader's. Its answer comes back here.
void LoginService::Impl::run_command(admin::CommandSpec const& command, std::function<admin::Result(store::Database&)> handler,
    std::function<void(admin::Result)> done)
{
    auto const later = admin::Later::start(io_control, std::move(done), "the database");
    auto const result = std::make_shared<std::optional<admin::Result>>();
    auto body = [later, result, handler = std::move(handler)](store::Database& on) -> Disk::Status {
        if (later->given_up())
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0, "too late"});
        result->emplace(handler(on));
        return {};
    };
    auto finished = [later, result](Disk::Status const& status) {
        if (!status)
            return later->answer(cm::unexpected(admin::from_store(status.error())));
        later->answer(*result ? std::move(**result) : cm::unexpected(admin::make_error(admin::code::internal, "the command did not run")));
    };
    store::Executor const here = [this](cm::move_only_function<void()> work) { asio::post(io_control, std::move(work)); };
    if (command.name == "status")
        disk->glance(std::move(body), std::move(finished), here);
    else if (!command.writes && api::is_long_read(command.name))
        disk->look(std::move(body), std::move(finished), here);
    else
        disk->change(std::move(body), std::move(finished), here); // a short read too: it sees every change before it
}

// Control thread, once the change is durable.
std::vector<std::string> LoginService::Impl::apply_setting(std::string_view key)
{
    if (key == setting::log_level.key)
    {
        if (options.on_log_level)
            options.on_log_level(cm::log::parse_level(settings->text(setting::log_level)).value_or(Level::info));
        return {};
    }
    if (key == setting::login_port.key || key == setting::login_address.key)
    {
        if (!why_not_listening || why_not_listening->empty())
            return {};
        port_timer.cancel();
        open_port();
        return {"no game client could come: tried at once, without a restart (cm status --service login)"};
    }
    asio::post(io_net, [this, login_now = login_settings(*settings, secret), policy = wrong_pass_policy(*settings),
                           admission = admission_settings(*settings)] {
        net_login = login_now;
        net_policy = policy;
        net_admission = admission;
    });
    return {};
}

// Control thread. It does not wait: the network thread gives its part, or has none to give within `longest_beat`.
void LoginService::Impl::status(std::function<void(json::object)> done)
{
    struct Asked
    {
        explicit Asked(asio::io_context& io) : timer(io) {}
        asio::steady_timer timer;
        std::function<void(json::object)> done;
    };
    auto const asked = std::make_shared<Asked>(io_control);
    asked->done = std::move(done);
    auto const answer = [this, asked](std::optional<NetworkState> const& net) {
        if (auto const once = std::exchange(asked->done, nullptr))
            once(status_with(net));
        asked->timer.cancel();
    };
    asked->timer.expires_after(longest_beat);
    asked->timer.async_wait([answer](error_code const& error) {
        if (!error)
            answer(std::nullopt);
    });
    asio::post(io_net, [this, answer] {
        asio::post(io_control, [answer, net = NetworkState{login->counters(), login->open_connections(), login->admission_counters(),
                                            login->admission_state()}] { answer(net); });
    });
}

json::object LoginService::Impl::status_with(std::optional<NetworkState> const& now) const
{
    auto out = options.program_status ? options.program_status() : json::object{};
    json::object clients;
    if (why_not_listening && !why_not_listening->empty())
        clients["not_listening"] = *why_not_listening;
    else
        clients = {{"address", endpoint.address().to_string()}, {"port", number(endpoint.port())}};
    if (now)
    {
        auto const& net = *now;
        clients["open_connections"] = number(net.open);
        clients["counters"] = json::object{{"connections", number(net.counters.connections)}, {"logins", number(net.counters.logins)},
            {"reconnects", number(net.counters.reconnects)}, {"wrong_passwords", number(net.counters.wrong_passwords)},
            {"refused", number(net.counters.refused)}};
        clients["admission"] = json::object{{"pending", number(net.now.pending)}, {"waiting", number(net.now.waiting)},
            {"peak_pending", number(net.admission.peak_pending)}, {"peak_waiting", number(net.admission.peak_waiting)},
            {"served", number(net.admission.served)}, {"waited", number(net.admission.waited)},
            {"refused_busy", number(net.admission.refused_busy)}, {"refused_address", number(net.admission.refused_address)},
            {"refused_rate", number(net.admission.refused_rate)}, {"closed_slow", number(net.admission.closed_slow)},
            {"closed_idle", number(net.admission.closed_idle)}};
    }
    else
        clients["error"] = "the network thread does not answer";
    out["clients"] = std::move(clients);
    out["database"] = admin::database_place(options.database);
    out["memory"] = json::object{{"accounts", number(accounts.size())}, {"bytes", number(accounts.bytes())},
        {"banned_addresses", number(accounts.ip_bans())}, {"realms", number(realms.realms().size())},
        {"session_keys", number(session_keys.size())}};
    json::array shown; // the store knows them by their number only
    for (auto const& realm : realms.realms())
    {
        shown.push_back(json::object{{"realm", number(realm.id)}, {"name", realm.name}, {"expansion", number(realm.expansion)},
            {"type", number(realm.icon)}, {"address", realm.address}, {"open", realm.is_open}, {"online", realm.online},
            {"state", realm_state_names.at(static_cast<std::size_t>(realm.state))}, {"players", number(realm.players)},
            {"max_players", number(realm.max_players)}, {"allowed_security", number(realm.allowed_security)}, {"motd", realm.motd}});
        if (relay_door)
            if (auto const why = relay_door->why_not().find(static_cast<std::uint8_t>(realm.id)); why != relay_door->why_not().end())
                shown.back().get_object()["no_door"] = why->second;
        if (worlds)
            if (auto const inside = worlds->players(static_cast<std::uint8_t>(realm.id)))
                shown.back().get_object()["in_world"] = number(*inside);
    }
    out["realms"] = std::move(shown);
    if (store_link)
        out["store"] = store_link->connected() ? "connected" : "not connected";
    if (relay_door)
    {
        out["relay"] = relay_door->connected() ? "connected" : "not connected";
        out["map"] = worlds->connected() ? "connected" : "not connected";
        out["sessions"] = number(sessions->size());
    }
    auto const stats = disk->stats();
    out["writer"] = json::object{{"health", store::to_string(stats.state.health)}, {"reason", store::to_string(stats.state.reason)},
        {"detail", stats.state.detail}, {"waiting", number(stats.waiting_jobs)}, {"committed", number(stats.committed)},
        {"failed", number(stats.failed_jobs)}, {"retries", number(stats.retries)}, {"commit_us_p50", number(stats.commit_ms_p50 * 1000)},
        {"commit_us_p99", number(stats.commit_ms_p99 * 1000)}, {"refused_commands", number(disk->refused())}};
    return out;
}

// What a login changes (network thread): memory at once, the database later, never waited for.
void LoginService::Impl::on_login_event(LoginEvent const& event)
{
    auto const now = clock.unix_now();
    if (auto const* success = std::get_if<LoginSucceeded>(&event))
        return succeeded(*success, now);
    if (auto const* wrong = std::get_if<WrongPassword>(&event))
        return wrong_password(*wrong, now);
    auto const& failed = std::get<LoginFailed>(event);
    if (failed.reason == FailReason::wrong_password)
        return; // said by the other event
    if (failed.reason == FailReason::unknown_account) // guessed too, and counted: or a ban would tell which accounts exist
        wrong_password({.account_id = 0, .account = failed.account, .ip = failed.ip}, now);
    bool const noise = failed.reason == FailReason::timeout || failed.reason == FailReason::malformed ||
                       failed.reason == FailReason::unexpected_command;
    log.print(noise ? Level::debug : Level::info, "refused {} from {}: {}", failed.account.empty() ? "?" : failed.account, failed.ip,
        to_string(failed.reason));
}

void LoginService::Impl::succeeded(LoginSucceeded const& login_now, std::int64_t now)
{
    accounts.login_succeeded(login_now.account_id, login_now.ip);
    store::Job job;
    job.bytes = 128;
    job.body = [event = login_now, now](store::Database& on) { return db::record_login(on, event, now); };
    job.done = [this](store::JobResult const& result) {
        if (!result.status)
            log.error("a login was not recorded: {}", store::describe(result.status.error()));
    };
    disk->post(std::move(job));
    log.info("{} {} from {} (build {}, {} {} {})", login_now.reconnect ? "reconnect" : "login", login_now.account, login_now.ip,
        login_now.build, login_now.os, login_now.platform, login_now.locale);
}

void LoginService::Impl::wrong_password(WrongPassword const& wrong, std::int64_t now)
{
    auto const outcome = accounts.wrong_password(wrong.account_id, wrong.ip, now, net_policy);
    if (wrong.account_id != 0)
        log.info("wrong password for {} from {} ({} in a row)", wrong.account, wrong.ip, outcome.in_a_row);
    else if (outcome.ban == AppliedEvent::Ban::none)
        return; // nothing to write
    store::Job job;
    job.bytes = 128;
    job.body = [id = wrong.account_id, ip = wrong.ip, outcome, now](store::Database& on) -> Disk::Status {
        int known = 0;
        if (id != 0)
        {
            auto const counted = on.exec("UPDATE account SET failed_logins = ?1 WHERE account_id = ?2", outcome.failed_logins, id);
            if (!counted)
                return cm::unexpected(counted.error());
            known = *counted;
        }
        if (outcome.ban == AppliedEvent::Ban::ip) // never shortens one in place
            return db::ban_address(on, ip, now, outcome.expires_at, automatic_ban_author,
                std::format("{} wrong passwords from it", outcome.from_address), false).transform([](auto const&) {});
        if (outcome.ban == AppliedEvent::Ban::account && known != 0)
            return db::add_account_ban(on, id, now, outcome.expires_at, automatic_ban_author,
                std::format("{} wrong passwords in a row", outcome.in_a_row)).transform([](auto const&) {});
        return {};
    };
    job.done = [this, pending = outcome.pending](store::JobResult const& result) {
        if (pending != 0)
            accounts.ban_written(pending, result.status.has_value());
        if (!result.status)
            log.error("a wrong password was not recorded{}: {}", pending != 0 ? " (its ban is lifted)" : "",
                store::describe(result.status.error()));
    };
    disk->post(std::move(job));
    if (outcome.ban != AppliedEvent::Ban::none)
        log.warning("{} {} is banned for {} s: too many wrong passwords", outcome.ban == AppliedEvent::Ban::ip ? "address" : "account",
            outcome.ban == AppliedEvent::Ban::ip ? db::banned_range(wrong.ip) : wrong.account, net_policy.ban_time.count());
}

// Every minute: what has expired goes, from memory and from the database.
void LoginService::Impl::keep_house()
{
    housekeeping.expires_after(housekeeping_period);
    housekeeping.async_wait([this](error_code const& error) {
        if (error || stopping)
            return;
        auto const now = clock.unix_now();
        session_keys.purge(now);
        accounts.purge(now);
        store::Job job;
        job.body = [now](store::Database& on) -> Disk::Status {
            return on.exec("DELETE FROM ip_ban WHERE expires_at IS NOT NULL AND expires_at <= ?1", now).transform([](int) {});
        };
        job.done = [this](store::JobResult const& result) {
            if (!result.status)
                log.error("the bans that have expired were not removed: {}", store::describe(result.status.error()));
        };
        disk->post(std::move(job));
        keep_house();
    });
}

void LoginService::Impl::watch_threads()
{
    if (options.watchdog != nullptr)
    {
        control_watch = options.watchdog->watch("commands", options.limits.control);
        network_watch = options.watchdog->watch("logins", options.limits.network);
        writer_watch = options.watchdog->watch("database", options.limits.writer);
    }
    asio::post(io_control, [this] {
        control_beat();
        keep_house();
    });
    asio::post(io_net, [this] { network_beat(); });
}

void LoginService::Impl::control_beat()
{
    if (stopping)
        return;
    control_watch.pet();
    if (relay_door)
    {
        relay_door->look();
        worlds->look();
        for (auto const& realm : realms.realms())
        {
            auto const id = static_cast<std::uint8_t>(realm.id);
            realms.set_players(id, relay_door->connected() ? sessions->players(id) : 0);
        }
    }
    trash->look();
    control_timer.expires_after(std::min({longest_beat, options.beat, options.limits.control / 4}));
    control_timer.async_wait([this](error_code const& error) {
        if (!error)
            control_beat();
    });
}

// The network thread's, and the writer's as seen from here: it commits, tries again, or has nothing to do.
void LoginService::Impl::network_beat()
{
    if (stopping)
        return;
    network_watch.pet();
    auto const stats = disk->stats();
    if (stats.committed != last_committed || stats.retries != last_retries || stats.waiting_jobs == 0 ||
        stats.state.health != store::WriterHealth::healthy)
        writer_watch.pet();
    last_committed = stats.committed;
    last_retries = stats.retries;
    network_timer.expires_after(std::min({longest_beat, options.limits.network / 4, options.limits.writer / 4}));
    network_timer.async_wait([this](error_code const& error) {
        if (!error)
            network_beat();
    });
}

// Control thread: nobody comes in any more. One that stops is not watched: its supervisor counts its time.
void LoginService::Impl::do_stop()
{
    if (stopping.exchange(true))
        return;
    asio::post(io_net, [this] {
        login->stop();
        network_timer.cancel();
        network_watch = {};
        writer_watch = {};
    });
    api_server->stop();
    trash->stop();
    if (relay_door)
    {
        relay_door->stop();
        worlds->stop();
    }
    if (store_link)
        store_link->stop();
    housekeeping.cancel();
    port_timer.cancel();
    control_timer.cancel();
    control_watch = {};
}

LoginService::LoginService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

LoginService::~LoginService() = default;

cm::expected<std::unique_ptr<LoginService>, std::string> LoginService::open(LoginServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<LoginService>{new LoginService(std::move(impl))};
}

void LoginService::run()
{
    auto& impl = *m_impl;
    std::thread network{[&impl] { impl.io_net.run(); }};
    impl.io_control.run();
    network.join();
    impl.disk->stop();
    auto const& counters = impl.login->counters();
    impl.log.info("{} connections, {} logins, {} reconnects, {} wrong passwords, {} refused since the start", counters.connections,
        counters.logins, counters.reconnects, counters.wrong_passwords, counters.refused);
}

void LoginService::stop()
{
    asio::post(m_impl->io_control, [impl = m_impl.get()] { impl->do_stop(); });
}

asio::ip::tcp::endpoint LoginService::endpoint() const
{
    std::lock_guard const lock{m_impl->endpoint_mutex};
    return m_impl->endpoint;
}

std::uint16_t LoginService::relay_port() const
{
    return m_impl->relay_door ? m_impl->relay_door->endpoint().port() : std::uint16_t{0};
}

Disk& LoginService::disk() noexcept
{
    return *m_impl->disk;
}

int run_login(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    LoginServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.database = runtime.storage().database;
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.software = centre::ServiceHost::software;
    wanted.program_status = [&host] { return host->status(); };
    wanted.on_listening = [&host, &runtime](std::string const& why_not) {
        if (why_not.empty())
            host->ready();
        else
            runtime.not_ready(link::NotReadyCause::failed, std::format("the port of the game clients: {}", why_not));
    };
    wanted.on_log_level = [&runtime](Level level) { runtime.set_log_level(level); };
    wanted.first_realms = true;
    wanted.store = StoreLinkOptions{.host = runtime.directory().store.host,
        .port = runtime.directory().store.port,
        .key = runtime.keys().client,
        .centre_key = runtime.directory().centre_key,
        .software = std::string{centre::ServiceHost::software},
        .transport = runtime.transport()};
    if (auto const relay = runtime.keys().peer(link::ProcessKind::relay))
    {
        // On the machine itself, or where the directory says it is.
        error_code not_an_address;
        auto address = asio::ip::make_address(runtime.directory().login.host, not_an_address);
        if (not_an_address)
            address = asio::ip::address_v4::loopback();
        wanted.relay = RelayDoorOptions{.listen = {address, runtime.own_port().value_or(runtime.directory().login.port)},
            .key = runtime.keys().server,
            .relay = *relay,
            .map = runtime.keys().peer(link::ProcessKind::map),
            .software = std::string{centre::ServiceHost::software},
            .transport = runtime.transport()};
    }
    else
        host->log().warning("the key of the relay is not known: it cannot come");
    auto const service = LoginService::open(std::move(wanted));
    if (!service)
    {
        host->log().error("cannot start: {}", service.error());
        runtime.fail(link::NotReadyCause::failed, service.error());
        return 1;
    }
    std::thread waiter{[&] {
        static_cast<void>(runtime.wait());
        (*service)->stop();
    }};
    (*service)->run();
    runtime.request_stop(); // it ended by itself: the thread above too
    waiter.join();
    host->log().info("the login service stopped");
    return 0;
}

} // namespace cm::login
