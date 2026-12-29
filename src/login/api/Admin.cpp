// SPDX-License-Identifier: MIT
#include "login/api/Admin.h"

#include "login/api/Commands.h"
#include "login/db/Accounts.h"
#include "login/db/Database.h"
#include "login/db/Image.h"
#include "login/db/Rows.h"
#include "login/db/Settings.h"
#include "login/db/Trash.h"
#include "login/protocol/Builds.h"

#include <cm/crypto/Srp6.h>
#include <cm/crypto/Totp.h>
#include <cm/link/Limits.h>

#include <boost/asio/ip/address.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <memory>
#include <set>
#include <utility>

namespace cm::login::api
{

namespace json = boost::json;
namespace code = admin::code;

namespace
{

using admin::ApiError;
using admin::Args;
using admin::Caller;
using admin::from_store;
using admin::make_error;

constexpr std::size_t totp_secret_bytes = 20; // 160 bits, as RFC 4226 recommends
constexpr std::int64_t default_list_limit = 100;
constexpr std::int64_t default_ban_list_limit = 1000;
// Each program of the realm applies live what it can of its game settings, the rest at its next start.
constexpr std::string_view applies_live_or_next_start = "live_or_next_start";

// --- Errors and database helpers ------------------------------------------------------------------------------

cm::unexpected<ApiError> fail(std::string_view code, std::string message)
{
    return cm::unexpected(make_error(code, std::move(message)));
}

cm::unexpected<ApiError> fail(store::Error const& error)
{
    return cm::unexpected(from_store(error));
}

template <class... Args>
cm::expected<int, ApiError> exec(store::Database& db, std::string_view sql, Args const&... args)
{
    auto const done = db.exec(sql, args...);
    if (!done)
        return fail(done.error());
    return *done;
}

template <class... Args>
cm::expected<std::optional<std::int64_t>, ApiError> scalar(store::Database& db, std::string_view sql, Args const&... args)
{
    auto const value = db.scalar_int64(sql, args...);
    if (!value)
        return fail(value.error());
    return *value;
}

// Calls on_row(statement) for each row.
template <class F>
cm::expected<void, ApiError> for_rows(cm::expected<store::Statement, store::Error> statement, F&& on_row)
{
    if (auto const read = db::each_row(std::move(statement), std::forward<F>(on_row)); !read)
        return fail(read.error());
    return {};
}

// Runs `body` (→ Result) as one unit: undone when it fails.
template <class F>
Result in_transaction(store::Database& db, F&& body)
{
    return db::atomically(db, std::forward<F>(body), [](store::Error const& error) { return from_store(error); });
}

json::value optional_value(std::optional<std::int64_t> value)
{
    if (value)
        return *value;
    return nullptr;
}

json::value column_or_null(store::Statement const& row, int column)
{
    return optional_value(row.optional_int64(column));
}

// --- Checks ---------------------------------------------------------------------------------------------------

bool all_digits(std::string_view text) noexcept
{
    return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

bool printable_ascii(std::string_view text, char low) noexcept
{
    return std::ranges::all_of(text, [low](char c) { return c >= low && c <= '~'; });
}

cm::expected<std::string, ApiError> account_name(std::string_view given)
{
    auto name = crypto::srp6::upper_latin(given);
    // ':' would mix the name with the password (SRP6); the clients take '@' for another kind of account and cut a name at '#'.
    if (name.empty() || !printable_ascii(name, '!') || name.find_first_of(":@#") != std::string::npos)
        return fail(code::invalid_argument, "name: letters, digits and punctuation (ASCII), no space, no ':', no '@' and no '#'");
    return name;
}

// The argument `clients`, when it is given.
cm::expected<std::optional<AllowedClients>, ApiError> allowed_clients(Args const& args)
{
    auto const words = args.text("clients");
    if (!words)
        return std::nullopt;
    auto const given = AllowedClients::parse(*words);
    if (!given)
        return fail(code::invalid_argument, "clients: classic, tbc, wotlk, several of them with commas, or any");
    return given;
}

// ["classic", "tbc"]; ["any"] for an account that is not limited.
json::array clients_json(std::string_view stored)
{
    json::array out;
    auto const words = stored.empty() ? std::string_view{"any"} : stored;
    for (std::size_t at = 0; at < words.size();)
    {
        auto const end = std::min(words.find(' ', at), words.size());
        out.emplace_back(words.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

cm::expected<void, ApiError> check_password(std::string_view password)
{
    if (password.empty() || !printable_ascii(password, ' '))
        return fail(code::invalid_argument, "password: 1 to 16 ASCII characters (what the game clients can type)");
    return {};
}

// --- Lookups --------------------------------------------------------------------------------------------------

struct Ref
{
    std::int64_t id = 0;
    std::string name;
    std::optional<std::int64_t> deleted_at{}; // of an account in the trash
    bool erasing = false;
};

cm::expected<Ref, ApiError> find_account(store::Database& db, std::string_view given)
{
    auto const name = crypto::srp6::upper_latin(given);
    std::optional<Ref> found;
    auto const read = for_rows(db.query("SELECT account_id, username, deleted_at, is_erasing FROM account WHERE username = ?", name),
        [&](store::Statement const& row) { found = Ref{row.int64(0), row.text(1), row.optional_int64(2), row.int64(3) != 0}; });
    if (!read)
        return cm::unexpected(read.error());
    if (!found)
        return fail(code::not_found, std::format("no account {}", name));
    return *found;
}

cm::unexpected<ApiError> in_the_trash(Ref const& account)
{
    if (account.erasing)
        return fail(code::conflict, std::format("{} is being erased", account.name));
    return fail(code::conflict, std::format("{} is in the trash (cm account restore {})", account.name, account.name));
}

// One that is not in the trash: nothing else of one that is there can change.
cm::expected<Ref, ApiError> find_live_account(store::Database& db, std::string_view given)
{
    auto found = find_account(db, given);
    if (found && found->deleted_at)
        return in_the_trash(*found);
    return found;
}

cm::expected<Ref, ApiError> find_realm(store::Database& db, std::string_view given)
{
    std::optional<Ref> found;
    auto const on_row = [&](store::Statement const& row) {
        if (!found)
            found = Ref{row.int64(0), row.text(1)};
    };
    cm::expected<void, ApiError> read;
    std::int64_t id = 0;
    if (all_digits(given) && given.size() <= 3)
    {
        std::from_chars(given.data(), given.data() + given.size(), id);
        read = for_rows(db.query("SELECT realm_id, name FROM realm WHERE realm_id = ?", id), on_row);
    }
    else
        // Names are unique ignoring case (realm.name_key).
        read = for_rows(db.query("SELECT realm_id, name FROM realm WHERE name_key = ?", db::ascii_lower(given)),
            on_row);
    if (!read)
        return cm::unexpected(read.error());
    if (!found)
        return fail(code::not_found, std::format("no realm '{}'", given));
    return *found;
}

// --- Accounts -------------------------------------------------------------------------------------------------

cm::expected<json::object, ApiError> account_json(store::Database& db, std::int64_t id, std::int64_t now)
{
    json::object out;
    auto read = for_rows(db.query("SELECT account_id, username, security_level, clients, email, created_at, is_locked, "
                                  "locked_ip, muted_until, flags, CASE WHEN totp_secret <> '' THEN 1 ELSE 0 END, "
                                  "failed_logins, last_locale, last_os, last_platform FROM account "
                                  "WHERE account_id = ?",
                             id),
        [&](store::Statement const& row) {
            out["id"] = row.int64(0);
            out["name"] = row.text_view(1);
            out["gm"] = row.int64(2);
            out["clients"] = clients_json(row.text_view(3));
            out["email"] = row.text_view(4);
            out["created_at"] = row.int64(5);
            out["locked"] = row.int64(6) != 0;
            out["locked_ip"] = row.text_view(7);
            out["mute_until"] = column_or_null(row, 8);
            out["muted"] = row.optional_int64(8).value_or(0) > now;
            out["flags"] = row.int64(9);
            out["totp"] = row.int64(10) != 0;
            out["failed_logins"] = row.int64(11);
            out["last_locale"] = row.text_view(12);
            out["last_os"] = row.text_view(13);
            out["last_platform"] = row.text_view(14);
        });
    if (!read)
        return cm::unexpected(read.error());
    if (out.empty())
        return fail(code::not_found, std::format("no account with id {}", id));

    json::array bans;
    read = for_rows(db.query("SELECT ban_id, created_at, expires_at, author, reason FROM account_ban WHERE account_id = ? "
                             "AND lifted_at IS NULL AND (expires_at IS NULL OR expires_at > ?) "
                             "ORDER BY ban_id",
                        id, now),
        [&](store::Statement const& row) {
            bans.push_back(json::object{{"id", row.int64(0)}, {"created_at", row.int64(1)},
                {"expires_at", column_or_null(row, 2)}, {"author", row.text_view(3)}, {"reason", row.text_view(4)}});
        });
    if (!read)
        return cm::unexpected(read.error());
    out["banned"] = !bans.empty();
    out["bans"] = std::move(bans);

    json::value last_logon = nullptr;
    read = for_rows(db.query("SELECT logged_at, ip FROM account_logon WHERE account_id = ? "
                             "ORDER BY logged_at DESC, logon_id DESC LIMIT 1",
                        id),
        [&](store::Statement const& row) {
            last_logon = json::object{{"at", row.int64(0)}, {"ip", row.text_view(1)}};
        });
    if (!read)
        return cm::unexpected(read.error());
    out["last_logon"] = std::move(last_logon);
    return out;
}

// The address the account last logged in from, if any.
cm::expected<std::optional<std::string>, ApiError> last_logon_ip(store::Database& db, std::int64_t id)
{
    std::optional<std::string> ip;
    auto const read = for_rows(db.query("SELECT ip FROM account_logon WHERE account_id = ? "
                                        "ORDER BY logged_at DESC, logon_id DESC LIMIT 1",
                                   id),
        [&](store::Statement const& row) { ip = row.text(0); });
    if (!read)
        return cm::unexpected(read.error());
    return ip;
}

std::string uri_component(std::string_view text)
{
    std::string out;
    for (char const c : text)
    {
        auto const byte = static_cast<unsigned char>(c);
        bool const unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '-' || c == '.' || c == '_' || c == '~';
        if (unreserved)
            out.push_back(c);
        else
            out += std::format("%{:02X}", byte);
    }
    return out;
}

// --- Realms ---------------------------------------------------------------------------------------------------

cm::expected<std::string, ApiError> realm_name(std::string_view name)
{
    if (name.empty() || name.find_first_not_of(' ') == std::string_view::npos || all_digits(name))
        return fail(code::invalid_argument, "name: a realm name, not empty and not only digits");
    // The clients put a space in place of these characters, drop the spaces and dots at the end, then look for the realm by the
    // name that is left: it would not be found, or another one would.
    if (name.find_first_of(R"("*/:<>?\|)") != std::string_view::npos)
        return fail(code::invalid_argument, R"(name: none of " * / : < > ? \ | (the game clients change them))");
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.')
        return fail(code::invalid_argument, "name: no space at either end, and no dot at the end (the game clients drop them)");
    return std::string{name};
}

cm::expected<std::string, ApiError> realm_address(std::string_view address)
{
    bool const valid = !address.empty() && std::ranges::all_of(address, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
    });
    if (!valid)
        return fail(code::invalid_argument, "address: a host name or an IPv4 address (the port is separate)");
    return std::string{address};
}

cm::expected<std::string, ApiError> realm_builds(std::string_view text)
{
    std::string out;
    std::size_t words = 0;
    std::size_t position = 0;
    while (position < text.size())
    {
        auto const start = text.find_first_not_of(' ', position);
        if (start == std::string_view::npos)
            break;
        auto const end = std::min(text.find(' ', start), text.size());
        auto const word = text.substr(start, end - start);
        position = end;
        ++words;
        auto const builds = parse_builds(word);
        if (!all_digits(word) || builds.size() != 1 || !find_accepted_build(builds.front()))
            return fail(code::invalid_argument, std::format("builds: '{}' is not a client build that can log in "
                                                            "(5875, 6005, 6141, 8606, 12340...)",
                                                    word));
        if (!out.empty())
            out.push_back(' ');
        out += std::to_string(builds.front());
    }
    if (words == 0 && !text.empty())
        return fail(code::invalid_argument, "builds: build numbers separated by spaces");
    return out;
}

// A realm name already taken (ignoring case) by another realm.
cm::expected<void, ApiError> check_realm_name_free(store::Database& db, std::string_view name, std::int64_t except_id)
{
    auto const taken = scalar(db, "SELECT realm_id FROM realm WHERE name_key = ? AND realm_id <> ?",
        db::ascii_lower(name), except_id);
    if (!taken)
        return cm::unexpected(taken.error());
    if (auto const id = taken->value_or(0); id != 0) // realm ids start at 1
        return fail(code::conflict, std::format("realm {} is already named '{}'", id, name));
    return {};
}

cm::expected<json::object, ApiError> realm_json(store::Database& db, std::int64_t id)
{
    std::string stored_builds;
    if (auto const builds = for_rows(db.query("SELECT build FROM realm_build WHERE realm_id = ? ORDER BY build", id),
            [&](store::Statement const& row) {
                stored_builds += (stored_builds.empty() ? "" : " ") + std::to_string(row.int64(0));
            });
        !builds)
        return cm::unexpected(builds.error());
    json::object out;
    auto const read = for_rows(
        db.query("SELECT realm_id, name, expansion, realm_type, timezone, flags, allowed_security, address, port, is_online, "
                 "(SELECT count(*) FROM realm_setting s WHERE s.realm_id = realm.realm_id), state, max_players FROM realm WHERE realm_id = ?",
            id),
        [&](store::Statement const& row) {
            out["id"] = row.int64(0);
            out["name"] = row.text_view(1);
            out["expansion"] = row.int64(2);
            out["type"] = row.int64(3);
            out["timezone"] = row.int64(4);
            out["flags"] = row.int64(5);
            out["allowed_security"] = row.int64(6);
            out["address"] = row.text_view(7);
            out["port"] = row.int64(8);
            out["builds"] = stored_builds;
            auto served = parse_builds(stored_builds);
            if (served.empty())
                served = default_builds(row.int64(2));
            json::array builds;
            for (auto const build : served)
                builds.push_back(std::int64_t{build});
            out["served_builds"] = std::move(builds);
            out["online"] = row.int64(9) != 0;
            out["settings"] = row.int64(10);
            out["state"] = row.text_view(11);
            out["max_players"] = row.int64(12);
        });
    if (!read)
        return cm::unexpected(read.error());
    if (out.empty())
        return fail(code::not_found, std::format("no realm {}", id));
    return out;
}

// The address of a realm as the clients get it, "host:port": one over the limit, and they drop the whole realm list.
constexpr std::size_t max_realm_address = 31;

cm::expected<void, ApiError> check_realm_address(store::Database& db, std::int64_t id)
{
    std::string address;
    if (auto const read = for_rows(db.query("SELECT address, port FROM realm WHERE realm_id = ?", id),
            [&](store::Statement const& row) { address = std::format("{}:{}", row.text_view(0), row.int64(1)); });
        !read)
        return cm::unexpected(read.error());
    if (address.size() > max_realm_address)
        return fail(code::invalid_argument,
            std::format("address: {} is {} characters long with its port, {} at most (over that, the game clients show no realm "
                        "at all)",
                address, address.size(), max_realm_address));
    return {};
}

// The realm fields given to realm.create / realm.set, written to the realm `id`.
cm::expected<int, ApiError> write_realm_fields(store::Database& db, std::int64_t id, Args const& args)
{
    db::note_realms(); // the login's memory takes the realms again
    int changed = 0;
    auto const set = [&](std::string_view sql, auto const& value) -> cm::expected<void, ApiError> {
        auto const done = exec(db, sql, value, id);
        if (!done)
            return cm::unexpected(done.error());
        ++changed;
        return {};
    };
    cm::expected<void, ApiError> done;
    if (auto const value = args.integer("expansion"); value && done)
        done = set("UPDATE realm SET expansion = ? WHERE realm_id = ?", *value);
    if (auto const value = args.integer("type"); value && done)
        done = set("UPDATE realm SET realm_type = ? WHERE realm_id = ?", *value);
    if (auto const value = args.integer("timezone"); value && done)
        done = set("UPDATE realm SET timezone = ? WHERE realm_id = ?", *value);
    if (auto const value = args.integer("flags"); value && done)
        done = set("UPDATE realm SET flags = ? WHERE realm_id = ?", *value & realm_flag::specify_build);
    if (auto const value = args.integer("state"); value && done)
        done = set("UPDATE realm SET state = ? WHERE realm_id = ?", realm_state_names.at(static_cast<std::size_t>(*value)));
    if (auto const value = args.integer("max_players"); value && done)
        done = set("UPDATE realm SET max_players = ? WHERE realm_id = ?", *value);
    if (auto const value = args.integer("allowed_security"); value && done)
        done = set("UPDATE realm SET allowed_security = ? WHERE realm_id = ?", *value);
    if (auto const value = args.text("address"); value && done)
    {
        auto const address = realm_address(*value);
        if (!address)
            return cm::unexpected(address.error());
        done = set("UPDATE realm SET address = ? WHERE realm_id = ?", *address);
    }
    if (auto const value = args.integer("port"); value && done)
        done = set("UPDATE realm SET port = ? WHERE realm_id = ?", *value);
    if (auto const value = args.text("builds"); value && done)
    {
        auto const builds = realm_builds(*value);
        if (!builds)
            return cm::unexpected(builds.error());
        // The builds are rows of realm_build: replaced as a whole.
        if (auto const cleared = exec(db, "DELETE FROM realm_build WHERE realm_id = ?", id); !cleared)
            return cm::unexpected(cleared.error());
        auto wanted = parse_builds(*builds);
        std::ranges::sort(wanted);
        wanted.erase(std::ranges::unique(wanted).begin(), wanted.end());
        for (auto const build : wanted)
        {
            if (auto const added = exec(db, "INSERT INTO realm_build (realm_id, build) VALUES (?, ?)", id,
                    std::int64_t{build});
                !added)
                return cm::unexpected(added.error());
        }
        ++changed;
    }
    if (auto const value = args.boolean("online"); value && done)
        done = set("UPDATE realm SET is_online = ? WHERE realm_id = ?", *value);
    if (done && (args.has("address") || args.has("port")))
        done = check_realm_address(db, id);
    if (!done)
        return cm::unexpected(done.error());
    return changed;
}

cm::expected<std::string, ApiError> realm_setting_key(std::string_view key)
{
    bool const valid = !key.empty() && std::ranges::all_of(key, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
               c == '-';
    });
    if (!valid)
        return fail(code::invalid_argument, "key: letters, digits, '.', '_' and '-'");
    // Keys are stored in lower case.
    return db::ascii_lower(key);
}

// --- The commands ---------------------------------------------------------------------------------------------
//
// Each has two halves. The first runs on the service's thread, with the arguments: what can be refused without the database, and
// what needs the settings, the clock or the random source. It gives the second, the handler, which holds all it needs: it runs
// where the database is, later, maybe more than once.

using Handler = std::function<Result(store::Database&)>;
using Prepared = cm::expected<Handler, ApiError>;

cm::expected<crypto::srp6::Credentials, ApiError> credentials_of(
    std::string_view name, std::string_view password, crypto::RandomSource& random)
{
    if (auto const checked = check_password(password); !checked)
        return cm::unexpected(checked.error());
    auto const credentials = crypto::srp6::make_credentials(name, password, random);
    if (!credentials)
        return fail(code::internal, "cannot compute the password verifier");
    return *credentials;
}

// Memory takes the account's row again, and the server is told.
void account_written(AdminEvents* events, std::int64_t id, bool deleted = false)
{
    db::note_account(static_cast<std::uint32_t>(id));
    if (events != nullptr)
        events->account_changed(id, deleted);
}

class Admin
{
public:
    explicit Admin(AdminContext& context) noexcept : m_context(context) {}

    // Each handler holds the Admin: it lives as long as the dispatcher keeps them.
    static void register_all(admin::Dispatcher& dispatcher, std::shared_ptr<Admin> const& admin)
    {
        auto const add = [&](std::string_view name, Prepared (Admin::*prepare)(Args const&, Caller const&) const,
                             bool forgets_session_key = false) {
            auto const* const spec = admin::find_command(login_commands(), name);
            if (spec == nullptr)
                return; // not in the table: the tests look for it
            dispatcher.add_async(name, [admin, prepare, spec, forgets_session_key](
                                           Args const& args, Caller const& caller, admin::Dispatcher::Done done) {
                auto handler = ((*admin).*prepare)(args, caller);
                if (!handler)
                    return done(cm::unexpected(std::move(handler).error()));
                if (forgets_session_key)
                    done = [admin, account = crypto::srp6::upper_latin(args.required_text("name")),
                               done = std::move(done)](Result result) {
                        if (result && admin->m_context.forget_session_key)
                            admin->m_context.forget_session_key(account); // durable now: no reconnect with the old key
                        done(std::move(result));
                    };
                if (spec->name == "account.erase" || spec->name == "account.empty_trash")
                    done = [admin, done = std::move(done)](Result result) {
                        if (result && admin->m_context.on_erase)
                            admin->m_context.on_erase();
                        done(std::move(result));
                    };
                admin->run(*spec, std::move(*handler), std::move(done));
            });
        };
        add("account.create", &Admin::account_create);
        add("account.delete", &Admin::account_delete, true);
        add("account.restore", &Admin::account_restore);
        add("account.erase", &Admin::account_erase, true);
        add("account.empty_trash", &Admin::account_empty_trash);
        add("account.password", &Admin::account_password, true);
        add("account.set", &Admin::account_set);
        add("account.show", &Admin::account_show);
        add("account.history", &Admin::account_history);
        add("account.list", &Admin::account_list);
        add("account.totp", &Admin::account_totp);
        add("ban.account", &Admin::ban_account);
        add("ban.ip", &Admin::ban_ip);
        add("ban.lift", &Admin::ban_lift);
        add("ban.list", &Admin::ban_list);
        dispatcher.add_async("realm.create",
            [admin](Args const& args, Caller const&, admin::Dispatcher::Done done) { create_realm(admin, args, std::move(done)); });
        dispatcher.add_async("realm.set",
            [admin](Args const& args, Caller const&, admin::Dispatcher::Done done) { set_realm(admin, args, std::move(done)); });
        add("realm.list", &Admin::realm_list);
        add("realm.delete", &Admin::realm_delete);
        add("realm.setting.set", &Admin::realm_setting_set);
        add("realm.setting.get", &Admin::realm_setting_get);
        add("realm.setting.list", &Admin::realm_setting_list);
        add("realm.setting.reset", &Admin::realm_setting_reset);
        dispatcher.add_async("status", [admin, service = std::string{dispatcher.service()}](Args const& args, Caller const&, admin::Dispatcher::Done done) {
            status(admin, service, args.boolean("brief").value_or(false), std::move(done));
        });
    }

private:
    [[nodiscard]] std::int64_t now() const noexcept { return m_context.clock.unix_now(); }

    void run(admin::CommandSpec const& command, Handler handler, std::function<void(Result)> done) const
    {
        if (m_context.run)
            m_context.run(command, std::move(handler), std::move(done));
        else
            done(handler(m_context.db));
    }

    // --- account --------------------------------------------------------------------------------------------

    Prepared account_create(Args const& args, Caller const& /*caller*/) const
    {
        auto const name = account_name(args.required_text("name"));
        if (!name)
            return cm::unexpected(name.error());
        auto const credentials = credentials_of(*name, args.required_text("password"), m_context.random);
        if (!credentials)
            return cm::unexpected(credentials.error());
        auto const clients = allowed_clients(args);
        if (!clients)
            return cm::unexpected(clients.error());
        // Never the arguments themselves: they hold the password.
        return [name = *name, credentials = *credentials, gm = args.integer("gm").value_or(0),
                   clients = clients->value_or(AllowedClients{}).text(), email = std::string{args.text("email").value_or("")},
                   now = now(), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const taken = find_account(db, name);
                if (taken)
                    return taken->deleted_at ? in_the_trash(*taken) : fail(code::conflict, std::format("account {} already exists", name));
                if (taken.error().code != code::not_found)
                    return cm::unexpected(taken.error());
                auto const inserted = exec(db,
                    "INSERT INTO account (username, salt, verifier, security_level, clients, email, created_at) "
                    "VALUES (?, ?, ?, ?, ?, ?, ?)",
                    name, credentials.salt, credentials.verifier, gm, clients, email, now);
                if (!inserted)
                    return cm::unexpected(inserted.error());
                auto const id = db.last_insert_id();
                account_written(events, id);
                return account_json(db, id, now);
            });
        };
    }

    [[nodiscard]] std::int64_t kept_for() const { return m_context.settings.integer(setting::trash_days) * db::seconds_a_day; }

    Prepared account_delete(Args const& args, Caller const& /*caller*/) const
    {
        return [args, now = now(), kept = kept_for(), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_live_account(db, args.required_text("name"));
                if (!account)
                    return cm::unexpected(account.error());
                if (auto const done = db::put_in_trash(db, account->id, now); !done)
                    return fail(done.error());
                account_written(events, account->id, true);
                return json::object{{"id", account->id}, {"name", account->name}, {"deleted_at", now}, {"erase_at", now + kept},
                    {"to_restore", std::format("cm account restore {}", account->name)}};
            });
        };
    }

