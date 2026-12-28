// SPDX-License-Identifier: MIT
#include <cm/admin/Generic.h>

#include <cm/paths/Paths.h>
#include <cm/store/Connection.h>

#include <boost/json/array.hpp>
#include <boost/json/string.hpp>

#include <condition_variable>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace cm::admin
{

namespace json = boost::json;

namespace
{

constexpr std::string_view applies_now = "now";
constexpr std::string_view applies_next_start = "next_start";

cm::unexpected<ApiError> fail(std::string_view code, std::string message)
{
    return cm::unexpected(make_error(code, std::move(message)));
}

// The four commands share one context (the handlers keep it alive).
class SettingCommands
{
public:
    explicit SettingCommands(SettingsContext context) noexcept : m_context(std::move(context)) {}

    static void register_all(Dispatcher& dispatcher, std::shared_ptr<SettingCommands> const& commands)
    {
        auto const add = [&](std::string_view name, Result (SettingCommands::*method)(Args const&)) {
            dispatcher.add(name, [commands, method](Args const& args, Caller const&) { return ((*commands).*method)(args); });
        };
        add("setting.get", &SettingCommands::get);
        add("setting.set", &SettingCommands::set);
        add("setting.reset", &SettingCommands::reset);
        add("setting.list", &SettingCommands::list);
    }

private:
    // Holds the context's lock, if it has one.
    class Guard
    {
    public:
        explicit Guard(std::mutex* mutex)
        {
            if (mutex != nullptr)
                m_lock = std::unique_lock{*mutex};
        }

    private:
        std::unique_lock<std::mutex> m_lock;
    };

    [[nodiscard]] bool applies_live(std::string_view key) const
    {
        return !m_context.applies_live || m_context.applies_live(key);
    }

    // The change, on the table and on the running settings: on `db` at once, or through the service's writer. There,
    // the write changes a copy of the settings, which replaces the running ones once it is durable (never before: a
    // write the disk refuses changes nothing).
    using Change = std::function<cm::expected<void, store::Error>(store::Settings&, store::Database&)>;

    cm::expected<void, store::Error> apply(Change change)
    {
        if (!m_context.write)
        {
            Guard const guard{m_context.lock};
            return change(m_context.settings, m_context.db);
        }
        struct Pending
        {
            explicit Pending(store::Settings settings) : base(std::move(settings)) {}

            std::mutex mutex;
            store::Settings const base;
            std::optional<store::Settings> result;
            bool cancelled = false; // the command answered with an error: a later run writes nothing
        };
        std::shared_ptr<Pending> pending;
        {
            Guard const guard{m_context.lock};
            pending = std::make_shared<Pending>(m_context.settings);
        }
        auto const written = m_context.write([pending, change = std::move(change)](
                                                 store::Database& db) -> cm::expected<void, store::Error> {
            std::lock_guard const lock{pending->mutex};
            if (pending->cancelled)
                return {};
            auto copy = pending->base; // every run starts from the same settings
            if (auto const done = change(copy, db); !done)
                return done;
            pending->result = std::move(copy);
            return {};
        });
        std::lock_guard const lock{pending->mutex};
        if (!written)
        {
            pending->cancelled = true; // a writer that answers late (degraded, then back) runs it for nothing
            return written;
        }
        auto& result = pending->result;
        if (!result)
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0, "the write was not run"});
        Guard const guard{m_context.lock};
        m_context.settings = std::move(*result);
        return {};
    }

    [[nodiscard]] cm::expected<json::object, ApiError> entry(std::string_view key) const
    {
        for (auto const& entry : m_context.settings.entries())
        {
            if (entry.def->key == key)
                return setting_json(entry, applies_live(key));
        }
        return fail(code::not_found, std::format("unknown setting '{}' (setting.list lists them)", key));
    }

    Result get(Args const& args)
    {
        Guard const guard{m_context.lock};
        auto out = entry(args.required_text("key"));
        if (!out)
            return cm::unexpected(out.error());
        return *out;
    }

    Result changed(std::string_view key)
    {
        Guard const guard{m_context.lock};
        auto out = entry(key);
        if (!out)
            return cm::unexpected(out.error());
        json::array warnings;
        if (m_context.on_changed)
        {
            for (auto const& warning : m_context.on_changed(key))
                warnings.push_back(json::string{warning});
        }
        if (!warnings.empty())
            (*out)["warnings"] = std::move(warnings);
        return *out;
    }

    Result set(Args const& args)
    {
        auto const key = args.required_text("key");
        if (m_context.settings.find(key) == nullptr)
            return fail(code::not_found, std::format("unknown setting '{}' (setting.list lists them)", key));
        auto const* const def = m_context.settings.find(key);
        auto value = store::normalise_setting(*def, args.required_text("value"));
        if (!value) // checked here, before anything is written
            return fail(code::invalid_argument, value.error().message);
        auto const now = m_context.now ? m_context.now() : 0;
        auto const done = apply([key = std::string{key}, value = std::move(*value), now](
                                    store::Settings& settings, store::Database& db) {
            return settings.set(db, key, value, now);
        });
        if (!done)
        {
            if (done.error().kind == store::ErrorKind::invalid_setting)
                return fail(code::invalid_argument, done.error().message);
            return cm::unexpected(from_store(done.error()));
        }
        return changed(key);
    }

    Result reset(Args const& args)
    {
        auto const key = args.required_text("key");
        if (m_context.settings.find(key) == nullptr)
            return fail(code::not_found, std::format("unknown setting '{}' (setting.list lists them)", key));
        auto const done = apply([key = std::string{key}](store::Settings& settings, store::Database& db) {
            return settings.reset(db, key);
        });
        if (!done)
            return cm::unexpected(from_store(done.error()));
        return changed(key);
    }

    // NOLINTNEXTLINE(readability-make-member-function-const): the signature of every command
    Result list(Args const& /*args*/)
    {
        Guard const guard{m_context.lock};
        json::array settings;
        for (auto const& entry : m_context.settings.entries())
            settings.push_back(setting_json(entry, applies_live(entry.def->key)));
        json::array unknown;
        for (auto const& key : m_context.settings.unknown_keys())
            unknown.push_back(json::string{key});
        return json::object{{"settings", std::move(settings)}, {"unknown", std::move(unknown)}};
    }

    SettingsContext m_context;
};

} // namespace

