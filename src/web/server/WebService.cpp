// SPDX-License-Identifier: MIT
#include "web/server/WebService.h"

#include "web/db/Accounts.h"
#include "web/db/Database.h"
#include "web/db/Passwords.h"
#include "web/gamedata/GameData.h"
#include "web/server/Access.h"
#include "web/server/LogTail.h"
#include "web/server/Orders.h"
#include "web/server/Pages.h"
#include "web/server/ServerMap.h"
#include "web/server/Sessions.h"
#include "web/server/Watch.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Later.h>
#include <cm/admin/Services.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/store/Settings.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/async_result.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/json/array.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <thread>
#include <utility>
#include <variant>

namespace cm::web
{

namespace asio = boost::asio;
namespace json = boost::json;
using admin::ArgSpec;
using admin::ArgType;
using boost::system::error_code;
using cm::log::Level;

namespace
{

constexpr std::chrono::milliseconds longest_beat{1000};
// Passwords that wait to be looked at, from the page. Past it, one is told to come back: it would wait for seconds.
constexpr int max_hashing = 16;
// Questions about the game and pictures of it that wait: a page asks for some sixty at once.
constexpr int max_reading = 512;
constexpr std::string_view game_pictures = "/game/";
constexpr std::string_view cookie_name = "cm_session";

constexpr ArgSpec account_name{.name = "name", .type = ArgType::text, .help = "name of the account: letters, digits, '.', '_' or '-'",
    .required = true, .positional = true, .max_length = max_name};
constexpr std::array name_args{account_name};
constexpr std::array password_args{account_name,
    ArgSpec{.name = "password", .type = ArgType::password, .help = "its password, 8 characters at least", .required = true, .max_length = max_password}};
constexpr std::array<admin::CommandSpec, 4> own{{
    {"web.account.list", "who may open the administration page", {}, false},
    {"web.account.add", "one more account for the administration page (not one of a player)", password_args, true},
    {"web.account.password", "a new password for an account of the page; it is logged out everywhere", password_args, true},
    {"web.account.remove", "take an account of the page away; it is logged out at once", name_args, true},
}};
constexpr auto table = admin::with_generic_commands(own);

std::int64_t unix_now()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

HttpReply error_reply(unsigned status, std::string_view code)
{
    HttpReply out;
    out.status = status;
    out.body = json::serialize(json::object{{"error", code}});
    return out;
}

// What a service refused, or that it said nothing.
HttpReply refused_reply(admin::ApiError const& error, unsigned status = 0)
{
    HttpReply out;
    out.status = status != 0 ? status : error.code == admin::code::unavailable || error.code == "no_answer" ? 503 : 409;
    out.body = json::serialize(json::object{{"error", error.code}, {"message", error.message}});
    return out;
}

HttpReply text_reply(unsigned status, std::string text)
{
    HttpReply out;
    out.status = status;
    out.type = "text/plain; charset=utf-8";
    out.body = std::move(text);
    return out;
}

std::string_view token_in(HttpRequest const& request)
{
    auto cookies = request.header("cookie");
    while (!cookies.empty())
    {
        auto const end = std::min(cookies.find(';'), cookies.size());
        auto one = cookies.substr(0, end);
        cookies.remove_prefix(std::min(end + 1, cookies.size()));
        while (one.starts_with(' '))
            one.remove_prefix(1);
        if (one.starts_with(cookie_name) && one.substr(cookie_name.size()).starts_with('='))
            return one.substr(cookie_name.size() + 1);
    }
    return {};
}

// What came over the network, fit for one line of the log.
std::string shown(std::string_view text)
{
    return link::printable_text(text.substr(0, 64));
}

// The texts of a small JSON object; nothing if it is anything else.
std::optional<std::map<std::string, std::string, std::less<>>> texts_of(std::string_view body)
{
    error_code error;
    auto const value = json::parse(body, error, {}, {.max_depth = 2});
    if (error || !value.is_object())
        return std::nullopt;
    std::map<std::string, std::string, std::less<>> out;
    for (auto const& one : value.get_object())
    {
        if (!one.value().is_string())
            return std::nullopt;
        out[std::string{one.key()}] = std::string{std::string_view{one.value().get_string()}};
    }
    return out;
}

admin::ApiError api_error(Refusal const& refusal)
{
    if (auto const* why = std::get_if<Refused>(&refusal))
        switch (*why)
        {
        case Refused::taken: return admin::make_error(admin::code::conflict, "this name is taken");
        case Refused::unknown: return admin::make_error(admin::code::not_found, "no such account (cm web account list)");
        case Refused::last_one: return admin::make_error(admin::code::conflict, "it is the last one: nobody could open the page any more");
        }
    return admin::from_store(std::get<store::Error>(refusal));
}

} // namespace

std::span<const admin::CommandSpec> web_commands() noexcept
{
    return table;
}

struct WebService::Impl
{
    explicit Impl(WebServiceOptions given) : options(std::move(given)), log(*options.log)
    {
        if (!options.clock)
            options.clock = unix_now;
        if (!options.is_here)
            options.is_here = is_this_machine;
    }
    ~Impl()
    {
        workers.join();
        readers.join();
    }
    Impl(Impl const&) = delete;
    Impl& operator=(Impl const&) = delete;

    WebServiceOptions options;
    cm::log::Log& log;
    asio::io_context io{1};
    asio::thread_pool workers{1}; // what takes long: the keys of the passwords, the files of the page
    asio::thread_pool readers{1}; // the files of cm_extract: apart, for a search does not hold up who logs in
    crypto::SystemRandom random;  // no state: any thread
    std::unique_ptr<store::Database> db; // the start's connection; not used afterwards
    std::unique_ptr<store::Settings> settings;
    std::unique_ptr<store::Writer> writer;
    std::unique_ptr<admin::Dispatcher> dispatcher;
    std::unique_ptr<admin::ApiServer> api_server;
    std::unique_ptr<HttpServer> http;
    std::unique_ptr<Watch> watch;
    std::unique_ptr<Orders> orders;
    std::unique_ptr<LogTail> logs;
    // The last answer to each question of the pages that watch something (Order::watched): however many they are, a service is asked
    // once in half a period.
    struct Watched
    {
        std::shared_ptr<asio::steady_timer> coming; // it is being asked: cancelled when the answer is there
        std::chrono::steady_clock::time_point at;
        HttpReply reply;
    };
    std::map<std::string, Watched> watched;
    ServerMap map{std::chrono::milliseconds{0}};