    Prepared account_restore(Args const& args, Caller const& /*caller*/) const
    {
        return [args, now = now(), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_account(db, args.required_text("name"));
                if (!account)
                    return cm::unexpected(account.error());
                if (!account->deleted_at)
                    return fail(code::conflict, std::format("{} is not in the trash", account->name));
                if (account->erasing)
                    return fail(code::conflict, std::format("{} is being erased: it cannot be given back any more", account->name));
                if (auto const done = db::take_from_trash(db, account->id); !done)
                    return fail(done.error());
                account_written(events, account->id);
                return account_json(db, account->id, now);
            });
        };
    }

    Prepared account_erase(Args const& args, Caller const& /*caller*/) const
    {
        if (!args.required_boolean("yes"))
            return fail(code::invalid_argument, admin::not_confirmed);
        return [args, now = now(), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_account(db, args.required_text("name"));
                if (!account)
                    return cm::unexpected(account.error());
                if (auto const done = db::mark_to_erase(db, account->id, now); !done)
                    return fail(done.error());
                account_written(events, account->id, true);
                return json::object{{"id", account->id}, {"name", account->name}, {"erasing", true}};
            });
        };
    }

    Prepared account_empty_trash(Args const& args, Caller const& /*caller*/) const
    {
        if (!args.required_boolean("yes"))
            return fail(code::invalid_argument, admin::not_confirmed);
        return [wanted = args.integer("count")](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                // Whatever the clock said when they were put there.
                auto const marked = db::mark_old_ones(db, std::numeric_limits<std::int64_t>::max());
                if (!marked)
                    return fail(marked.error());
                if (wanted && *wanted != *marked)
                    return fail(code::conflict, std::format("the trash holds {} accounts now, not {}: nothing was done", *marked, *wanted));
                return json::object{{"accounts", *marked}, {"erasing", *marked != 0}};
            });
        };
    }

    Prepared account_password(Args const& args, Caller const& /*caller*/) const
    {
        auto name = crypto::srp6::upper_latin(args.required_text("name"));
        auto const credentials = credentials_of(name, args.required_text("password"), m_context.random);
        if (!credentials)
            return cm::unexpected(credentials.error());
        return [name = std::move(name), credentials = *credentials, events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_live_account(db, name);
                if (!account)
                    return cm::unexpected(account.error());
                auto const updated =
                    exec(db, "UPDATE account SET salt = ?, verifier = ?, failed_logins = 0 WHERE account_id = ?",
                        credentials.salt, credentials.verifier, account->id);
                if (!updated)
                    return cm::unexpected(updated.error());
                account_written(events, account->id);
                return json::object{{"id", account->id}, {"name", account->name}};
            });
        };
    }

    Prepared account_set(Args const& args, Caller const& /*caller*/) const
    {
        constexpr std::array fields{"gm", "clients", "locked", "locked_ip", "email", "mute", "mute_until", "flags"};
        if (std::ranges::none_of(fields, [&](char const* field) { return args.has(field); }))
            return fail(code::invalid_argument,
                "account.set: nothing to change (gm, clients, locked, locked_ip, email, mute, mute_until, flags)");
        if (args.has("mute") && args.has("mute_until"))
            return fail(code::invalid_argument, "account.set: mute or mute_until, not both");

        auto const at = now();
        std::optional<std::optional<std::int64_t>> mute_until; // set: the new value (nothing: not silenced)
        if (auto const mute = args.text("mute"))
        {
            if (*mute == "off")
                mute_until = std::optional<std::int64_t>{};
            else if (auto const duration = admin::parse_duration(*mute); duration && duration->seconds)
                mute_until = at + *duration->seconds;
            else
                return fail(code::invalid_argument, "mute: a duration such as 30m, 2h, 7d, or off");
        }
        else if (auto const until = args.integer("mute_until"); until && *until == 0)
            mute_until = std::optional<std::int64_t>{};
        else if (until)
            mute_until = until;

        std::optional<std::string> locked_ip;
        if (auto const ip = args.text("locked_ip"))
        {
            if (ip->empty())
                locked_ip = std::string{};
            else if (auto normalised = normalise_ip(*ip))
                locked_ip = std::move(*normalised);
            else
                return fail(code::invalid_argument, "locked_ip: an IPv4 or IPv6 address");
        }

        auto const allowed = allowed_clients(args);
        if (!allowed)
            return cm::unexpected(allowed.error());

        return [args, clients = *allowed, mute_until, locked_ip, at, events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_live_account(db, args.required_text("name"));
                if (!account)
                    return cm::unexpected(account.error());
                auto const id = account->id;
                cm::expected<int, ApiError> done = 0;
                if (auto const value = args.integer("gm"); value && done)
                    done = exec(db, "UPDATE account SET security_level = ? WHERE account_id = ?", *value, id);
                if (clients && done)
                    done = exec(db, "UPDATE account SET clients = ? WHERE account_id = ?", clients->text(), id);
                if (auto const value = args.text("email"); value && done)
                    done = exec(db, "UPDATE account SET email = ? WHERE account_id = ?", *value, id);
                if (auto const value = args.integer("flags"); value && done)
                    done = exec(db, "UPDATE account SET flags = ? WHERE account_id = ?", *value, id);
                if (mute_until && done)
                    done = exec(db, "UPDATE account SET muted_until = ? WHERE account_id = ?", *mute_until, id);
                if (locked_ip && done)
                    done = exec(db, "UPDATE account SET locked_ip = ? WHERE account_id = ?", *locked_ip, id);
                if (auto const value = args.boolean("locked"); value && done)
                    done = exec(db, "UPDATE account SET is_locked = ? WHERE account_id = ?", *value, id);
                if (!done)
                    return cm::unexpected(done.error());

                // A locked account needs its address: by default, the one of its last login.
                auto const unaddressed =
                    scalar(db, "SELECT 1 FROM account WHERE account_id = ? AND is_locked = 1 AND locked_ip = ''", id);
                if (!unaddressed)
                    return cm::unexpected(unaddressed.error());
                if (unaddressed->has_value())
                {
                    if (!args.boolean("locked").value_or(false))
                        return fail(code::invalid_argument,
                            "locked_ip: a locked account needs an address (unlock it first with locked=false)");
                    auto const last = last_logon_ip(db, id);
                    if (!last)
                        return cm::unexpected(last.error());
                    if (!*last)
                        return fail(code::invalid_argument,
                            std::format("{} never logged in: give the address to lock it to (locked_ip)", account->name));
                    if (auto const written = exec(db, "UPDATE account SET locked_ip = ? WHERE account_id = ?", **last, id);
                        !written)
                        return cm::unexpected(written.error());
                }
                account_written(events, id);
                return account_json(db, id, at);
            });
        };
    }

    Prepared account_show(Args const& args, Caller const& /*caller*/) const
    {
        return [args, now = now(), more = about_the_trash()](store::Database& db) -> Result {
            auto const account = find_account(db, args.required_text("name"));
            if (!account)
                return cm::unexpected(account.error());
            auto out = account_json(db, account->id, now);
            if (!out)
                return cm::unexpected(out.error());
            out->insert_or_assign("characters", more.count(account->id));
            if (account->deleted_at)
                more.add(*out, *account);
            else
                out->insert_or_assign("trash_days", more.kept / db::seconds_a_day); // how long it would stay there
            return std::move(*out);
        };
    }

    // The newest first.
    Prepared account_history(Args const& args, Caller const& /*caller*/) const
    {
        return [args, now = now()](store::Database& db) -> Result {
            auto const account = find_account(db, args.required_text("name"));
            if (!account)
                return cm::unexpected(account.error());
            auto const id = account->id;
            json::object out{{"id", id}, {"name", account->name}};
            json::array logons;
            auto read = for_rows(db.query("SELECT logged_at, ip, client_build FROM account_logon WHERE account_id = ? ORDER BY logged_at DESC, "
                                          "logon_id DESC LIMIT ?",
                                     id, history_limit),
                [&](store::Statement const& row) {
                    logons.push_back(json::object{{"at", row.int64(0)}, {"ip", row.text_view(1)}, {"client", client_of(row.int64(2))}});
                });
            if (!read)
                return cm::unexpected(read.error());
            json::array bans;
            read = for_rows(db.query("SELECT ban_id, created_at, expires_at, author, reason, lifted_at, lifted_by FROM account_ban WHERE account_id = ? "
                                     "ORDER BY ban_id DESC LIMIT ?",
                                id, history_limit),
                [&](store::Statement const& row) {
                    bans.push_back(json::object{{"id", row.int64(0)}, {"created_at", row.int64(1)}, {"expires_at", column_or_null(row, 2)},
                        {"author", row.text_view(3)}, {"reason", row.text_view(4)}, {"lifted_at", column_or_null(row, 5)},
                        {"lifted_by", row.is_null(6) ? json::value(nullptr) : json::value(row.text_view(6))},
                        {"active", row.is_null(5) && (row.is_null(2) || row.int64(2) > now)}});
                });
            if (!read)
                return cm::unexpected(read.error());
            // Of each, the last time it came from one of them.
            json::array others;
            std::set<std::int64_t> seen;
            read = for_rows(db.query("SELECT a.account_id, a.username, l.ip, l.last_at, a.deleted_at, CASE WHEN EXISTS (SELECT 1 FROM account_ban b "
                                     "WHERE b.account_id = a.account_id AND b.lifted_at IS NULL AND (b.expires_at IS NULL OR b.expires_at > ?)) THEN 1 ELSE 0 END "
                                     "FROM (SELECT account_id, ip, max(logged_at) AS last_at FROM account_logon WHERE account_id <> ? AND ip IN "
                                     "(SELECT ip FROM account_logon WHERE account_id = ?) GROUP BY account_id, ip) l "
                                     "JOIN account a ON a.account_id = l.account_id ORDER BY l.last_at DESC, a.account_id LIMIT ?",
                                now, id, id, history_limit),
                [&](store::Statement const& row) {
                    if (!seen.insert(row.int64(0)).second)
                        return;
                    others.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"ip", row.text_view(2)}, {"at", row.int64(3)},
                        {"deleted", !row.is_null(4)}, {"banned", row.int64(5) != 0}});
                });
            if (!read)
                return cm::unexpected(read.error());
            for (auto const& [key, sql] : {std::pair{"logons_total", "SELECT count(*) FROM account_logon WHERE account_id = ?"},
                     std::pair{"bans_total", "SELECT count(*) FROM account_ban WHERE account_id = ?"}})
            {
                auto const total = scalar(db, sql, id);
                if (!total)
                    return cm::unexpected(total.error());
                out[key] = total->value_or(0);
            }
            out["logons"] = std::move(logons);
            out["bans"] = std::move(bans);
            out["others"] = std::move(others);
            return out;
        };
    }
    static constexpr std::int64_t history_limit = 100; // of each
    // As in account.clients; empty: not known.
    [[nodiscard]] static std::string_view client_of(std::int64_t build)
    {
        constexpr std::array<std::string_view, 3> names{"classic", "tbc", "wotlk"};
        for (std::size_t i = 0; i < names.size(); ++i)
            if (std::ranges::contains(default_builds(static_cast<std::int64_t>(i)), build))
                return names[i];
        return {};
    }

    // What is said of an account in the trash.
    struct TrashFacts
    {
        std::int64_t kept = 0;
        std::function<std::optional<std::uint32_t>(std::int64_t)> characters;
        std::function<std::string(std::int64_t)> why;

        [[nodiscard]] json::value count(std::int64_t id) const
        {
            auto const known = characters ? characters(id) : std::nullopt;
            return known ? json::value(std::int64_t{*known}) : json::value(nullptr);
        }
        void add(json::object& out, Ref const& account) const
        {
            out["deleted_at"] = optional_value(account.deleted_at);
            out["erase_at"] = account.deleted_at.value_or(0) + kept;
            out["erasing"] = account.erasing;
            if (auto const reason = account.erasing && why ? why(account.id) : std::string{}; !reason.empty())
                out["still_there"] = reason;
        }
    };
    [[nodiscard]] TrashFacts about_the_trash() const { return {kept_for(), m_context.characters, m_context.why_still_there}; }

    Prepared account_list(Args const& args, Caller const& /*caller*/) const
    {
        auto pattern = crypto::srp6::upper_latin(args.text("pattern").value_or(""));
        if (pattern.find_first_of("*?") == std::string::npos)
            pattern = "*" + pattern + "*";
        // The shell's pattern (* any, ? one) as a LIKE ('!' escapes LIKE's own wildcards).
        std::string like;
        for (char const c : pattern)
        {
            if (c == '*')
                like.push_back('%');
            else if (c == '?')
                like.push_back('_');
            else
            {
                if (c == '%' || c == '_' || c == '!')
                    like.push_back('!');
                like.push_back(c);
            }
        }
        // ? is the time, in the three: the same arguments whichever is asked for.
        static constexpr std::string_view banned = "EXISTS (SELECT 1 FROM account_ban b WHERE b.account_id = account.account_id AND "
                                                   "b.lifted_at IS NULL AND (b.expires_at IS NULL OR b.expires_at > ?))";
        auto const only = args.integer("only").value_or(0);
        bool const trash = only == 3;
        auto const where = std::format("username LIKE ? ESCAPE '!' AND deleted_at IS {}NULL AND {}", trash ? "NOT " : "",
            only == 2 ? std::string{banned} : std::string{only == 1 ? "security_level > 0 AND ? >= 0" : "? >= 0"});
        return [like, where, trash, more = about_the_trash(), limit = args.integer("limit").value_or(default_list_limit),
                   offset = args.integer("offset").value_or(0), now = now()](store::Database& db) -> Result {
            auto const total = scalar(db, "SELECT count(*) FROM account WHERE " + where, like, now);
            if (!total)
                return cm::unexpected(total.error());
            json::array accounts;
            auto const read = for_rows(
                db.query(std::format("SELECT account_id, username, security_level, clients, is_locked, "
                                     "CASE WHEN totp_secret <> '' THEN 1 ELSE 0 END, CASE WHEN {} THEN 1 ELSE 0 END, "
                                     "(SELECT max(logged_at) FROM account_logon l WHERE l.account_id = account.account_id), muted_until, "
                                     "deleted_at, is_erasing, created_at, "
                                     "(SELECT ip FROM account_logon l WHERE l.account_id = account.account_id ORDER BY logged_at DESC, logon_id DESC LIMIT 1) "
                                     "FROM account WHERE {} ORDER BY {}account_id LIMIT ? OFFSET ?",
                             banned, where, trash ? "deleted_at, " : ""),
                    now, like, now, limit, offset),
                [&](store::Statement const& row) {
                    accounts.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)},
                        {"gm", row.int64(2)}, {"clients", clients_json(row.text_view(3))}, {"locked", row.int64(4) != 0},
                        {"totp", row.int64(5) != 0}, {"banned", row.int64(6) != 0},
                        {"last_logon_at", column_or_null(row, 7)}, {"muted", row.optional_int64(8).value_or(0) > now},
                        {"created_at", row.int64(11)}, {"last_ip", row.is_null(12) ? json::value(nullptr) : json::value(row.text_view(12))},
                        {"characters", more.count(row.int64(0))}});
                    if (!trash)
                        return;
                    auto& one = accounts.back().get_object();
                    more.add(one, Ref{row.int64(0), {}, row.optional_int64(9), row.int64(10) != 0});
                });
            if (!read)
                return cm::unexpected(read.error());
            // How many there are of each kind, whatever is shown.
            json::object counts;
            auto const all = for_rows(
                db.query(std::format("SELECT count(CASE WHEN deleted_at IS NULL THEN 1 END), "
                                     "count(CASE WHEN deleted_at IS NULL AND security_level > 0 THEN 1 END), "
                                     "count(CASE WHEN deleted_at IS NULL AND {} THEN 1 END), count(CASE WHEN deleted_at IS NOT NULL THEN 1 END), "
                                     "(SELECT count(*) FROM ip_ban WHERE expires_at IS NULL OR expires_at > ?) FROM account",
                             banned),
                    now, now),
                [&](store::Statement const& row) {
                    counts = {{"all", row.int64(0)}, {"gm", row.int64(1)}, {"banned", row.int64(2)}, {"trash", row.int64(3)}, {"ips", row.int64(4)}};
                });
            if (!all)
                return cm::unexpected(all.error());
            json::object out{{"total", total->value_or(0)}, {"counts", std::move(counts)}, {"accounts", std::move(accounts)}};
            if (!trash)
                return out;
            // What emptying it would erase, whatever is shown.
            std::int64_t left = 0;
            std::optional<std::int64_t> characters = 0;
            auto const counted = for_rows(db.query("SELECT account_id FROM account WHERE deleted_at IS NOT NULL AND is_erasing = 0"), [&](store::Statement const& row) {
                ++left;
                auto const known = more.characters ? more.characters(row.int64(0)) : std::nullopt;
                characters = characters && known ? std::optional{*characters + *known} : std::nullopt;
            });
            if (!counted)
                return cm::unexpected(counted.error());
            out["to_empty"] = json::object{{"accounts", left}, {"characters", optional_value(characters)}};
            return out;
        };
    }

    Prepared account_totp(Args const& args, Caller const& /*caller*/) const
    {
        std::string secret; // empty: remove it
        if (args.required_boolean("enable"))
        {
            auto const key = crypto::random_array<totp_secret_bytes>(m_context.random);
            if (!key)
                return fail(code::internal, "no random bytes for the secret");
            secret = crypto::base32_encode(*key);
        }
        return [name = std::string{args.required_text("name")}, secret, issuer = m_context.settings.text(setting::totp_issuer),
                   events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_live_account(db, name);
                if (!account)
                    return cm::unexpected(account.error());
                auto const present = scalar(db, "SELECT 1 FROM account WHERE account_id = ? AND totp_secret <> ''", account->id);
                if (!present)
                    return cm::unexpected(present.error());
                if (secret.empty() && !present->has_value())
                    return fail(code::conflict, std::format("{} has no authenticator", account->name));
                if (!secret.empty() && present->has_value())
                    return fail(code::conflict,
                        std::format("{} already has an authenticator: remove it first (enable=false)", account->name));
                if (auto const done = exec(db, "UPDATE account SET totp_secret = ? WHERE account_id = ?", secret, account->id);
                    !done)
                    return cm::unexpected(done.error());
                account_written(events, account->id);
                if (secret.empty())
                    return json::object{{"name", account->name}, {"totp", false}};
                auto const uri = std::format("otpauth://totp/{}:{}?secret={}&issuer={}&algorithm=SHA1&digits=6&period=30",
                    uri_component(issuer), uri_component(account->name), secret, uri_component(issuer));
                return json::object{{"name", account->name}, {"totp", true}, {"secret", secret}, {"uri", uri}};
            });
        };
    }

    // --- ban ------------------------------------------------------------------------------------------------

    struct Ban
    {
        std::int64_t created_at = 0;
        std::optional<std::int64_t> expires_at;
        std::string author;
        std::string reason;
    };

    [[nodiscard]] Ban ban_of(Args const& args, Caller const& caller) const
    {
        Ban ban{.created_at = now(), .expires_at = {}, .author = caller.name, .reason = std::string{args.text("reason").value_or("")}};
        if (auto const duration = args.duration("duration"); duration.seconds)
            ban.expires_at = ban.created_at + *duration.seconds;
        return ban;
    }

    Prepared ban_account(Args const& args, Caller const& caller) const
    {
        return [name = std::string{args.required_text("name")}, ban = ban_of(args, caller), events = m_context.events](
                   store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_live_account(db, name);
                if (!account)
                    return cm::unexpected(account.error());
                auto const id =
                    db::add_account_ban(db, account->id, ban.created_at, ban.expires_at, ban.author, ban.reason);
                if (!id)
                    return fail(id.error());
                db::note_account(static_cast<std::uint32_t>(account->id));
                if (events != nullptr)
                    events->account_banned(account->id);
                return json::object{{"id", *id}, {"account", account->name}, {"created_at", ban.created_at},
                    {"expires_at", optional_value(ban.expires_at)}, {"author", ban.author}, {"reason", ban.reason}};
            });
        };
    }

    Prepared ban_ip(Args const& args, Caller const& caller) const
    {
        auto const ip = normalise_banned(args.required_text("ip"));
        if (!ip)
            return fail(code::invalid_argument, "ip: an IPv4 or IPv6 address");
        return [ip = *ip, ban = ban_of(args, caller), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                // An explicit ban replaces the address's previous one, whatever it was.
                auto const written =
                    db::ban_address(db, ip, ban.created_at, ban.expires_at, ban.author, ban.reason, true);
                if (!written)
                    return fail(written.error());
                db::note_ip(ip);
                if (events != nullptr)
                    events->address_banned(ip);
                return json::object{{"ip", ip}, {"created_at", ban.created_at},
                    {"expires_at", optional_value(ban.expires_at)}, {"author", ban.author}, {"reason", ban.reason}};
            });
        };
    }

    Prepared ban_lift(Args const& args, Caller const& caller) const
    {
        auto const target = args.required_text("target");
        if (args.required_integer("kind") == 2)
        {
            auto const ip = normalise_banned(target);
            if (!ip)
                return fail(code::invalid_argument, "target: an IPv4 or IPv6 address");
            // An IPv6 address may have been banned alone, before its whole range was.
            return [ip = *ip, alone = normalise_ip(target).value_or(*ip), now = now()](store::Database& db) {
                return in_transaction(db, [&]() -> Result {
                    auto const in_force = scalar(db,
                        "SELECT 1 FROM ip_ban WHERE (ip = ? OR ip = ?) AND (expires_at IS NULL OR expires_at > ?) LIMIT 1", ip, alone, now);
                    if (!in_force)
                        return cm::unexpected(in_force.error());
                    if (!in_force->has_value())
                        return fail(code::not_found, std::format("{} is not banned", ip));
                    if (auto const done = exec(db, "DELETE FROM ip_ban WHERE ip = ? OR ip = ?", ip, alone); !done)
                        return cm::unexpected(done.error());
                    db::note_ip(ip);
                    db::note_ip(alone);
                    return json::object{{"ip", ip}, {"lifted", 1}};
                });
            };
        }
        return [name = std::string{target}, author = caller.name, now = now(), events = m_context.events](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const account = find_account(db, name);
                if (!account)
                    return cm::unexpected(account.error());
                auto const in_force = scalar(db,
                    "SELECT count(*) FROM account_ban WHERE account_id = ? AND lifted_at IS NULL AND "
                    "(expires_at IS NULL OR expires_at > ?)",
                    account->id, now);
                if (!in_force)
                    return cm::unexpected(in_force.error());
                if (in_force->value_or(0) == 0)
                    return fail(code::not_found, std::format("{} has no ban in force", account->name));
                auto const lifted = exec(db,
                    "UPDATE account_ban SET lifted_at = ?, lifted_by = ? WHERE account_id = ? AND lifted_at IS NULL AND "
                    "(expires_at IS NULL OR expires_at > ?)",
                    now, author, account->id, now);
                if (!lifted)
                    return cm::unexpected(lifted.error());
                if (auto const reset = exec(db, "UPDATE account SET failed_logins = 0 WHERE account_id = ?", account->id);
                    !reset)
                    return cm::unexpected(reset.error());
                account_written(events, account->id);
                return json::object{{"account", account->name}, {"lifted", in_force->value_or(0)}};
            });
        };
    }

    Prepared ban_list(Args const& args, Caller const& /*caller*/) const
    {
        return [kind = args.integer("kind").value_or(0), history = args.boolean("history").value_or(false),
                   limit = args.integer("limit").value_or(default_ban_list_limit), now = now()](store::Database& db) -> Result {
            json::object out;
            if (kind != 2)
            {
                // History: every row, newest first. Otherwise: the bans in force, oldest first.
                constexpr std::string_view columns =
                    "SELECT b.ban_id, a.username, b.created_at, b.expires_at, b.author, b.reason, b.lifted_at, b.lifted_by "
                    "FROM account_ban b JOIN account a ON a.account_id = b.account_id ";
                auto rows = history ? db.query(std::format("{} ORDER BY b.ban_id DESC LIMIT ?", columns), limit)
                                    : db.query(std::format("{} WHERE b.lifted_at IS NULL AND (b.expires_at IS NULL OR "
                                                           "b.expires_at > ?) ORDER BY b.ban_id LIMIT ?",
                                                   columns),
                                          now, limit);
                json::array accounts;
                auto const read = for_rows(std::move(rows), [&](store::Statement const& row) {
                    json::object ban{{"id", row.int64(0)}, {"account", row.text_view(1)}, {"created_at", row.int64(2)},
                        {"expires_at", column_or_null(row, 3)}, {"author", row.text_view(4)}, {"reason", row.text_view(5)}};
                    if (history)
                    {
                        ban["active"] = row.is_null(6) && (row.is_null(3) || row.int64(3) > now);
                        ban["lifted_at"] = column_or_null(row, 6);
                        ban["lifted_by"] = row.is_null(7) ? json::value(nullptr) : json::value(row.text_view(7));
                    }
                    accounts.push_back(std::move(ban));
                });
                if (!read)
                    return cm::unexpected(read.error());
                out["accounts"] = std::move(accounts);
            }
            if (kind != 1)
            {
                json::array ips;
                auto rows = history ? db.query("SELECT ip, created_at, expires_at, author, reason FROM ip_ban "
                                               "ORDER BY created_at, ip LIMIT ?",
                                          limit)
                                    : db.query("SELECT ip, created_at, expires_at, author, reason FROM ip_ban "
                                               "WHERE expires_at IS NULL OR expires_at > ? ORDER BY created_at, ip LIMIT ?",
                                          now, limit);
                auto const read = for_rows(std::move(rows), [&](store::Statement const& row) {
                    ips.push_back(json::object{{"ip", row.text_view(0)}, {"created_at", row.int64(1)},
                        {"expires_at", column_or_null(row, 2)}, {"author", row.text_view(3)}, {"reason", row.text_view(4)}});
                });
                if (!read)
                    return cm::unexpected(read.error());
                out["ips"] = std::move(ips);
            }
            return out;
        };
    }

    // --- realm ----------------------------------------------------------------------------------------------

    // The number of a new realm: the one asked for, or the first free one.
    static cm::expected<std::int64_t, ApiError> number_for(store::Database& db, std::string const& name, std::optional<std::int64_t> wanted)
    {
        if (auto const free = check_realm_name_free(db, name, 0); !free)
            return cm::unexpected(free.error());
        if (wanted)
        {
            auto const used = scalar(db, "SELECT 1 FROM realm WHERE realm_id = ?", *wanted);
            if (!used)
                return cm::unexpected(used.error());
            if (used->has_value())
                return fail(code::conflict, std::format("realm id {} is taken", *wanted));
            return *wanted;
        }
        std::int64_t next = link::limits::min_realm_id;
        auto const read = for_rows(db.query("SELECT realm_id FROM realm ORDER BY realm_id"), [&](store::Statement const& row) {
            if (row.int64(0) == next)
                ++next;
        });
        if (!read)
            return cm::unexpected(read.error());
        if (next > link::limits::max_realm_id)
            return fail(code::conflict, "every realm id (1 to 255) is taken");
        return next;
    }

    // `port`: when none was asked for.
    static Handler write_realm(std::string name, Args const& args, std::optional<std::int64_t> wanted, std::int64_t port)
    {
        return [name = std::move(name), args, wanted, port](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const id = number_for(db, name, wanted);
                if (!id)
                    return cm::unexpected(id.error());
                // The rest is the schema's defaults: wotlk, normal, on 127.0.0.1, online.
                auto const inserted = exec(db, "INSERT INTO realm (realm_id, name, name_key, port) VALUES (?, ?, ?, ?)", *id, name, db::ascii_lower(name), port);
                if (!inserted)
                    return cm::unexpected(inserted.error());
                if (auto const written = write_realm_fields(db, *id, args); !written)
                    return cm::unexpected(written.error());
                if (!args.has("port"))
                    if (auto const free = take_a_free_port(db, *id); !free)
                        return cm::unexpected(free.error());
                return realm_json(db, *id);
            });
        };
    }

    // Two realms may share a port, which the relay tells apart by the version of the game: not two of the same version.
    static cm::expected<void, ApiError> take_a_free_port(store::Database& db, std::int64_t id)
    {
        for (;;)
        {
            auto const taken = db.scalar_int64("SELECT count(*) FROM realm r JOIN realm mine ON mine.realm_id = ? WHERE r.realm_id <> mine.realm_id "
                                               "AND r.port = mine.port AND r.expansion = mine.expansion",
                id);
            if (!taken)
                return cm::unexpected(admin::from_store(taken.error()));
            if (taken->value_or(0) == 0)
                return {};
            if (auto const moved = exec(db, "UPDATE realm SET port = port + 1 WHERE realm_id = ?", id); !moved)
                return cm::unexpected(moved.error());
        }
    }

    // Its number and what it asks are checked, the store finds a place for its characters, then only it is written: a realm that is
    // there can be used. What the store prepared for one that is not written after all is empty, and serves at the next try.
    static void create_realm(std::shared_ptr<Admin> const& self, Args const& args, admin::Dispatcher::Done done)
    {
        auto const name = realm_name(args.required_text("name"));
        if (!name)
            return done(cm::unexpected(name.error()));
        auto const& spec = *admin::find_command(login_commands(), "realm.create");
        auto const wanted = args.integer("id");
        if (!self->m_context.place_realm)
        {
            if (args.has("database"))
                return done(fail(code::unavailable, "there is no store service to keep its characters"));
            return self->run(spec, write_realm(*name, args, wanted, self->m_context.settings.integer(setting::game_port)), std::move(done));
        }
        // Tried, then undone: every mistake is known before the store is asked.
        auto const tried = std::make_shared<std::int64_t>(0);
        auto const port = self->m_context.settings.integer(setting::game_port);
        auto attempt = [name = *name, args, wanted, tried, port](store::Database& db) -> Result {
            auto id = number_for(db, name, wanted);
            if (!id)
                return cm::unexpected(id.error());
            *tried = *id;
            std::optional<ApiError> wrong;
            auto const undone = in_transaction(db, [&]() -> Result {
                auto const written = write_realm(name, args, id.value(), port)(db);
                if (!written)
                    wrong = written.error();
                return fail(code::internal, "only a try");
            });
            static_cast<void>(undone);
            return wrong ? Result{cm::unexpected(*wrong)} : Result{json::object{{"id", *id}}};
        };
        self->run(spec, std::move(attempt), [self, &spec, name = *name, args, tried, port, done = std::move(done)](Result const& ready) mutable {
            if (!ready)
                return done(ready);
            auto const id = *tried;
            RealmPlacing const placing{id, args.integer("expansion").value_or(2), true, std::string{args.text("database").value_or("")},
                std::string{args.text("password").value_or("")}};
            self->m_context.place_realm(placing, [self, &spec, name, args, id, port, done = std::move(done)](cm::expected<void, std::string> const& placed) mutable {
                if (!placed)
                    return done(fail(code::conflict, "no place for its characters: " + placed.error()));
                self->run(spec, write_realm(name, args, id, port), std::move(done));
            });
        });
    }

    // Another game: the store first, which knows whether it has characters.
    static void set_realm(std::shared_ptr<Admin> const& self, Args const& args, admin::Dispatcher::Done done)
    {
        auto const& spec = *admin::find_command(login_commands(), "realm.set");
        auto prepared = self->realm_set(args, Caller{});
        if (!prepared)
            return done(cm::unexpected(prepared.error()));
        auto const expansion = args.integer("expansion");
        if (!expansion || !self->m_context.place_realm)
            return self->run(spec, std::move(*prepared), std::move(done));
        auto find = [args](store::Database& db) -> Result {
            auto const realm = find_realm(db, args.required_text("realm"));
            if (!realm)
                return cm::unexpected(realm.error());
            return json::object{{"id", realm->id}};
        };
        self->run(spec, std::move(find), [self, &spec, expansion = *expansion, write = std::move(*prepared), done = std::move(done)](Result const& found) mutable {
            if (!found)
                return done(found);
            RealmPlacing const placing{.realm = found->at("id").as_int64(), .expansion = expansion, .is_new = false, .database = {}, .password = {}};
            self->m_context.place_realm(placing, [self, &spec, write = std::move(write), done = std::move(done)](cm::expected<void, std::string> const& placed) mutable {
                if (!placed)
                    return done(fail(code::conflict, placed.error()));
                self->run(spec, std::move(write), std::move(done));
            });
        });
    }

    Prepared realm_set(Args const& args, Caller const& /*caller*/) const
    {
        return [args](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const realm = find_realm(db, args.required_text("realm"));
                if (!realm)
                    return cm::unexpected(realm.error());
                int changed = 0;
                if (auto const given = args.text("name"))
                {
                    auto const name = realm_name(*given);
                    if (!name)
                        return cm::unexpected(name.error());
                    if (auto const free = check_realm_name_free(db, *name, realm->id); !free)
                        return cm::unexpected(free.error());
                    if (auto const done = exec(db, "UPDATE realm SET name = ?, name_key = ? WHERE realm_id = ?", *name,
                            db::ascii_lower(*name), realm->id);
                        !done)
                        return cm::unexpected(done.error());
                    ++changed;
                }
                auto const written = write_realm_fields(db, realm->id, args);
                if (!written)
                    return cm::unexpected(written.error());
                if (changed + *written == 0)
                    return fail(code::invalid_argument, "realm.set: nothing to change");
                return realm_json(db, realm->id);
            });
        };
    }

    Prepared realm_list(Args const& /*args*/, Caller const& /*caller*/) const
    {
        return [players = m_context.players](store::Database& db) -> Result {
            std::vector<std::int64_t> ids;
            auto const read = for_rows(db.query("SELECT realm_id FROM realm ORDER BY realm_id"),
                [&](store::Statement const& row) { ids.push_back(row.int64(0)); });
            if (!read)
                return cm::unexpected(read.error());
            json::array realms;
            for (auto const id : ids)
            {
                auto realm = realm_json(db, id);
                if (!realm)
                    return cm::unexpected(realm.error());
                if (players)
                    realm->insert_or_assign("players", std::int64_t{players(id)});
                realms.push_back(std::move(*realm));
            }
            return json::object{{"realms", std::move(realms)}};
        };
    }

    Prepared realm_delete(Args const& args, Caller const& /*caller*/) const
    {
        return [args](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const realm = find_realm(db, args.required_text("realm"));
                if (!realm)
                    return cm::unexpected(realm.error());
                if (auto const done = exec(db, "DELETE FROM realm WHERE realm_id = ?", realm->id); !done)
                    return cm::unexpected(done.error());
                db::note_realms();
                return json::object{{"id", realm->id}, {"name", realm->name}};
            });
        };
    }

    Prepared realm_setting_set(Args const& args, Caller const& /*caller*/) const
    {
        auto const key = realm_setting_key(args.required_text("key"));
        if (!key)
            return cm::unexpected(key.error());
        return [key = *key, args, now = now()](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const value = args.required_text("value");
                auto const realm = find_realm(db, args.required_text("realm"));
                if (!realm)
                    return cm::unexpected(realm.error());
                // The realm's settings travel together, in one message: they must fit in it.
                std::size_t count = 1;
                auto bytes = 2 + 4 + key.size() + value.size();
                auto const read = for_rows(
                    db.query("SELECT setting_key, value FROM realm_setting WHERE realm_id = ? AND setting_key <> ?", realm->id,
                        key),
                    [&](store::Statement const& row) {
                        ++count;
                        bytes += 4 + row.text_view(0).size() + row.text_view(1).size();
                    });
                if (!read)
                    return cm::unexpected(read.error());
                if (count > link::limits::settings || bytes > link::limits::settings_bytes)
                    return fail(code::invalid_argument,
                        std::format("realm {} would have {} settings taking {} bytes: at most {} settings and {} bytes "
                                    "(what its programs receive at once); reset some first",
                            realm->name, count, bytes, link::limits::settings, link::limits::settings_bytes));
                if (auto const done = db.upsert("realm_setting", "realm_id, setting_key", "value, updated_at", realm->id, key,
                        value, now);
                    !done)
                    return fail(done.error());
                return json::object{{"realm", realm->name}, {"key", key}, {"value", value}, {"updated_at", now},
                    {"applies", applies_live_or_next_start}};
            });
        };
    }

    Prepared realm_setting_get(Args const& args, Caller const& /*caller*/) const
    {
        return [args](store::Database& db) -> Result {
            auto const realm = find_realm(db, args.required_text("realm"));
            if (!realm)
                return cm::unexpected(realm.error());
            json::object out;
            auto const read = for_rows(db.query("SELECT setting_key, value, updated_at FROM realm_setting "
                                                "WHERE realm_id = ? AND setting_key = ?",
                                           realm->id, db::ascii_lower(args.required_text("key"))),
                [&](store::Statement const& row) {
                    out = json::object{{"realm", realm->name}, {"key", row.text_view(0)}, {"value", row.text_view(1)},
                        {"updated_at", row.int64(2)}, {"applies", applies_live_or_next_start}};
                });
            if (!read)
                return cm::unexpected(read.error());
            if (out.empty())
                return fail(code::not_found, std::format("realm {} has no setting {} (the game's default applies)",
                                                 realm->name, args.required_text("key")));
            return out;
        };
    }

    Prepared realm_setting_list(Args const& args, Caller const& /*caller*/) const
    {
        return [args](store::Database& db) -> Result {
            auto const realm = find_realm(db, args.required_text("realm"));
            if (!realm)
                return cm::unexpected(realm.error());
            json::array settings;
            auto const read = for_rows(db.query("SELECT setting_key, value, updated_at FROM realm_setting "
                                                "WHERE realm_id = ? ORDER BY setting_key",
                                           realm->id),
                [&](store::Statement const& row) {
                    settings.push_back(json::object{
                        {"key", row.text_view(0)}, {"value", row.text_view(1)}, {"updated_at", row.int64(2)}});
                });
            if (!read)
                return cm::unexpected(read.error());
            return json::object{{"realm", realm->name}, {"settings", std::move(settings)}};
        };
    }

    Prepared realm_setting_reset(Args const& args, Caller const& /*caller*/) const
    {
        return [args](store::Database& db) {
            return in_transaction(db, [&]() -> Result {
                auto const realm = find_realm(db, args.required_text("realm"));
                if (!realm)
                    return cm::unexpected(realm.error());
                auto const key = args.required_text("key");
                auto const done = exec(db, "DELETE FROM realm_setting WHERE realm_id = ? AND setting_key = ?", realm->id,
                    db::ascii_lower(key));
                if (!done)
                    return cm::unexpected(done.error());
                if (*done == 0)
                    return fail(code::not_found, std::format("realm {} has no setting {}", realm->name, key));
                return json::object{{"realm", realm->name}, {"key", key}, {"applies", applies_live_or_next_start}};
            });
        };
    }

    // --- status ---------------------------------------------------------------------------------------------

    // The running server's part (process, connections, counters), then the totals of the tables and the database. It answers
    // even when the database cannot: "totals_error" says why. Brief: the first part only.
    static void status(std::shared_ptr<Admin> const& admin, std::string const& service, bool brief, admin::Dispatcher::Done done)
    {
        auto with_live = [admin, service, brief, done = std::move(done)](json::object live) {
            live["service"] = service;
            live["api_version"] = admin::version;
            if (brief)
                return done(std::move(live));
            admin->add_totals(std::move(live), done);
        };
        if (admin->m_context.live_status)
            admin->m_context.live_status(std::move(with_live));
        else
            with_live({});
    }

    void add_totals(json::object out, admin::Dispatcher::Done done) const
    {
        auto const* const spec = admin::find_command(login_commands(), "status");
        if (spec == nullptr)
            return done(fail(code::internal, "no status in the table"));
        run(*spec,
            [now = now()](store::Database& db) -> Result {
                auto totals = count_totals(db, now);
                if (!totals)
                    return cm::unexpected(totals.error());
                auto database = admin::database_status(db, db::schema());
                if (!database)
                    return cm::unexpected(database.error());
                return json::object{{"totals", std::move(*totals)}, {"database", std::move(*database)}};
            },
            [out = std::move(out), done = std::move(done)](Result read) mutable {
                if (!read)
                    out["totals_error"] = read.error().message;
                else if (auto* const parts = read->if_object())
                    for (auto& part : *parts)
                        out[part.key()] = std::move(part.value());
                done(std::move(out));
            });
    }

    static cm::expected<json::object, ApiError> count_totals(store::Database& db, std::int64_t now)
    {
        json::object totals;
        for (auto const& [name, sql] : std::array<std::pair<std::string_view, std::string_view>, 4>{
                 {{"accounts", "SELECT count(*) FROM account WHERE deleted_at IS NULL"},
                     {"accounts_in_trash", "SELECT count(*) FROM account WHERE deleted_at IS NOT NULL"}, {"realms", "SELECT count(*) FROM realm"},
                     {"realms_online", "SELECT count(*) FROM realm WHERE is_online = 1"}}})
        {
            auto const value = scalar(db, sql);
            if (!value)
                return cm::unexpected(value.error());
            totals[name] = value->value_or(0);
        }
        for (auto const& [name, sql] : std::array<std::pair<std::string_view, std::string_view>, 2>{
                 {{"account_bans", "SELECT count(DISTINCT account_id) FROM account_ban WHERE lifted_at IS NULL AND "
                                   "(expires_at IS NULL OR expires_at > ?)"},
                     {"ip_bans", "SELECT count(*) FROM ip_ban WHERE expires_at IS NULL OR expires_at > ?"}}})
        {
            auto const value = scalar(db, sql, now);
            if (!value)
                return cm::unexpected(value.error());
            totals[name] = value->value_or(0);
        }
        return totals;
    }

    AdminContext& m_context;
};

} // namespace