json::object setting_json(store::Settings::Entry const& entry, bool applies_live)
{
    auto const& def = *entry.def;
    json::value updated_at = nullptr;
    if (entry.updated_at)
        updated_at = *entry.updated_at;
    json::object out{{"key", def.key}, {"value", entry.value}, {"default", def.default_value},
        {"is_default", entry.is_default}, {"type", store::to_string(def.type)}, {"description", def.description},
        {"updated_at", std::move(updated_at)}, {"applies", applies_live ? applies_now : applies_next_start}};
    if (def.type == store::SettingType::integer)
    {
        out["min"] = def.min;
        out["max"] = def.max;
    }
    if (!def.choices.empty())
    {
        json::array choices;
        for (auto const& choice : def.choices)
            choices.push_back(json::string{choice});
        out["choices"] = std::move(choices);
    }
    return out;
}

void add_setting_commands(Dispatcher& dispatcher, SettingsContext context)
{
    SettingCommands::register_all(dispatcher, std::make_shared<SettingCommands>(std::move(context)));
}

SettingWriter through_writer(store::Writer& writer, std::chrono::milliseconds wait)
{
    return [&writer, wait](SettingWrite write) -> cm::expected<void, store::Error> {
        if (auto const state = writer.state(); state.health != store::WriterHealth::healthy)
        {
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0,
                std::format("the database cannot be written now ({}{}{})", store::to_string(state.reason),
                    state.detail.empty() ? "" : ": ", state.detail)});
        }
        struct Answer
        {
            std::mutex mutex;
            std::condition_variable cv;
            std::optional<cm::expected<void, store::Error>> status;
        };
        auto const answer = std::make_shared<Answer>();
        store::Job job;
        job.urgent = true; // a caller waits
        job.body = [write = std::move(write)](store::Database& db) { return write(db); };
        job.done = [answer](store::JobResult result) {
            std::lock_guard const lock{answer->mutex};
            if (result.status && result.batch == 0)
                result.status = cm::unexpected(store::Error{store::ErrorKind::busy, 0, "not committed"});
            answer->status = std::move(result.status);
            answer->cv.notify_all();
        };
        writer.post(std::move(job));
        std::unique_lock lock{answer->mutex};
        if (!answer->cv.wait_for(lock, wait, [&] { return answer->status.has_value(); }))
        {
            return cm::unexpected(store::Error{store::ErrorKind::busy, 0,
                std::format("the database did not answer within {} ms (the change may still be written)", wait.count())});
        }
        return std::move(*answer->status);
    };
}

void add_status_command(Dispatcher& dispatcher, StatusContext context)
{
    dispatcher.add("status", [context = std::move(context), service = std::string{dispatcher.service()}](
                                 Args const&, Caller const&) -> Result {
        json::object out;
        if (context.service_part)
        {
            auto part = context.service_part();
            if (!part)
                return cm::unexpected(std::move(part).error());
            out = std::move(*part);
        }
        out["service"] = service;
        out["api_version"] = version;
        if (context.db != nullptr)
        {
            auto database = database_status(*context.db, context.schema);
            if (!database)
                return cm::unexpected(std::move(database).error());
            out["database"] = std::move(*database);
        }
        return out;
    });
}

cm::expected<json::object, ApiError> database_status(store::Database& db, store::Schema const& schema)
{
    auto const version_now = store::schema_version(db);
    if (!version_now)
        return cm::unexpected(from_store(version_now.error()));
    // Numbers as signed integers throughout, as a parser of the reply would read them.
    json::object out{{"engine", store::to_string(db.engine())}, {"schema", std::int64_t{*version_now}},
        {"latest_schema", std::int64_t{store::latest_version(schema)}}};
    if (db.engine() != store::Engine::sqlite)
        return out;
    out["path"] = cm::paths::to_utf8(db.path());
    std::error_code ec;
    if (auto const size = std::filesystem::file_size(db.path(), ec); !ec)
        out["size"] = static_cast<std::int64_t>(size);
    if (auto const size = store::journal_bytes(db.path()))
        out["journal_size"] = static_cast<std::int64_t>(*size);
    return out;
}

ApiError from_store(store::Error const& error)
{
    switch (error.kind)
    {
    case store::ErrorKind::busy:
        return make_error(code::unavailable, "the database is busy: try again");
    case store::ErrorKind::constraint:
        return make_error(code::conflict, std::format("refused by the database: {}", error.message));
    default:
        return make_error(code::internal, std::format("database: {}", store::describe(error)));
    }
}

} // namespace cm::admin