    // The accounts, as the database has them: changed once a change is durable.
    std::map<std::int64_t, Account> accounts;
    Password nobody; // what an unknown name is compared with: it takes the same time
    Sessions sessions{{.on_put = [this](Session const& one) { save([one](store::Database& on) { return put_session(on, one); }); },
        .on_end = [this](Sessions::Key const& key) { save([key](store::Database& on) { return remove_session(on, key); }); }}};
    Attempts attempts;
    std::uint64_t refused_tries = 0; // since the last line of the log about them
    std::optional<std::chrono::steady_clock::time_point> refused_said_at;
    std::vector<std::string> names; // web.names
    std::vector<asio::ip::address> proxies; // web.proxies
    int hashing = 0;
    std::shared_ptr<GameData const> game;
    int reading = 0;

    std::shared_ptr<PageFiles const> files;
    std::uint64_t files_look = 0;
    std::string files_from;
    std::string why_no_files;

    std::optional<std::string> why_not_listening; // empty: it listens; nothing: not said yet
    asio::ip::tcp::endpoint endpoint;
    asio::steady_timer port_timer{io};
    asio::steady_timer beat_timer{io};
    asio::steady_timer files_timer{io};
    supervise::Watchdog::Watch thread_watch;
    std::atomic<bool> stopping{false};

    [[nodiscard]] cm::expected<void, std::string> open();
    [[nodiscard]] cm::expected<void, std::string> open_accounts(bool is_new);
    void add_commands();
    void add_account_commands();
    void apply_log_level() const;
    std::string read_proxies();
    std::vector<std::string> apply_setting(std::string_view key);
    void open_port();
    void say_listening(std::string why);
    void beat();
    void check_files();
    void do_stop();
    [[nodiscard]] json::object status() const;

    // --- Work done elsewhere, awaited ---
    // Each one is answered as soon as it is done, whatever waits behind it (a co_spawn there would go round the queue once more).
    // The work does not throw.
    template <class F>
    asio::awaitable<std::invoke_result_t<F&>> on_worker(F work)
    {
        return on(workers, std::move(work));
    }
    template <class F>
    asio::awaitable<std::invoke_result_t<F&>> on(asio::thread_pool& pool, F work)
    {
        using Out = std::invoke_result_t<F&>;
        co_return co_await asio::async_initiate<asio::use_awaitable_t<> const, void(Out)>(
            [&pool](auto handler, F given) {
                auto guard = asio::make_work_guard(asio::get_associated_executor(handler));
                asio::post(pool, [handler = std::move(handler), given = std::move(given), guard = std::move(guard)]() mutable {
                    auto const back = guard.get_executor();
                    asio::post(back, [handler = std::move(handler), out = given()]() mutable { std::move(handler)(std::move(out)); });
                    guard.reset();
                });
            },
            asio::use_awaitable, std::move(work));
    }
    // Written later, not waited for: a session is good while the disk is not.
    void save(std::function<cm::expected<void, store::Error>(store::Database&)> change);
    [[nodiscard]] bool can_write() const { return writer->state().health == store::WriterHealth::healthy; }
    // A change of the accounts: one job of the writer, durable once this is over.
    template <class T>
    asio::awaitable<cm::expected<T, admin::ApiError>> write(std::function<cm::expected<T, Refusal>(store::Database&)> change);

    // --- The accounts ---
    [[nodiscard]] Account const* find(std::string_view name) const;
    [[nodiscard]] bool has_default_password() const;
    asio::awaitable<admin::Result> add_new(std::string name, std::string password);
    asio::awaitable<cm::expected<void, admin::ApiError>> change_password(std::int64_t id, std::string password);
    asio::awaitable<admin::Result> remove(std::int64_t id);
    void end_sessions(std::int64_t account);

    // --- The page ---
    [[nodiscard]] std::optional<HttpReply> refused(HttpRequest const& request) const;
    [[nodiscard]] std::optional<HttpReply> refused_change(HttpRequest const& request) const;
    [[nodiscard]] bool is_first_password(HttpRequest const& request) const;
    asio::awaitable<HttpReply> answer(HttpRequest request);
    [[nodiscard]] cm::expected<HttpServer::Owner, HttpReply> admit(HttpRequest const& request);
    [[nodiscard]] HttpReply file(HttpRequest const& request) const;
    [[nodiscard]] HttpReply session(HttpRequest const& request);
    [[nodiscard]] HttpReply session_reply(Account const& account) const;
    [[nodiscard]] HttpReply open_session(Account const& account, HttpRequest const& request);
    [[nodiscard]] HttpReply logout(HttpRequest const& request);
    void say_refused_try(std::string const& from);
    asio::awaitable<HttpReply> login(HttpRequest request);
    asio::awaitable<HttpReply> own_password(HttpRequest request);
    asio::awaitable<HttpReply> order(HttpRequest request);
    asio::awaitable<HttpReply> watch_order(Order wanted);
    asio::awaitable<HttpReply> about_the_game(HttpRequest request);
    asio::awaitable<HttpReply> game_picture(HttpRequest request);
    void open_game();
    [[nodiscard]] HttpReply log_lines(HttpRequest const& request) const;
    asio::awaitable<std::optional<bool>> is_password(Password kept, std::string password);
};

// --- The start -------------------------------------------------------------------------------------------------------------------

cm::expected<void, std::string> WebService::Impl::open()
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
    names = split_names(settings->text(setting::names));
    if (auto const why = read_proxies(); !why.empty())
        log.error("{}", why);
    open_game();
    if (auto const read = open_accounts(opened->migration.from == 0); !read)
        return read;

    options.writer.on_state = [this](store::WriterState const& state) {
        if (state.health == store::WriterHealth::degraded)
            log.error("the database takes nothing now ({}: {}): the page is shown, no account changes", store::to_string(state.reason), state.detail);
        else if (state.health == store::WriterHealth::healthy)
            log.warning("the database can be written again");
    };
    auto started = store::Writer::open(options.database, std::move(options.writer));
    if (!started)
        return cm::unexpected("the database: " + store::describe(started.error()));
    writer = std::move(*started);

