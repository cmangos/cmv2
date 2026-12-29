// SPDX-License-Identifier: MIT
#include "vault/server/Bases.h"

#include "vault/db/Database.h"
#include "vault/db/Leases.h"

#include <cm/paths/Paths.h>
#include <cm/store/ReadPool.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <format>
#include <map>
#include <thread>
#include <utility>
#include <variant>

namespace cm::vault
{

namespace asio = boost::asio;
using Result = cm::expected<void, std::string>;

namespace
{

std::string for_people(store::Place place)
{
    if (auto* const server = std::get_if<store::ServerOptions>(&place))
        server->password.clear();
    return supervise::to_text(place);
}

// A base that is open.
struct Open
{
    std::unique_ptr<store::Writer> writer;
    std::unique_ptr<store::ReadPool> readers; // goes before the writer
    store::Ticket last = 0;

    void stop() const
    {
        writer->stop();
        readers->stop();
    }
};

struct Base
{
    std::string key; // its whole address
    store::Place place;
    std::string shown;
    std::unique_ptr<Open> open;
    std::string why_not = "it is being opened";
    bool opening = false;
};

cm::expected<Open, store::Error> start(store::Place const& place, BasesOptions const& options)
{
    Open out;
    auto writer = store::Writer::open(place, options.writer);
    if (!writer)
        return cm::unexpected(std::move(writer).error());
    out.writer = std::move(*writer);
    auto readers = store::ReadPool::open(place, {.readers = options.readers}, out.writer.get());
    if (!readers)
        return cm::unexpected(std::move(readers).error());
    out.readers = std::move(*readers);
    return out;
}

std::string kept_there(std::int64_t realm)
{
    return std::format("characters of an earlier realm {} are kept there: give this one another number (--id)", realm);
}

// A base of some realms: opened, brought to date, theirs. On the opener's thread.
cm::expected<Open, std::string> prepare(
    store::Place const& place, std::vector<RealmRow> const& realms, bool must_be_empty, BasesOptions const& options)
{
    auto opened = open_database(place, options.software, options.now());
    if (!opened)
        return cm::unexpected(store::describe(opened.error()));
    for (auto const& row : realms)
    {
        auto const used = has_characters(opened->db, row.realm);
        if (!used)
            return cm::unexpected(store::describe(used.error()));
        if (must_be_empty && *used)
            return cm::unexpected(kept_there(row.realm));
        auto const there = put_realm(opened->db, {row.realm, row.expansion, {}});
        if (!there)
            return cm::unexpected(store::describe(there.error()));
        if (!*there)
            return cm::unexpected(std::format("its realm {} is not the same one: another game, or its data are elsewhere", row.realm));
    }
    if (auto const era = begin_era(opened->db); !era)
        return cm::unexpected(store::describe(era.error()));
    auto started = start(place, options);
    if (!started)
        return cm::unexpected(store::describe(started.error()));
    return std::move(*started);
}

} // namespace

struct Bases::Impl
{
    Impl(asio::io_context& given_control, cm::log::Log& given_log, BasesOptions given)
        : control(given_control), log(given_log), options(std::move(given)), retry(given_control)
    {
    }

    struct Realm
    {
        RealmRow row;
        std::shared_ptr<Base> base;
    };

    asio::io_context& control;
    cm::log::Log& log;
    BasesOptions options;
    std::shared_ptr<Base> common;
    std::map<std::string, std::shared_ptr<Base>> bases; // by address, the common one included
    std::map<std::int64_t, Realm> realms;
    asio::steady_timer retry;
    bool stopped = false;

    asio::io_context opener_io{1};
    std::optional<asio::executor_work_guard<asio::io_context::executor_type>> opener_work;
    std::thread opener;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true); // false once stopped: what comes back is dropped

    // The control thread, for what comes back; nothing once all of this has stopped.
    store::Executor here()
    {
        return [this, still = alive](cm::move_only_function<void()> work) {
            asio::post(control, [still, work = std::move(work)]() mutable {
                if (*still)
                    work();
            });
        };
    }

