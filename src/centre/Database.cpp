// SPDX-License-Identifier: MIT
#include "Database.h"

#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/post.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <system_error>
#include <vector>

namespace cm::centre
{

namespace
{

// Dates are Unix seconds (UTC).
std::vector<store::Migration> migrations()
{
    using namespace store;
    auto const service = [] {
        auto column = text("service", 16);
        return column.one_of({"login", "store", "social"}).primary_key();
    };
    std::vector<Operation> first{
        create_table(table("setting", {text("setting_key", 128).primary_key(), text("value"), integer("updated_at")})),
        create_table(table("service_hold", {service(), integer("held_at")})),
        create_table(table("service_database", {service(), text("place").not_empty(), integer("updated_at")})),
        create_table(table("centre_reset",
            {integer("era").at_least(1).primary_key(), integer("reset_at"), text("cause"), integer("is_fall").between(0, 1),
                integer("halted").between(0, 1).default_value(0), integer("done_at").nullable(), integer("resumed_at").nullable()}))};
    for (auto& table : supervise::supervise_tables())
        first.push_back(create_table(std::move(table)));
    first.push_back(Step{[](Database& db) -> cm::expected<void, Error> {
        for (std::string const name : {"login", "store", "social"})
            if (auto const done = db.exec("INSERT INTO service_database (service, place, updated_at) VALUES (?1, ?2, 0)", name, name + ".db");
                !done)
                return cm::unexpected(done.error());
        return {};
    }});

    auto const service_or_web = [] {
        auto column = text("service", 16);
        return column.one_of({"login", "store", "social", "web"}).primary_key();
    };
    std::vector<Operation> web{change_column("service_hold", service_or_web()), change_column("service_database", service_or_web())};
    for (auto& change : supervise::supervise_changes_for_web())
        web.push_back(std::move(change));
    web.push_back(Step{[](Database& db) -> cm::expected<void, Error> {
        return db.exec("INSERT INTO service_database (service, place, updated_at) VALUES ('web', 'web.db', 0)").transform([](int) {});
    }});
    auto service_or_relay = text("service", 16);
    service_or_relay.one_of({"login", "store", "social", "web", "relay"}).primary_key();
    auto service_or_map = text("service", 16);
    service_or_map.one_of({"login", "store", "social", "web", "relay", "map"}).primary_key();
    return {{1, "the supervisor's tables", std::move(first)}, {2, "the web page is a service", std::move(web)},
        {3, "the relay is a service", {change_column("service_hold", std::move(service_or_relay))}},
        {4, "the map is a service", {change_column("service_hold", std::move(service_or_map))}}};
}

} // namespace

std::int64_t unix_now()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::span<const store::SettingDef> setting::all()
{
    static std::vector<store::SettingDef> const defs = [] {
        std::vector<store::SettingDef> out{directory_host, login_port, store_port, social_port, start_wait,
                                           stop_grace};
        for (auto const& def : supervise::setting_table())
            out.push_back(def);
        out.push_back(transport);
        out.push_back(log_level);
        out.push_back(log_dir);
        return out;
    }();
    return defs;
}

store::Schema CentreDb::schema()
{
    return store::Schema{application_id, migrations()};
}

cm::expected<std::unique_ptr<CentreDb>, std::string> CentreDb::open(const std::filesystem::path& data_dir,
                                                                    std::string_view binary_version)
{
    auto const file = data_dir / file_name;
    auto opened = store::Database::open(file);
    if (!opened)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), store::describe(opened.error())));
    // Private, whatever made it (it may hold passwords); the journal files SQLite made beside it too (it makes new ones like
    // the database).
    for (auto const* const beside : {"", "-wal", "-shm"})
    {
        auto path = file;
        path += beside;
        std::error_code error;
        if (!std::filesystem::exists(path, error))
            continue;
        if (auto const closed = cm::paths::make_private(path); !closed)
            return cm::unexpected(closed.error());
    }
    std::unique_ptr<CentreDb> centre{new CentreDb(std::move(*opened))};
    centre->m_file = file;
    auto const migrated = store::migrate(centre->m_db, schema(), {binary_version, unix_now(), true});
    if (!migrated)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), store::describe(migrated.error())));
    auto loaded = store::Settings::load(centre->m_db, setting::all());
    if (!loaded)
        return cm::unexpected(std::format("settings: {} (correct or delete its row in the `setting` table of {})",
                                          store::describe(loaded.error()), cm::paths::to_utf8(file)));
    centre->m_settings.emplace(std::move(*loaded));
    if (auto const read = centre->m_children.load(centre->m_db); !read)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), read.error()));
    return centre;
}