    auto const kept = read_sessions(*db);
    if (!kept)
        return cm::unexpected("the sessions: " + store::describe(kept.error()));
    sessions.load(*kept, options.clock());

    map = ServerMap{options.watch_period};
    watch = std::make_unique<Watch>(io,
        WatchOptions{.data_dir = options.data_dir, .period = options.watch_period, .patience = options.watch_patience}, [this](AllSeen const& seen) {
            http->send(json::serialize(json::object{{"default_password", has_default_password()}, {"map", map.draw(seen)}}));
        });
    orders = std::make_unique<Orders>(io, options.data_dir, options.order_patience);
    logs = std::make_unique<LogTail>(io,
        LogTailOptions{.data_dir = options.data_dir, .retry = options.logs_retry, .detail_for = options.logs_detail_for});
    http = std::make_unique<HttpServer>(io, log,
        HttpServer::Handlers{.answer = [this](HttpRequest request) { return answer(std::move(request)); },
            .admit = [this](HttpRequest const& request) { return admit(request); },
            .on_pages = [this](std::size_t pages) { watch->look(pages > 0); },
            .is_proxy = [this](asio::ip::address const& peer) { return is_one_of(peer, proxies); }},
        options.limits);
    add_commands();
    if (auto const listening = api_server->listen(admin::socket_path(options.data_dir, admin::Service::web)); !listening)
        return cm::unexpected(listening.error());
    if (options.watchdog != nullptr)
        thread_watch = options.watchdog->watch("page", std::chrono::seconds{60});
    asio::post(io, [this] {
        beat();
        check_files();
        logs->start();
        open_port();
    });
    return {};
}

cm::expected<void, std::string> WebService::Impl::open_accounts(bool is_new)
{
    auto const made = make_password("nobody", random, options.cost);
    if (!made)
        return cm::unexpected(std::string{"no key can be made from a password"});
    nobody = *made;
    auto read = read_accounts(*db);
    if (read && read->empty())
    {
        // The very first start (or one that was cut short).
        auto const password = make_password(default_password, random, options.cost);
        if (!password)
            return cm::unexpected(std::string{"no key can be made from a password"});
        auto const now = unix_now();
        auto const added = add_account(*db,
            {.id = 0, .name = std::string{default_name}, .password = *password, .has_default_password = true, .created_at = now, .changed_at = now});
        if (!added)
            return cm::unexpected("the first account: " + api_error(added.error()).message);
        read = read_accounts(*db);
    }
    if (!read)
        return cm::unexpected("the accounts: " + store::describe(read.error()));
    for (auto& one : *read)
        accounts.emplace(one.id, std::move(one));
    if (has_default_password())
        log.print(is_new ? Level::info : Level::warning, "the account {} still has the password it was made with: the page is served to this machine only, to change it. "
                  "To change it: cm web account password {}", default_name, default_name);
    return {};
}

void WebService::Impl::apply_log_level() const
{
    if (options.on_log_level)
        options.on_log_level(cm::log::parse_level(settings->text(setting::log_level)).value_or(Level::info));
}

// Empty, or why there are none.
std::string WebService::Impl::read_proxies()
{
    auto read = split_addresses(settings->text(setting::proxies));
    proxies = read ? std::move(*read) : std::vector<asio::ip::address>{};
    return read ? std::string{} : std::format("web.proxies: {}: no proxy is known", read.error());
}

void WebService::Impl::open_port()
{
    if (stopping)
        return;
    port_timer.cancel();
    auto const address = settings->text(setting::address);
    auto const listening = http->listen(address, static_cast<std::uint16_t>(settings->integer(setting::port)));
    if (listening)
    {
        endpoint = *listening;
        auto const where = endpoint.address().is_v6() ? std::format("[{}]:{}", endpoint.address().to_string(), endpoint.port())
                                                      : std::format("{}:{}", endpoint.address().to_string(), endpoint.port());
        log.info("the administration page: http://{}/", where);
        if (!endpoint.address().is_loopback())
            log.warning("the page is served beyond this machine, and passwords are not encrypted on the way: put it behind HTTPS");
        return say_listening({});
    }
    if (why_not_listening != listening.error())
        log.error("the page is not served: {}. Tried again every {} s; for another port: cm setting set web.port <port> --service web",
            listening.error(), std::chrono::duration_cast<std::chrono::seconds>(options.port_retry).count());
    say_listening(listening.error());
    port_timer.expires_after(options.port_retry);
    port_timer.async_wait([this](error_code const& error) {
        if (!error)
            open_port();
    });
}

void WebService::Impl::say_listening(std::string why)
{
    bool const changed = why_not_listening != why;
    why_not_listening = std::move(why);
    if (changed && options.on_listening)
        options.on_listening(*why_not_listening);
}

void WebService::Impl::beat()
{
    if (stopping)
        return;
    thread_watch.pet();
    // Those whose time is over, and nobody asked anything.
    sessions.close_those_over(options.clock());
    http->keep_pages([this, now = options.clock()](HttpServer::Owner const& key) { return sessions.is_open(key, now); });
    beat_timer.expires_after(longest_beat);
    beat_timer.async_wait([this](error_code const& error) {
        if (!error)
            beat();
    });
}

// The folder of the page, read again when it changes: it may be built while the service runs.
void WebService::Impl::check_files()
{
    if (stopping)
        return;
    auto const dir = (options.program_dir / cm::paths::from_utf8(settings->text(setting::pages))).lexically_normal();
    asio::post(workers, [this, dir, known = files_from == cm::paths::to_utf8(dir) ? std::optional{files_look} : std::nullopt] {
        auto const look = look_of(dir);
        if (known == look)
            return asio::post(io, [this] {
                files_timer.expires_after(options.pages_check);
                files_timer.async_wait([this](error_code const& error) {
                    if (!error)
                        check_files();
                });
            });
        asio::post(io, [this, dir, look, read = read_pages(dir)]() mutable {
            files_look = look;
            files_from = cm::paths::to_utf8(dir);
            if (read)
                files = std::make_shared<PageFiles const>(std::move(*read));
            else
            {
                files.reset();
                log.error("the page is not built: {}. It is looked for every {} s", read.error(),
                    std::chrono::duration_cast<std::chrono::seconds>(options.pages_check).count());
            }
            files_timer.expires_after(options.pages_check);
            files_timer.async_wait([this](error_code const& error) {
                if (!error)
                    check_files();
            });
        });
    });
}