std::optional<std::string> normalise_ip(std::string_view text)
{
    boost::system::error_code ec;
    auto const address = boost::asio::ip::make_address(text, ec);
    // Windows reads "10.1.2" as 10.1.0.2: a slip would ban somebody else.
    if (ec || (address.is_v4() && address.to_string() != text))
        return std::nullopt;
    if (address.is_v6() && address.to_v6().is_v4_mapped())
        return boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, address.to_v6()).to_string();
    return address.to_string();
}

std::optional<std::string> normalise_banned(std::string_view text)
{
    constexpr std::string_view range = "/64";
    bool const is_range = text.ends_with(range);
    auto const address = normalise_ip(is_range ? text.substr(0, text.size() - range.size()) : text);
    if (!address || (is_range && !address->contains(':')))
        return std::nullopt;
    return db::banned_range(*address);
}

void add_admin_commands(admin::Dispatcher& dispatcher, AdminContext& context)
{
    Admin::register_all(dispatcher, std::make_shared<Admin>(context));
    // setting.*: the generic ones. Their writes go through `write_setting`; setting.get and setting.list read memory only.
    admin::add_setting_commands(dispatcher,
        admin::SettingsContext{.db = context.db,
            .settings = context.settings,
            .now = [&clock = context.clock] { return clock.unix_now(); },
            .applies_live = [](std::string_view key) { return setting::applies_live(key); },
            .on_changed = context.on_setting_changed,
            .write_later = context.write_setting});
}

} // namespace cm::login::api