// --- The writes ---

CentreDb::~CentreDb()
{
    stop_writer();
}

cm::expected<void, std::string> CentreDb::start_writer(const boost::asio::any_io_executor& executor, cm::log::Log& log)
{
    store::WriterOptions options;
    options.cache_kib = 1024;
    options.min_free_bytes = std::uint64_t{1} << 20; // a few rows: until the very end
    options.on_state = [&log](store::WriterState const& state) {
        if (state.health == store::WriterHealth::degraded)
            log.error("supervisor.db takes nothing now ({}: {}): the services are supervised all the same, what is to be written waits",
                store::to_string(state.reason), state.detail);
        else if (state.health == store::WriterHealth::healthy)
            log.warning("supervisor.db can be written again");
    };
    auto writer = store::Writer::open(store::Place{m_file}, std::move(options));
    if (!writer)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(m_file), store::describe(writer.error())));
    m_executor = executor;
    m_log = &log;
    m_writer = std::move(*writer);
    return {};
}

void CentreDb::stop_writer()
{
    if (!m_writer)
        return;
    m_writer->stop();
    if (auto const lost = m_writer->stats().abandoned_jobs; lost > 0)
        m_log->error("supervisor.db: {} changes lost: it took nothing until the end", lost);
    m_writer.reset();
}

CentreDb::Written CentreDb::note(std::string what, Change change, std::function<void()> then)
{
    if (!m_writer)
    {
        auto written = change(m_db);
        if (then)
            then();
        return written;
    }
    store::Job job;
    job.urgent = static_cast<bool>(then);
    job.body = std::move(change);
    job.done = [log = m_log, what = std::move(what), then = std::move(then), executor = m_executor](store::JobResult const& result) mutable {
        if (!result.status)
            log->error("supervisor.db: cannot record {}: {}", what, store::describe(result.status.error()));
        if (then)
            boost::asio::post(executor, std::move(then));
    };
    m_writer->post(std::move(job));
    return {};
}

void CentreDb::ask(Change change, std::function<void(Written)> done)
{
    if (!m_writer)
        return done(change(m_db));
    if (auto const now = m_writer->state(); now.health != store::WriterHealth::healthy)
        return done(cm::unexpected(store::Error{store::ErrorKind::busy, 0,
            std::format("it cannot be written now ({}{}{}): try again later", store::to_string(now.reason), now.detail.empty() ? "" : ": ", now.detail)}));
    store::Job job;
    job.urgent = true;
    job.body = std::move(change);
    job.done = [done = std::move(done)](store::JobResult const& result) { done(result.status); };
    job.executor = [executor = m_executor](cm::move_only_function<void()> work) { boost::asio::post(executor, std::move(work)); };
    m_writer->post(std::move(job));
}

// --- What cm::supervise keeps ---

cm::expected<void, std::string> ChildrenWrittenLater::load(store::Database& from)
{
    supervise::DatabaseChildStore stored{from};
    auto const profiles = stored.profiles();
    auto const children = stored.children();
    auto const port = stored.listen_port();
    if (!profiles || !children || !port)
        return cm::unexpected((!profiles ? profiles.error() : !children ? children.error() : port.error()).message);
    for (auto const& one : *profiles)
        static_cast<void>(m_now.put_profile(one));
    for (auto const& one : *children)
        static_cast<void>(m_now.put_child(one));
    if (auto const& kept = *port; kept.has_value())
        static_cast<void>(m_now.set_listen_port(*kept));
    return {};
}