void WebService::Impl::do_stop()
{
    if (stopping.exchange(true))
        return;
    api_server->stop();
    watch->stop();
    orders->stop();
    logs->stop();
    http->stop();
    port_timer.cancel();
    beat_timer.cancel();
    files_timer.cancel();
    thread_watch = {};
    writer->stop(); // what waits is answered, one way or the other
}

// --- Its own commands -------------------------------------------------------------------------------------------------------------

json::object WebService::Impl::status() const
{
    auto out = options.program_status ? options.program_status() : json::object{};
    out["service"] = admin::to_string(admin::Service::web);
    out["api_version"] = admin::version;
    out["pages"] = static_cast<std::int64_t>(http->pages());
    out["sessions"] = static_cast<std::int64_t>(sessions.size());
    if (why_not_listening && !why_not_listening->empty())
        out["not_listening"] = *why_not_listening;
    else
        out["listening"] = json::object{{"address", endpoint.address().to_string()}, {"port", std::int64_t{endpoint.port()}}};
    out["page_built"] = files != nullptr;
    out["this_machine_only"] = has_default_password() || endpoint.address().is_loopback();
    out["database"] = admin::database_place(options.database);
    auto const stats = writer->stats();
    out["writer"] = json::object{{"health", store::to_string(stats.state.health)}, {"reason", store::to_string(stats.state.reason)},
        {"detail", stats.state.detail}, {"waiting", static_cast<std::int64_t>(stats.waiting_jobs)},
        {"committed", static_cast<std::int64_t>(stats.committed)}, {"failed", static_cast<std::int64_t>(stats.failed_jobs)},
        {"retries", static_cast<std::int64_t>(stats.retries)}, {"commit_us_p50", static_cast<std::int64_t>(stats.commit_ms_p50 * 1000)},
        {"commit_us_p99", static_cast<std::int64_t>(stats.commit_ms_p99 * 1000)}};
    return out;
}

std::vector<std::string> WebService::Impl::apply_setting(std::string_view key)
{
    if (key == setting::log_level.key)
        apply_log_level();
    else if (key == setting::names.key)
        names = split_names(settings->text(setting::names));
    else if (key == setting::proxies.key)
    {
        if (auto why = read_proxies(); !why.empty())
            return {std::move(why)};
    }
    else if (key == setting::pages.key)
    {
        files_timer.cancel(); // one that is under way ends by itself, and looks at the new folder a little later
        check_files();
    }
    else if (key == setting::address.key || key == setting::port.key)
    {
        open_port();
        if (why_not_listening && !why_not_listening->empty())
            return {"the page is not served there: " + *why_not_listening};
        if (has_default_password() && !endpoint.address().is_loopback())
            return {std::format("served to this machine only until its first password is changed: cm web account password {}", default_name)};
    }
    return {};
}

void WebService::Impl::add_commands()
{
    dispatcher = std::make_unique<admin::Dispatcher>(admin::to_string(admin::Service::web), web_commands());
    add_account_commands();
    dispatcher->add("status", [this](admin::Args const&, admin::Caller const&) -> admin::Result { return status(); });
    admin::add_setting_commands(*dispatcher,
        admin::SettingsContext{.db = *db,
            .settings = *settings,
            .now = unix_now,
            .applies_live = {},
            .on_changed = [this](std::string_view key) { return apply_setting(key); },
            .write_later = [this](admin::SettingWrite write_it, std::function<void(cm::expected<void, store::Error>)> done) {
                if (!can_write())
                    return done(cm::unexpected(store::Error{store::ErrorKind::busy, 0, "the database cannot be written now"}));
                store::Job job;
                job.urgent = true;
                job.body = [write_it = std::move(write_it)](store::Database& on) { return write_it(on); };
                job.done = [done = std::move(done)](store::JobResult const& result) { done(result.status); };
                job.executor = [this](cm::move_only_function<void()> work) { asio::post(io, std::move(work)); };
                writer->post(std::move(job));
            }});
    dispatcher->set_observer([this](admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller,
                                 admin::Result const& result) {
        auto const about = args.text("name").value_or(args.text("key").value_or(std::string_view{}));
        log.print(command.writes ? Level::info : Level::debug, "command of {}: {}{}{}{}", caller.name, command.name, about.empty() ? "" : " ", shown(about),
            result ? std::string{} : std::format(": refused ({}: {})", result.error().code, result.error().message));
    });
    api_server = std::make_unique<admin::ApiServer>(io, *dispatcher, log);
}

void WebService::Impl::add_account_commands()
{
    dispatcher->add("web.account.list", [this](admin::Args const&, admin::Caller const&) -> admin::Result {
        json::array rows;
        for (auto const& [id, one] : accounts)
            rows.push_back(json::object{{"name", one.name}, {"default_password", one.has_default_password}, {"created_at", one.created_at},
                {"password_changed_at", one.changed_at}});
        return json::object{{"accounts", std::move(rows)}};
    });
    // The three others wait for a password's key or for the disk.
    using Work = std::function<asio::awaitable<admin::Result>(admin::Args const& args)>;
    auto const add = [this](std::string_view name, Work work) {
        dispatcher->add_async(name, [this, work = std::move(work)](admin::Args const& args, admin::Caller const&, admin::Dispatcher::Done done) {
            auto const later = admin::Later::start(io, std::move(done), "the database");
            asio::co_spawn(io, work(args), [later](std::exception_ptr const& thrown, admin::Result result) {
                later->answer(thrown ? cm::unexpected(admin::make_error(admin::code::internal, "unexpected failure")) : std::move(result));
            });
        });
    };
    auto const unknown = [] { return cm::unexpected(api_error(Refused::unknown)); };
    add("web.account.add", [this](admin::Args const& args) {
        return add_new(std::string{args.required_text("name")}, std::string{args.required_text("password")});
    });
    add("web.account.password", [this, unknown](admin::Args const& args) -> asio::awaitable<admin::Result> {
        return [](Impl* self, std::string name, std::string password, auto no_such) -> asio::awaitable<admin::Result> {
            auto const* const account = self->find(name);
            if (account == nullptr)
                co_return no_such();
            std::string const shown_name = account->name;
            auto const changed = co_await self->change_password(account->id, std::move(password));
            if (!changed)
                co_return cm::unexpected(changed.error());
            co_return json::object{{"name", shown_name}, {"changed", true}};
        }(this, std::string{args.required_text("name")}, std::string{args.required_text("password")}, unknown);
    });
    add("web.account.remove", [this, unknown](admin::Args const& args) -> asio::awaitable<admin::Result> {
        return [](Impl* self, std::string name, auto no_such) -> asio::awaitable<admin::Result> {
            auto const* const account = self->find(name);
            if (account == nullptr)
                co_return no_such();
            co_return co_await self->remove(account->id);
        }(this, std::string{args.required_text("name")}, unknown);
    });
}