    cm::expected<std::shared_ptr<Base>, std::string> base_at(std::string const& text)
    {
        if (text.empty())
            return common;
        auto place = supervise::parse_place(text, options.data_dir);
        if (!place)
            return cm::unexpected(place.error());
        if (auto const* server = std::get_if<store::ServerOptions>(&*place);
            server != nullptr && server->engine == store::Engine::postgresql && !store::has_postgresql())
            return cm::unexpected(std::string{"this build of cm cannot connect to PostgreSQL"});
        auto const key = supervise::to_text(*place);
        if (auto const known = bases.find(key); known != bases.end())
            return known->second;
        auto made = std::make_shared<Base>();
        made->key = key;
        made->shown = for_people(*place);
        made->place = std::move(*place);
        return made;
    }

    void open_later(std::shared_ptr<Base> const& base, std::vector<RealmRow> rows, bool must_be_empty, std::function<void(Result)> done)
    {
        base->opening = true;
        asio::post(opener_io, [this, base, rows = std::move(rows), must_be_empty, done = std::move(done), there = here()]() mutable {
            auto const result = std::make_shared<cm::expected<Open, std::string>>(prepare(base->place, rows, must_be_empty, options));
            there([base, result, done = std::move(done)] {
                base->opening = false;
                if (!*result)
                {
                    base->why_not = result->error();
                    return done(cm::unexpected(result->error()));
                }
                base->open = std::make_unique<Open>(std::move(**result));
                done({});
            });
        });
    }

    void open_those_that_are_not()
    {
        std::map<std::shared_ptr<Base>, std::vector<RealmRow>> wanted;
        for (auto const& [id, realm] : realms)
            if (realm.base && !realm.base->open && !realm.base->opening)
                wanted[realm.base].push_back(realm.row);
        for (auto& [base, rows] : wanted)
            open_later(base, std::move(rows), false, [this, base, before = base->why_not](Result const& result) {
                if (result)
                    log.info("the database {} is open", base->shown);
                else if (result.error() != before)
                    log.error("the database {} cannot be used, its realms wait: {}. Tried again every {} s", base->shown, result.error(),
                        std::chrono::duration_cast<std::chrono::seconds>(options.retry).count());
            });
    }

    void arm()
    {
        retry.expires_after(options.retry);
        retry.async_wait([this](boost::system::error_code const& error) {
            if (error || stopped)
                return;
            open_those_that_are_not();
            arm();
        });
    }

    // Why nothing can be done there now.
    [[nodiscard]] static std::optional<std::string> why_not(std::shared_ptr<Base> const& base)
    {
        if (!base)
            return "its place is not a valid one";
        if (!base->open)
            return base->why_not;
        auto const state = base->open->writer->state();
        if (state.health == store::WriterHealth::healthy)
            return std::nullopt;
        return std::format("it takes nothing now ({}{}{})", store::to_string(state.reason), state.detail.empty() ? "" : ": ", state.detail);
    }

    // The base of a realm, or `done` told why there is none now.
    std::shared_ptr<Base> usable(std::int64_t realm, Done& done)
    {
        auto const found = realms.find(realm);
        std::optional<std::string> why = found == realms.end() ? std::optional{std::format("no realm {} here", realm)} : why_not(found->second.base);
        if (!why)
            return found->second.base;
        refuse(std::format("the database of realm {}: {}", realm, *why), done);
        return nullptr;
    }
    void refuse(std::string why, Done& done)
    {
        here()([done = std::move(done), why = std::move(why)]() mutable {
            done(cm::unexpected(store::Error{store::ErrorKind::busy, 0, std::move(why)}));
        });
    }

    void write(std::shared_ptr<Base> const& base, Body body, Done done, std::optional<std::size_t> grouped = {})
    {
        store::Job job;
        job.urgent = !grouped; // somebody waits for it
        job.bytes = grouped.value_or(0);
        job.body = std::move(body);
        job.done = [done = std::move(done)](store::JobResult result) { done(std::move(result.status)); };
        job.executor = here();
        base->open->last = std::max(base->open->last, base->open->writer->post(std::move(job)));
    }
};