supervise::StoreResult<void> ChildrenWrittenLater::write(
    std::function<supervise::StoreResult<void>(supervise::ChildStore&)> change, std::function<void()> then)
{
    auto const written = m_db.note("a process", [change = std::move(change)](store::Database& on) -> CentreDb::Written {
        supervise::DatabaseChildStore stored{on};
        auto const done = change(stored);
        if (!done)
            return cm::unexpected(done.error().cause); // as it is: the writer tries again what the disk refused
        return {};
    }, std::move(then));
    if (!written)
        return cm::unexpected(supervise::StoreError{store::describe(written.error()), written.error()});
    return {};
}

supervise::StoreResult<void> ChildrenWrittenLater::put_profile(const supervise::Profile& profile)
{
    static_cast<void>(m_now.put_profile(profile));
    return write([profile](supervise::ChildStore& on) { return on.put_profile(profile); });
}

supervise::StoreResult<bool> ChildrenWrittenLater::remove_profile(std::string_view name)
{
    auto const was_there = m_now.remove_profile(name);
    auto const written = write([name = std::string{name}](supervise::ChildStore& on) -> supervise::StoreResult<void> {
        if (auto const removed = on.remove_profile(name); !removed)
            return cm::unexpected(removed.error());
        return {};
    });
    if (!written)
        return cm::unexpected(written.error());
    return was_there;
}

supervise::StoreResult<void> ChildrenWrittenLater::put_child(const supervise::ChildRecord& child)
{
    static_cast<void>(m_now.put_child(child));
    return write([child](supervise::ChildStore& on) { return on.put_child(child); });
}

supervise::StoreResult<void> ChildrenWrittenLater::put_child_then(const supervise::ChildRecord& child, std::function<void()> kept)
{
    static_cast<void>(m_now.put_child(child));
    return write([child](supervise::ChildStore& on) { return on.put_child(child); }, std::move(kept));
}

supervise::StoreResult<void> ChildrenWrittenLater::remove_child(std::uint64_t id)
{
    static_cast<void>(m_now.remove_child(id));
    return write([id](supervise::ChildStore& on) { return on.remove_child(id); });
}

supervise::StoreResult<void> ChildrenWrittenLater::set_listen_port(std::uint16_t port)
{
    static_cast<void>(m_now.set_listen_port(port));
    return write([port](supervise::ChildStore& on) { return on.set_listen_port(port); });
}

// --- The rest ---

cm::expected<supervise::Settings, std::string> CentreDb::supervision() const
{
    std::map<std::string, std::string> stored;
    for (auto const& entry : m_settings->entries()) // NOLINT(bugprone-unchecked-optional-access): open() loads them
        if (!entry.is_default)
            stored.emplace(std::string{entry.def->key}, entry.value);
    return supervise::make_settings(stored, "cm");
}

cm::expected<std::set<std::string, std::less<>>, std::string> CentreDb::holds()
{
    auto rows = m_db.query("SELECT service FROM service_hold");
    if (!rows)
        return cm::unexpected(store::describe(rows.error()));
    std::set<std::string, std::less<>> out;
    while (true)
    {
        auto const row = rows->next();
        if (!row)
            return cm::unexpected(store::describe(row.error()));
        if (!*row)
            return out;
        out.emplace(rows->text(0));
    }
}

CentreDb::Change CentreDb::hold(std::vector<std::string> services, bool held)
{
    return [services = std::move(services), held, now = unix_now()](store::Database& on) -> Written {
        for (auto const& service : services)
            if (auto const done = held ? on.upsert("service_hold", "service", "held_at", service, now)
                                       : on.exec("DELETE FROM service_hold WHERE service = ?1", service);
                !done)
                return cm::unexpected(done.error());
        return {};
    };
}