// --- The accounts -----------------------------------------------------------------------------------------------------------------

template <class T>
asio::awaitable<cm::expected<T, admin::ApiError>> WebService::Impl::write(std::function<cm::expected<T, Refusal>(store::Database&)> change)
{
    using Out = cm::expected<T, admin::ApiError>;
    if (!can_write())
        co_return cm::unexpected(admin::make_error(admin::code::unavailable, "the database cannot be written now: try again later"));
    co_return co_await asio::async_initiate<asio::use_awaitable_t<> const, void(Out)>(
        [this](auto given_handler, std::function<cm::expected<T, Refusal>(store::Database&)> body) {
            using Handler = decltype(given_handler);
            struct Waiting
            {
                explicit Waiting(Handler given) : handler(std::move(given)), guard(asio::make_work_guard(asio::get_associated_executor(handler))) {}
                Handler handler;
                asio::executor_work_guard<asio::associated_executor_t<Handler>> guard;
                std::optional<cm::expected<T, Refusal>> result;
            };
            auto const waiting = std::make_shared<Waiting>(std::move(given_handler));
            store::Job job;
            job.urgent = true;
            job.body = [waiting, body = std::move(body)](store::Database& on) -> cm::expected<void, store::Error> {
                waiting->result.emplace(body(on));
                if (!*waiting->result)
                    if (auto const* error = std::get_if<store::Error>(&waiting->result->error()))
                        return cm::unexpected(*error);
                return {}; // a rule that refuses wrote nothing
            };
            job.done = [waiting](store::JobResult const& done) {
                auto const executor = waiting->guard.get_executor();
                asio::post(executor, [waiting, status = done.status]() mutable {
                    Out out = !status              ? Out{cm::unexpected(admin::from_store(status.error()))}
                              : !waiting->result   ? Out{cm::unexpected(admin::make_error(admin::code::internal, "it did not run"))}
                              : !*waiting->result  ? Out{cm::unexpected(api_error(waiting->result->error()))}
                                                   : [&]() -> Out {
                                                         if constexpr (std::is_void_v<T>)
                                                             return Out{};
                                                         else
                                                             return Out{**waiting->result};
                                                     }();
                    waiting->guard.reset();
                    std::move(waiting->handler)(std::move(out));
                });
            };
            writer->post(std::move(job));
        },
        asio::use_awaitable, std::move(change));
}

void WebService::Impl::save(std::function<cm::expected<void, store::Error>(store::Database&)> change)
{
    store::Job job;
    job.body = [change = std::move(change)](store::Database& on) { return change(on); };
    job.done = [this](store::JobResult const& result) {
        if (!result.status)
            log.warning("a session was not saved, and is forgotten at the next start: {}", store::describe(result.status.error()));
    };
    writer->post(std::move(job));
}

Account const* WebService::Impl::find(std::string_view name) const
{
    auto const key = name_key(name);
    for (auto const& [id, one] : accounts)
        if (name_key(one.name) == key)
            return &one;
    return nullptr;
}

bool WebService::Impl::has_default_password() const
{
    return std::ranges::any_of(accounts, [](auto const& one) { return one.second.has_default_password; });
}

void WebService::Impl::end_sessions(std::int64_t account)
{
    sessions.close_account(account);
    http->keep_pages([this, now = options.clock()](HttpServer::Owner const& key) { return sessions.is_open(key, now); });
}

asio::awaitable<admin::Result> WebService::Impl::add_new(std::string name, std::string password)
{
    if (!is_valid_name(name))
        co_return cm::unexpected(admin::make_error(admin::code::invalid_argument, "a name is 1 to 32 letters, digits, '.', '_' or '-'"));
    if (auto const problem = password_problem(password))
        co_return cm::unexpected(admin::make_error(admin::code::invalid_argument, std::format("password: {}", *problem)));
    auto const made = co_await on_worker([this, password = std::move(password)] { return make_password(password, random, options.cost); });
    if (!made)
        co_return cm::unexpected(admin::make_error(admin::code::internal, "no key could be made from the password"));
    auto const now = unix_now();
    Account account{.id = 0, .name = std::move(name), .password = *made, .has_default_password = false, .created_at = now, .changed_at = now};
    std::function<cm::expected<std::int64_t, Refusal>(store::Database&)> const change = [account](store::Database& on) { return add_account(on, account); };
    auto const id = co_await write(change);
    if (!id)
        co_return cm::unexpected(id.error());
    account.id = *id;
    json::object out{{"name", account.name}, {"created", true}};
    accounts.insert_or_assign(account.id, std::move(account));
    co_return out;
}