Bases::Bases(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Bases::~Bases() // NOLINT(bugprone-exception-escape): a thread that cannot be joined is the end
{
    stop();
}

cm::expected<std::unique_ptr<Bases>, store::Error> Bases::open(
    store::Place const& common, asio::io_context& control, cm::log::Log& log, BasesOptions options)
{
    auto impl = std::make_unique<Impl>(control, log, std::move(options));
    auto opened = open_database(common, impl->options.software, impl->options.now());
    if (!opened)
        return cm::unexpected(std::move(opened).error());
    auto const rows = realm_rows(opened->db);
    if (!rows)
        return cm::unexpected(rows.error());
    auto const held = begin_era(opened->db);
    if (!held)
        return cm::unexpected(held.error());
    if (*held != 0)
        log.info("{} characters were in the world at the last stop: as their last save left them", *held);
    auto started = start(common, impl->options);
    if (!started)
        return cm::unexpected(std::move(started).error());

    impl->common = std::make_shared<Base>();
    impl->common->key = supervise::to_text(common);
    impl->common->place = common;
    impl->common->shown = for_people(common);
    impl->common->open = std::make_unique<Open>(std::move(*started));
    impl->bases.emplace(impl->common->key, impl->common);
    for (auto const& row : *rows)
    {
        auto base = impl->base_at(row.place);
        if (!base)
            log.error("the data of realm {}: {}", row.realm, base.error());
        else
            impl->bases.emplace((*base)->key, *base);
        impl->realms.emplace(row.realm, Impl::Realm{row, base ? *base : nullptr});
    }
    impl->opener_work.emplace(impl->opener_io.get_executor());
    impl->opener = std::thread{[io = &impl->opener_io] { io->run(); }};
    impl->open_those_that_are_not();
    impl->arm();
    return std::unique_ptr<Bases>{new Bases(std::move(impl))};
}

void Bases::change(std::int64_t realm, Body body, Done done)
{
    if (auto const base = m_impl->usable(realm, done))
        m_impl->write(base, std::move(body), std::move(done));
}

void Bases::change_common(Body body, Done done)
{
    if (auto const why = Impl::why_not(m_impl->common))
        return m_impl->refuse(std::format("the common database: {}", *why), done);
    m_impl->write(m_impl->common, std::move(body), std::move(done));
}

void Bases::glance_common(Body body, Done done)
{
    m_impl->common->open->readers->read([body = std::move(body)](store::Database& db) { return body(db); },
        [done = std::move(done)](Status status) { done(std::move(status)); }, m_impl->here());
}

void Bases::look(std::int64_t realm, Body body, Done done)
{
    auto const base = m_impl->usable(realm, done);
    if (!base)
        return;
    base->open->readers->read([body = std::move(body)](store::Database& db) { return body(db); },
        [done = std::move(done)](Status status) { done(std::move(status)); }, m_impl->here(), base->open->last);
}

void Bases::save(std::int64_t realm, std::size_t bytes, Body body, Done done)
{
    auto const found = m_impl->realms.find(realm);
    if (found != m_impl->realms.end() && found->second.base && found->second.base->open)
        return m_impl->write(found->second.base, std::move(body), std::move(done), bytes);
    (void)m_impl->usable(realm, done); // says why not
}

std::vector<RealmState> Bases::realms() const
{
    std::vector<RealmState> out;
    for (auto const& [id, realm] : m_impl->realms)
        out.push_back({id, realm.row.expansion, realm.row.place.empty() || !realm.base ? std::string{} : realm.base->shown, Impl::why_not(realm.base)});
    return out;
}

std::vector<BaseState> Bases::bases() const
{
    std::vector<BaseState> out;
    auto const add = [&](std::shared_ptr<Base> const& base) {
        BaseState one;
        one.place = base->shown;
        one.common = base == m_impl->common;
        for (auto const& [id, realm] : m_impl->realms)
            if (realm.base == base)
                one.realms.push_back(id);
        one.why_not = Impl::why_not(base);
        if (base->open)
            one.writer = base->open->writer->stats();
        out.push_back(std::move(one));
    };
    add(m_impl->common);
    for (auto const& [key, base] : m_impl->bases)
        if (base != m_impl->common)
            add(base);
    return out;
}

store::WriterStats Bases::common_stats() const
{
    return m_impl->common->open->writer->stats();
}

bool Bases::knows(std::int64_t realm) const noexcept
{
    return m_impl->realms.contains(realm);
}

std::optional<link::Expansion> Bases::expansion(std::int64_t realm) const
{
    auto const found = m_impl->realms.find(realm);
    return found == m_impl->realms.end() ? std::nullopt : std::optional{found->second.row.expansion};
}

void Bases::place_realm(std::int64_t realm, link::Expansion expansion, std::string place, std::function<void(Result)> const& done)
{
    auto& impl = *m_impl;
    auto const say = [&impl, done](Result result) {
        impl.here()([done, result = std::move(result)]() mutable { done(std::move(result)); });
    };
    auto const found = impl.base_at(place);
    if (!found)
        return say(cm::unexpected(found.error()));
    auto const& base = *found;
    if (base == impl.common)
        place.clear(); // its own address, written in full
    if (auto const known = impl.realms.find(realm); known != impl.realms.end() && known->second.base != base)
        return say(cm::unexpected(std::format("realm {} has its data in {} already", realm,
            known->second.row.place.empty() || !known->second.base ? "the common database" : known->second.base->shown)));
    if (base->opening)
        return say(cm::unexpected(std::format("{} is being opened: try again in a moment", base->shown)));

    // Its place is ready: the common base says so from now on.
    auto const note = [this, realm, expansion, place, base, done] {
        auto const written = std::make_shared<bool>(false);
        change_common(
            [row = RealmRow{realm, expansion, place}, written](store::Database& db) -> Status {
                auto const used = has_characters(db, row.realm);
                if (!used)
                    return cm::unexpected(used.error());
                auto const put = *used ? cm::expected<bool, store::Error>{false} : put_realm(db, row);
                if (!put)
                    return cm::unexpected(put.error());
                *written = *put;
                return {};
            },
            [this, realm, expansion, place, base, done, written](Status const& status) {
                if (!status)
                    return done(cm::unexpected(store::describe(status.error())));
                if (!*written)
                    return done(cm::unexpected(kept_there(realm)));
                m_impl->bases.emplace(base->key, base);
                m_impl->realms.insert_or_assign(realm, Impl::Realm{RealmRow{realm, expansion, place}, base});
                done({});
            });
    };
    if (base == impl.common)
        return note();
    if (!base->open)
        return impl.open_later(base, {RealmRow{realm, expansion, {}}}, true, [note, done](Result const& ready) {
            if (!ready)
                return done(ready);
            note();
        });
    // Open already, for other realms.
    auto const refusal = std::make_shared<std::string>();
    impl.write(base,
        [realm, expansion, refusal](store::Database& db) -> Status {
            refusal->clear();
            auto const used = has_characters(db, realm);
            if (!used)
                return cm::unexpected(used.error());
            auto const put = *used ? cm::expected<bool, store::Error>{false} : put_realm(db, {realm, expansion, {}});
            if (!put)
                return cm::unexpected(put.error());
            if (!*put)
                *refusal = kept_there(realm);
            return {};
        },
        [note, done, refusal](Status const& status) {
            if (!status)
                return done(cm::unexpected(store::describe(status.error())));
            if (!refusal->empty())
                return done(cm::unexpected(*refusal));
            note();
        });
}

void Bases::change_game(std::int64_t realm, link::Expansion expansion, std::function<void(Result)> const& done)
{
    auto const known = m_impl->realms.find(realm);
    if (known != m_impl->realms.end() && known->second.row.expansion == expansion)
        return m_impl->here()([done] { done({}); });
    // Its own base first, where its characters are; then what the common one says of it.
    auto const refused = std::make_shared<bool>(false);
    auto const put = [realm, expansion, refused](std::string place) {
        return [row = RealmRow{realm, expansion, std::move(place)}, refused](store::Database& db) -> Status {
            auto const written = put_realm(db, row);
            if (!written)
                return cm::unexpected(written.error());
            *refused = !*written;
            return {};
        };
    };
    change(realm, put({}), [this, realm, expansion, put, refused, done](Status const& status) {
        if (!status)
            return done(cm::unexpected(store::describe(status.error())));
        if (*refused)
            return done(cm::unexpected(std::format("realm {} has characters: its game cannot change any more", realm)));
        change_common(put(m_impl->realms.at(realm).row.place), [this, realm, expansion, done](Status const& noted) {
            if (!noted)
                return done(cm::unexpected(store::describe(noted.error())));
            m_impl->realms.at(realm).row.expansion = expansion;
            done({});
        });
    });
}

void Bases::stop()
{
    auto& impl = *m_impl;
    if (std::exchange(impl.stopped, true))
        return;
    impl.retry.cancel();
    impl.opener_work.reset();
    if (impl.opener.joinable())
        impl.opener.join();
    for (auto const& [key, base] : impl.bases)
        if (base->open)
            base->open->stop();
    *impl.alive = false;
}

} // namespace cm::vault