cm::expected<std::optional<store::Place>, std::string> CentreDb::stored_place(
    const std::filesystem::path& data_dir, std::string_view service)
{
    auto const file = data_dir / file_name;
    std::error_code error;
    if (!std::filesystem::exists(file, error))
        return std::nullopt; // no centre here yet: the default place
    auto opened = store::Database::open(file, store::OpenOptions{.create = false, .read_only = true});
    if (!opened)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), store::describe(opened.error())));
    CentreDb centre{std::move(*opened)};
    auto const stored = centre.database_of(service);
    if (!stored)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), stored.error()));
    auto place = supervise::parse_place(*stored, data_dir);
    if (!place)
        return cm::unexpected(std::format("{}: {}", cm::paths::to_utf8(file), place.error()));
    return std::optional{std::move(*place)};
}

cm::expected<std::string, std::string> CentreDb::database_of(std::string_view service)
{
    auto rows = m_db.query("SELECT place FROM service_database WHERE service = ?1", service);
    if (!rows)
        return cm::unexpected(store::describe(rows.error()));
    auto const row = rows->next();
    if (!row)
        return cm::unexpected(store::describe(row.error()));
    if (!*row)
        return cm::unexpected(std::format("no row for {} (table service_database)", service));
    return rows->text(0);
}

CentreDb::Change CentreDb::place_database(std::string service, std::string place)
{
    return [service = std::move(service), place = std::move(place), now = unix_now()](store::Database& on) -> Written {
        auto const done = on.exec("UPDATE service_database SET place = ?1, updated_at = ?2 WHERE service = ?3", place, now, service);
        if (!done)
            return cm::unexpected(done.error());
        if (*done != 1)
            return cm::unexpected(store::Error{store::ErrorKind::sql, 0, std::format("no service {}", service)});
        return {};
    };
}

cm::expected<std::vector<CentreReset>, std::string> CentreDb::resets(std::size_t latest)
{
    auto rows = m_db.query("SELECT era, reset_at, cause, is_fall, halted, done_at, resumed_at FROM centre_reset ORDER BY "
                           "era DESC LIMIT ?1",
                           static_cast<std::int64_t>(latest));
    if (!rows)
        return cm::unexpected(store::describe(rows.error()));
    std::vector<CentreReset> out;
    while (true)
    {
        auto const row = rows->next();
        if (!row)
            return cm::unexpected(store::describe(row.error()));
        if (!*row)
            break;
        out.push_back(CentreReset{static_cast<std::uint64_t>(rows->int64(0)), rows->int64(1), rows->text(2),
                                  rows->int64(3) != 0, rows->int64(4) != 0, rows->optional_int64(5),
                                  rows->optional_int64(6)});
    }
    std::ranges::reverse(out);
    return out;
}

CentreDb::Change CentreDb::add_reset(CentreReset reset)
{
    return [reset = std::move(reset)](store::Database& on) -> Written {
        return on.exec("INSERT INTO centre_reset (era, reset_at, cause, is_fall, halted) VALUES (?1, ?2, ?3, ?4, ?5)",
                     static_cast<std::int64_t>(reset.era), reset.at, reset.cause, reset.fall ? 1 : 0, reset.halted ? 1 : 0)
            .transform([](int) {});
    };
}

CentreDb::Change CentreDb::reset_done(std::uint64_t era, std::int64_t at)
{
    return [era, at](store::Database& on) -> Written {
        return on.exec("UPDATE centre_reset SET done_at = ?1 WHERE era = ?2 AND done_at IS NULL", at, static_cast<std::int64_t>(era))
            .transform([](int) {});
    };
}

CentreDb::Change CentreDb::reset_resumed(std::uint64_t era, std::int64_t at)
{
    return [era, at](store::Database& on) -> Written {
        return on.exec("UPDATE centre_reset SET resumed_at = ?1 WHERE era = ?2", at, static_cast<std::int64_t>(era)).transform([](int) {});
    };
}

} // namespace cm::centre