asio::awaitable<cm::expected<void, admin::ApiError>> WebService::Impl::change_password(std::int64_t id, std::string password)
{
    if (auto const problem = password_problem(password))
        co_return cm::unexpected(admin::make_error(admin::code::invalid_argument, std::format("password: {}", *problem)));
    auto const made = co_await on_worker([this, password = std::move(password)] { return make_password(password, random, options.cost); });
    if (!made)
        co_return cm::unexpected(admin::make_error(admin::code::internal, "no key could be made from the password"));
    auto const now = unix_now();
    std::function<cm::expected<void, Refusal>(store::Database&)> const change = [id, made = *made, now](store::Database& on) {
        return set_password(on, id, made, now);
    };
    if (auto const written = co_await write(change); !written)
        co_return cm::unexpected(written.error());
    if (auto const account = accounts.find(id); account != accounts.end())
    {
        account->second.password = *made;
        account->second.has_default_password = false;
        account->second.changed_at = now;
    }
    end_sessions(id);
    co_return cm::expected<void, admin::ApiError>{};
}

asio::awaitable<admin::Result> WebService::Impl::remove(std::int64_t id)
{
    std::function<cm::expected<void, Refusal>(store::Database&)> const change = [id](store::Database& on) { return remove_account(on, id); };
    if (auto const removed = co_await write(change); !removed)
        co_return cm::unexpected(removed.error());
    accounts.erase(id);
    end_sessions(id);
    co_return json::object{{"removed", true}};
}

// --- The page ---------------------------------------------------------------------------------------------------------------------

// Before anything else, for every request.
std::optional<HttpReply> WebService::Impl::refused(HttpRequest const& request) const
{
    if (has_default_password())
    {
        // Someone who came through a program of this machine that passes requests on is not on this machine.
        bool const passed_on = std::ranges::any_of(std::array<std::string_view, 4>{"forwarded", "x-forwarded-for", "x-real-ip", "via"},
            [&](std::string_view name) { return request.count(name) != 0; });
        if (passed_on || is_one_of(request.peer, proxies) || !options.is_here(request.peer, request.own))
            return text_reply(403, "This page is served to the machine of the server only, until its first password is changed.\n");
    }
    if (request.count("host") != 1 || !is_our_host(request.header("host"), names))
        return text_reply(421, "This server is not known by this name. Open it by its address, or add the name: "
                               "cm setting set web.names <name> --service web\n");
    return std::nullopt;
}

// For what changes something, or opens the WebSocket: from our page only.
std::optional<HttpReply> WebService::Impl::refused_change(HttpRequest const& request) const
{
    if (request.count("origin") > 1 || !is_same_origin(request.header("origin"), request.header("host")))
        return error_reply(403, "wrong_origin");
    return std::nullopt;
}

// Everybody knows the password an account was made with: it opens a session that can change it, and nothing else.
bool WebService::Impl::is_first_password(HttpRequest const& request) const
{
    auto const found = sessions.peek(token_in(request), options.clock());
    auto const account = found ? accounts.find(found->account) : accounts.end();
    return account != accounts.end() && account->second.has_default_password;
}

cm::expected<HttpServer::Owner, HttpReply> WebService::Impl::admit(HttpRequest const& request)
{
    if (auto no = refused(request))
        return cm::unexpected(std::move(*no));
    if (request.path != "/ws")
        return cm::unexpected(error_reply(404, "not_found"));
    if (auto no = refused_change(request))
        return cm::unexpected(std::move(*no));
    auto const session_found = sessions.find(token_in(request), options.clock());
    if (!session_found || !accounts.contains(session_found->account))
        return cm::unexpected(error_reply(401, "not_logged_in"));
    if (is_first_password(request))
        return cm::unexpected(error_reply(403, "first_password"));
    return session_found->key;
}

asio::awaitable<HttpReply> WebService::Impl::answer(HttpRequest request)
{
    if (auto no = refused(request))
        co_return std::move(*no);
    // From here on, the one who asks, for the tries and the log.
    std::vector<std::string_view> forwarded;
    for (auto const& [name, value] : request.headers)
        if (name == "x-forwarded-for")
            forwarded.push_back(value);
    request.peer = who_asks(request.peer, forwarded, proxies);
    if (request.method == "GET" || request.method == "HEAD")
    {
        if (request.path.starts_with(game_pictures) && is_first_password(request))
            co_return error_reply(403, "first_password");
        if (request.path.starts_with(game_pictures))
            co_return co_await game_picture(std::move(request));
        co_return request.path == "/api/session" ? session(request) : file(request);
    }
    if (request.method != "POST")
        co_return error_reply(405, "method_not_allowed");
    // A form or a script of another site can send none of this without asking first, and is refused then.
    if (request.header("x-cm-request") != "1" || !request.header("content-type").starts_with("application/json"))
        co_return error_reply(403, "not_from_the_page");
    if (auto no = refused_change(request))
        co_return std::move(*no);
    if (request.path == "/api/login")
        co_return co_await login(std::move(request));
    if (request.path == "/api/logout")
        co_return logout(request);
    if (request.path == "/api/password")
        co_return co_await own_password(std::move(request));
    if (is_first_password(request))
        co_return error_reply(403, "first_password");
    if (request.path == "/api/order")
        co_return co_await order(std::move(request));
    if (request.path == "/api/logs")
        co_return log_lines(request);
    if (request.path == "/api/game")
        co_return co_await about_the_game(std::move(request));
    co_return error_reply(404, "not_found");
}

// Asked every second by a page that shows them: nothing is logged of it, it would feed itself.
HttpReply WebService::Impl::log_lines(HttpRequest const& request) const
{
    auto const found = sessions.peek(token_in(request), options.clock());
    if (!found || !accounts.contains(found->account))
        return error_reply(401, "not_logged_in");
    error_code error;
    auto const value = json::parse(request.body, error, {}, {.max_depth = 2});
    auto const* const given = error ? nullptr : value.if_object();
    LogTail::Asked asked;
    if (given == nullptr)
        return error_reply(400, "bad_request");
    for (auto const& one : *given)
        if (one.key() == "detail" && one.value().is_bool())
            asked.detail = one.value().get_bool();
        else if ((one.key() == "run" || one.key() == "after") && one.value().is_int64())
            (one.key() == "run" ? asked.run : asked.after) = one.value().get_int64();
        else
            return error_reply(400, "bad_request");
    HttpReply out;
    out.body = json::serialize(logs->read(asked));
    return out;
}

void WebService::Impl::open_game()
{
    game = std::make_shared<GameData const>((options.data_dir / "client").lexically_normal()); // as the relay
}

asio::awaitable<HttpReply> WebService::Impl::about_the_game(HttpRequest request)
{
    auto const found = sessions.find(token_in(request), options.clock());
    if (!found || !accounts.contains(found->account))
        co_return error_reply(401, "not_logged_in");
    error_code error;
    auto question = json::parse(request.body, error, {}, {.max_depth = 2});
    if (error || !question.is_object())
        co_return error_reply(400, "bad_request");
    if (reading >= max_reading)
        co_return error_reply(503, "busy");
    ++reading;
    auto const answer = co_await on(readers, [data = game, asked = std::move(question.get_object())] {
        auto got = data->ask(asked);
        // Written out there too: it may be long.
        HttpReply out;
        if (!got)
            out.status = got.error().code == "bad_request" ? 400 : got.error().code == "not_found" ? 404 : 409;
        out.body = json::serialize(got ? *got : json::object{{"error", got.error().code}, {"message", got.error().message}});
        return out;
    });
    --reading;
    co_return answer;
}

asio::awaitable<HttpReply> WebService::Impl::game_picture(HttpRequest request)
{
    auto const found = sessions.peek(token_in(request), options.clock());
    if (!found || !accounts.contains(found->account))
        co_return error_reply(401, "not_logged_in");
    if (reading >= max_reading)
        co_return error_reply(503, "busy");
    ++reading;
    auto picture = co_await on(readers, [data = game, name = std::string{std::string_view{request.path}.substr(game_pictures.size())}] { return data->picture(name); });
    --reading;
    if (!picture)
        co_return error_reply(404, "not_found");
    HttpReply out;
    out.type = "image/png";
    out.body = std::move(*picture);
    out.headers.emplace_back("Cache-Control", "private, max-age=86400");
    co_return out;
}

HttpReply WebService::Impl::file(HttpRequest const& request) const
{
    if (!files)
        return text_reply(503, "The page is not there: it is the folder web, beside the program (web/dist in the sources: the build of cm copies it).\n"
                               "The server itself runs without it: cm status\n");
    auto const found = files->find(request.path);
    if (found == files->end())
        return text_reply(404, "Nothing here.\n");
    HttpReply out;
    out.type = found->second->type;
    out.shared = std::shared_ptr<std::string const>{found->second, &found->second->content};
    out.headers.emplace_back("Cache-Control", found->second->never_changes ? "public, max-age=31536000, immutable" : "no-cache");
    return out;
}

HttpReply WebService::Impl::session_reply(Account const& account) const
{
    HttpReply out;
    out.body = json::serialize(json::object{{"name", account.name}, {"default_password", has_default_password()},
        {"own_default_password", account.has_default_password}});
    return out;
}

HttpReply WebService::Impl::session(HttpRequest const& request)
{
    if (auto const found = sessions.find(token_in(request), options.clock()))
        if (auto const account = accounts.find(found->account); account != accounts.end())
            return session_reply(account->second);
    HttpReply out;
    out.body = json::serialize(json::object{{"name", nullptr}, {"default_password", has_default_password()}});
    return out;
}

HttpReply WebService::Impl::open_session(Account const& account, HttpRequest const& request)
{
    auto const opened = sessions.open(account.id, random, options.clock());
    if (!opened)
        return error_reply(500, "internal");
    auto out = session_reply(account);
    out.headers.emplace_back("Set-Cookie", std::format("{}={}; Path=/; HttpOnly; SameSite=Strict; Max-Age={}{}", cookie_name, opened->token,
                                               Sessions::longest,
                                               request.header("origin").starts_with("https:") ? "; Secure" : ""));
    return out;
}

HttpReply WebService::Impl::logout(HttpRequest const& request)
{
    if (auto const found = sessions.find(token_in(request), options.clock()))
    {
        sessions.close(found->key);
        http->keep_pages([this, now = options.clock()](HttpServer::Owner const& key) { return sessions.is_open(key, now); });
    }
    HttpReply out;
    out.body = "{}";
    out.headers.emplace_back("Set-Cookie", std::format("{}=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0", cookie_name));
    return out;
}

// Nothing: too many wait already.
asio::awaitable<std::optional<bool>> WebService::Impl::is_password(Password kept, std::string password)
{
    if (hashing >= max_hashing)
        co_return std::nullopt;
    ++hashing;
    bool const same = co_await on_worker([kept, password = std::move(password)] { return matches(kept, password); });
    --hashing;
    co_return same;
}

// One line now and then, however many they are: they would push everything else out of the log.
void WebService::Impl::say_refused_try(std::string const& from)
{
    ++refused_tries;
    auto const now = std::chrono::steady_clock::now();
    if (refused_said_at && now - *refused_said_at < options.refused_said_every)
        return;
    log.warning("the page: too many wrong passwords from {}{}", from,
        refused_tries == 1 ? std::string{} : std::format(" ({} tries refused since the last line)", refused_tries));
    refused_tries = 0;
    refused_said_at = now;
}

asio::awaitable<HttpReply> WebService::Impl::login(HttpRequest request)
{
    auto const given = texts_of(request.body);
    if (!given || given->size() != 2 || !given->contains("name") || !given->contains("password"))
        co_return error_reply(400, "bad_request");
    auto const& name = given->find("name")->second;
    auto const& password = given->find("password")->second;
    auto const from = request.peer.to_string();
    if (auto const wait = attempts.take(request.peer, Attempts::Clock::now()))
    {
        say_refused_try(from);
        auto out = error_reply(429, "too_many_attempts");
        out.headers.emplace_back("Retry-After", std::to_string(wait->count()));
        co_return out;
    }
    auto const* const known = find(name);
    auto const id = known != nullptr ? known->id : 0;
    auto const kept = known != nullptr ? known->password : nobody;
    auto const same = co_await is_password(kept, password);
    if (!same)
        co_return error_reply(503, "busy");
    // Looked up again: meanwhile, it may have been removed, or have another password.
    auto const account = accounts.find(id);
    if (!*same || account == accounts.end() || account->second.password != kept)
    {
        log.warning("the page: wrong name or password from {} ({})", from, shown(name));
        co_return error_reply(401, "wrong_name_or_password");
    }
    attempts.clear(request.peer);
    log.info("the page: {} logged in from {}", account->second.name, from);
    co_return open_session(account->second, request);
}

asio::awaitable<HttpReply> WebService::Impl::own_password(HttpRequest request)
{
    auto const found = sessions.find(token_in(request), options.clock());
    if (!found)
        co_return error_reply(401, "not_logged_in");
    auto account = accounts.find(found->account);
    if (account == accounts.end())
        co_return error_reply(401, "not_logged_in");
    auto const given = texts_of(request.body);
    if (!given || given->size() != 2 || !given->contains("current") || !given->contains("password"))
        co_return error_reply(400, "bad_request");
    if (password_problem(given->find("password")->second))
        co_return error_reply(400, given->find("password")->second == default_password ? "default_password" : "password_length");
    if (auto const wait = attempts.take(request.peer, Attempts::Clock::now()))
    {
        auto out = error_reply(429, "too_many_attempts");
        out.headers.emplace_back("Retry-After", std::to_string(wait->count()));
        co_return out;
    }
    auto const id = account->first;
    auto const kept = account->second.password;
    auto const same = co_await is_password(kept, given->find("current")->second);
    if (!same)
        co_return error_reply(503, "busy");
    account = accounts.find(id);
    if (account == accounts.end() || account->second.password != kept || !sessions.is_open(found->key, options.clock()))
        co_return error_reply(401, "not_logged_in");
    if (!*same)
        co_return error_reply(403, "wrong_password");
    attempts.clear(request.peer);
    auto const changed = co_await change_password(id, given->find("password")->second);
    if (!changed)
    {
        log.error("the page: a password was not changed: {}", changed.error().message);
        co_return error_reply(503, "not_written");
    }
    account = accounts.find(id);
    if (account == accounts.end())
        co_return error_reply(401, "not_logged_in");
    log.info("the page: {} changed their password from {}", account->second.name, request.peer.to_string());
    co_return open_session(account->second, request); // the others are over
}

// What changes the server: who asked it is in the log before it is done, and what came of it after.
asio::awaitable<HttpReply> WebService::Impl::order(HttpRequest request)
{
    auto wanted = read_order(request.body);
    bool const is_watched = wanted && wanted->watched;
    auto const found = is_watched ? sessions.peek(token_in(request), options.clock()) : sessions.find(token_in(request), options.clock());
    auto const account = found ? accounts.find(found->account) : accounts.end();
    if (account == accounts.end())
        co_return error_reply(401, "not_logged_in");
    if (is_watched)
        co_return co_await watch_order(std::move(*wanted));
    auto const who = std::format("{} from {}", account->second.name, request.peer.to_string());
    if (!wanted)
    {
        log.warning("the page: an order of {} was not taken: {}", who, wanted.error().message);
        co_return refused_reply(wanted.error(), 400);
    }
    auto const what = web::shown(*wanted);
    bool const only_reads = wanted->only_reads;
    log.print(only_reads ? Level::debug : Level::info, "the page: {} asks {}", who, what);
    auto const result = co_await orders->give(std::move(*wanted));
    if (!only_reads)
        watch->hurry();
    if (!result)
    {
        auto const& error = result.error();
        log.warning("the page: {} asked {}: {} ({})", who, what, link::printable_text(error.message), error.code);
        co_return refused_reply(error);
    }
    HttpReply out;
    out.body = json::serialize(json::object{{"data", *result}});
    co_return out;
}

asio::awaitable<HttpReply> WebService::Impl::watch_order(Order wanted)
{
    using Now = std::chrono::steady_clock;
    auto const key = wanted.name + json::serialize(wanted.args);
    for (;;)
    {
        auto const known = watched.find(key);
        if (known == watched.end())
            break;
        if (!known->second.coming)
        {
            if (Now::now() - known->second.at >= options.watch_period / 2)
                break;
            co_return known->second.reply;
        }
        auto const coming = known->second.coming;
        error_code cancelled;
        co_await coming->async_wait(asio::redirect_error(asio::use_awaitable, cancelled));
    }
    std::erase_if(watched, [now = Now::now()](auto const& one) { return !one.second.coming && now - one.second.at >= std::chrono::seconds{10}; });
    auto const coming = std::make_shared<asio::steady_timer>(io, Now::time_point::max());
    watched[key].coming = coming;
    auto const result = co_await orders->give(std::move(wanted));
    HttpReply out;
    if (result)
        out.shared = std::make_shared<std::string const>(json::serialize(json::object{{"data", *result}}));
    else
        out = refused_reply(result.error());
    watched[key] = {.coming = nullptr, .at = Now::now(), .reply = out};
    coming->cancel();
    co_return out;
}

// ----------------------------------------------------------------------------------------------------------------------------------

WebService::WebService(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

WebService::~WebService() = default;

cm::expected<std::unique_ptr<WebService>, std::string> WebService::open(WebServiceOptions options)
{
    auto impl = std::make_unique<Impl>(std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<WebService>{new WebService(std::move(impl))};
}

void WebService::run()
{
    m_impl->io.run();
}

void WebService::stop()
{
    asio::post(m_impl->io, [impl = m_impl.get()] { impl->do_stop(); });
}

int run_web(centre::ServiceOptions const& options)
{
    auto const host = centre::ServiceHost::open(options);
    if (!host)
        return 1;
    auto& runtime = host->runtime();
    WebServiceOptions wanted;
    wanted.data_dir = options.data_dir;
    wanted.database = runtime.storage().database;
    wanted.program_dir = cm::paths::executable_dir();
    wanted.log = &host->log();
    wanted.watchdog = &runtime.watchdog();
    wanted.software = centre::ServiceHost::software;
    wanted.program_status = [&host] { return host->status(); };
    wanted.on_log_level = [&runtime](Level level) { runtime.set_log_level(level); };
    wanted.on_listening = [&host, &runtime](std::string const& why_not) {
        if (why_not.empty())
            host->ready();
        else
            runtime.not_ready(link::NotReadyCause::failed, std::format("the port of the page: {}", why_not));
    };
    auto const service = WebService::open(std::move(wanted));
    if (!service)
    {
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
    host->log().info("the web service stopped");
    return 0;
}

} // namespace cm::web
