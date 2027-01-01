// SPDX-License-Identifier: MIT
#include "web/server/Orders.h"

#include <cm/admin/Socket.h>
#include <cm/link/Text.h>

#include <boost/asio/async_result.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <span>
#include <utility>

namespace cm::web
{

namespace asio = boost::asio;
namespace json = boost::json;
using boost::system::error_code;
using Local = asio::local::stream_protocol;

namespace
{

struct Allowed
{
    std::string_view name;
    admin::Service to;
    std::span<const std::string_view> args;
    bool only_reads = false;
    bool watched = false; // asked again and again by a page left open
};

constexpr std::array<std::string_view, 1> of_service{"service"};
constexpr std::array<std::string_view, 10> of_new_realm{"name", "expansion", "type", "address", "port", "state", "max_players", "allowed_security", "online", "motd"};
constexpr std::array<std::string_view, 10> of_realm{"realm", "name", "type", "address", "port", "state", "max_players", "allowed_security", "online", "motd"};
constexpr std::array<std::string_view, 4> of_accounts{"pattern", "only", "limit", "offset"};
constexpr std::array<std::string_view, 1> of_account{"name"};
constexpr std::array<std::string_view, 5> of_new_account{"name", "password", "gm", "clients", "email"};
constexpr std::array<std::string_view, 2> of_password{"name", "password"};
constexpr std::array<std::string_view, 6> of_account_change{"name", "gm", "clients", "email", "mute", "locked"};
constexpr std::array<std::string_view, 2> of_authenticator{"name", "enable"};
constexpr std::array<std::string_view, 2> of_bans{"kind", "limit"};
constexpr std::array<std::string_view, 3> of_account_ban{"name", "duration", "reason"};
constexpr std::array<std::string_view, 3> of_address_ban{"ip", "duration", "reason"};
constexpr std::array<std::string_view, 2> of_lift{"kind", "target"};
constexpr std::array<std::string_view, 2> of_erasing{"name", "yes"};
constexpr std::array<std::string_view, 2> of_emptying{"yes", "count"};
constexpr std::array<std::string_view, 1> of_a_realm{"realm"};
constexpr std::array<std::string_view, 4> of_characters{"realm", "account", "deleted", "limit"};
constexpr std::array<std::string_view, 3> of_character_back{"realm", "number", "name"};
constexpr std::array<std::string_view, 3> of_character_erased{"realm", "number", "yes"};
constexpr std::array<std::string_view, 2> of_players{"realm", "brief"};
constexpr std::array<std::string_view, 2> of_player{"realm", "character"};
constexpr std::array<std::string_view, 2> of_rules{"realm", "details"};
constexpr std::array<std::string_view, 2> of_a_rule{"name", "realm"};
constexpr std::array<std::string_view, 3> of_a_rule_change{"name", "value", "realm"};
constexpr std::array<std::string_view, 7> of_rows{"table", "row", "version", "realm", "changed", "limit", "offset"};
constexpr std::array<std::string_view, 5> of_a_cell_change{"table", "row", "column", "value", "realm"};
constexpr std::array<std::string_view, 4> of_a_cell{"table", "row", "column", "realm"};
constexpr std::array<Allowed, 35> allowed{{
    {"service.start", admin::Service::supervisor, of_service},
    {"service.stop", admin::Service::supervisor, of_service},
    {"service.restart", admin::Service::supervisor, of_service},
    {"service.resume", admin::Service::supervisor, {}},
    {"service.shutdown", admin::Service::supervisor, {}},
    {"realm.create", admin::Service::login, of_new_realm},
    {"realm.set", admin::Service::login, of_realm},
    {"rule.list", admin::Service::login, of_rules, true},
    {"rule.set", admin::Service::login, of_a_rule_change},
    {"rule.reset", admin::Service::login, of_a_rule},
    {"rule.tables", admin::Service::login, of_a_realm, true},
    {"rule.rows", admin::Service::login, of_rows, true},
    {"rule.cell.set", admin::Service::login, of_a_cell_change},
    {"rule.cell.reset", admin::Service::login, of_a_cell},
    {"char.count", admin::Service::store, of_a_realm, true, true},
    {"char.list", admin::Service::store, of_characters, true},
    {"char.restore", admin::Service::store, of_character_back},
    {"char.erase", admin::Service::store, of_character_erased},
    {"player.list", admin::Service::map, of_players, true, true},
    {"player.kick", admin::Service::map, of_player},
    {"account.list", admin::Service::login, of_accounts, true},
    {"account.show", admin::Service::login, of_account, true},
    {"account.history", admin::Service::login, of_account, true},
    {"account.create", admin::Service::login, of_new_account},
    {"account.password", admin::Service::login, of_password},
    {"account.set", admin::Service::login, of_account_change},
    {"account.delete", admin::Service::login, of_account},
    {"account.restore", admin::Service::login, of_account},
    {"account.erase", admin::Service::login, of_erasing},
    {"account.empty_trash", admin::Service::login, of_emptying},
    {"account.totp", admin::Service::login, of_authenticator},
    {"ban.list", admin::Service::login, of_bans, true},
    {"ban.account", admin::Service::login, of_account_ban},
    {"ban.ip", admin::Service::login, of_address_ban},
    {"ban.lift", admin::Service::login, of_lift},
}};

Allowed const* find_allowed(std::string_view name) noexcept
{
    for (auto const& one : allowed)
        if (one.name == name)
            return &one;
    return nullptr;
}

cm::unexpected<admin::ApiError> no(std::string_view code, std::string message)
{
    return cm::unexpected(admin::make_error(code, std::move(message)));
}

} // namespace

cm::expected<Order, admin::ApiError> read_order(std::string_view body)
{
    error_code error;
    auto const value = json::parse(body, error, {}, {.max_depth = 3});
    auto const* const given = error ? nullptr : value.if_object();
    auto const* const name = given != nullptr ? given->if_contains("name") : nullptr;
    auto const* const args = given != nullptr ? given->if_contains("args") : nullptr;
    if (given == nullptr || given->size() != 2 || name == nullptr || !name->is_string() || args == nullptr || !args->is_object())
        return no(admin::code::bad_request, "not an order");
    auto const* const found = find_allowed(name->get_string());
    if (found == nullptr)
        return no(admin::code::unknown_command, "the page cannot ask for this");
    for (auto const& one : args->get_object())
    {
        if (std::ranges::find(found->args, std::string_view{one.key()}) == found->args.end())
            return no(admin::code::invalid_argument, "the page cannot give this argument");
        if (one.value().is_structured() || one.value().is_null())
            return no(admin::code::invalid_argument, "an argument is a text, a number, true or false");
    }
    Order out{.to = found->to, .name = std::string{found->name}, .args = args->get_object(), .only_reads = found->only_reads, .watched = found->watched};
    // Nothing of the page would be left to start it again.
    if (auto const* service = out.args.if_contains("service");
        out.name == "service.stop" && service != nullptr && service->is_string() && service->get_string() == admin::to_string(admin::Service::web))
        return no(admin::code::invalid_argument, "the page cannot stop itself: cm service stop web");
    // A new one answers its secret, which has no place here.
    if (auto const* enable = out.args.if_contains("enable"); out.name == "account.totp" && (enable == nullptr || *enable != false))
        return no(admin::code::invalid_argument, "the page can only remove an authenticator: cm account totp <name> on");
    return out;
}

std::string shown(Order const& order)
{
    std::string out = order.name;
    for (auto const& one : order.args)
        out += std::format(" {}={}", std::string_view{one.key()},
            one.key() == "password" ? "(not shown)" : link::printable_text(json::serialize(one.value()).substr(0, 64)));
    return out;
}

// One order, from the connection to the answer: `m_done` is called once, from the io_context.
class Orders::Call : public std::enable_shared_from_this<Orders::Call>
{
public:
    Call(asio::io_context& io, std::string_view service, std::string request, std::function<void(admin::Result)> done)
        : m_socket(io), m_timer(io), m_service(service), m_out(std::move(request)), m_done(std::move(done))
    {
    }

    void start(std::filesystem::path const& path, std::chrono::milliseconds patience)
    {
        error_code error;
        {
            // Made or refused at once, never waited for.
            admin::SocketName const name{path};
            if (!name.ok())
                return finish(unreachable("its folder cannot be entered"));
            (void)m_socket.open(Local{}, error);
            if (!error)
                (void)m_socket.non_blocking(true, error);
            if (!error)
                (void)m_socket.connect(Local::endpoint{name.name()}, error);
        }
        if (error)
            return finish(unreachable(error.message()));
        m_timer.expires_after(patience);
        m_timer.async_wait([self = shared_from_this()](error_code const& over) {
            if (!over)
                self->finish(no("no_answer", std::format("{} has not answered yet: it may still do it", self->m_service)));
        });
        asio::async_write(m_socket, asio::buffer(m_out), [self = shared_from_this()](error_code const& failed, std::size_t) {
            if (failed)
                return self->finish(self->unreachable(failed.message()));
            asio::async_read_until(self->m_socket, asio::dynamic_buffer(self->m_in, max_answer), '\n', [self](error_code const& cut, std::size_t size) {
                if (cut)
                    return self->finish(no("no_answer", std::format("{} went without an answer: {}", self->m_service, cut.message())));
                auto reply = admin::parse_reply(std::string_view{self->m_in}.substr(0, size - 1));
                self->finish(reply ? std::move(reply->result) : admin::Result{no(admin::code::internal, "its answer cannot be read")});
            });
        });
    }

    void finish(admin::Result result)
    {
        if (!m_done)
            return;
        m_timer.cancel();
        error_code ignored;
        (void)m_socket.close(ignored);
        std::exchange(m_done, nullptr)(std::move(result));
    }

private:
    static constexpr std::size_t max_answer = std::size_t{4} << 20U; // ten thousand players

    [[nodiscard]] admin::Result unreachable(std::string const& why) const
    {
        return no(admin::code::unavailable, std::format("{} cannot be reached: {}", m_service, why));
    }

    Local::socket m_socket;
    asio::steady_timer m_timer;
    std::string_view m_service; // of admin::to_string
    std::string m_out;
    std::string m_in;
    std::function<void(admin::Result)> m_done;
};

Orders::Orders(asio::io_context& io, std::filesystem::path data_dir, std::chrono::milliseconds patience)
    : m_io(io), m_data_dir(std::move(data_dir)), m_patience(patience)
{
}

Orders::~Orders() = default;

asio::awaitable<admin::Result> Orders::give(Order order)
{
    std::erase_if(m_calls, [](auto const& one) { return one.expired(); });
    if (m_stopped || m_calls.size() >= max_at_once)
        co_return no(admin::code::unavailable, m_stopped ? "the page is stopping" : "too many orders at once: try again");
    co_return co_await asio::async_initiate<asio::use_awaitable_t<> const, void(admin::Result)>(
        [this](auto given_handler, Order const& what) {
            auto guard = asio::make_work_guard(asio::get_associated_executor(given_handler));
            // Posted: nothing is answered before the one who asks waits. Shared: std::function copies.
            auto const handler = std::make_shared<decltype(given_handler)>(std::move(given_handler));
            auto const call = std::make_shared<Call>(m_io, admin::to_string(what.to),
                admin::encode_request({.id = 1, .name = what.name, .args = what.args}), [handler, guard](admin::Result result) {
                    asio::post(guard.get_executor(), [handler, result = std::move(result)]() mutable { std::move(*handler)(std::move(result)); });
                });
            m_calls.push_back(call);
            call->start(admin::socket_path(m_data_dir, what.to), m_patience);
        },
        asio::use_awaitable, std::move(order));
}

void Orders::stop()
{
    m_stopped = true;
    for (auto const& one : std::exchange(m_calls, {}))
        if (auto const call = one.lock())
            call->finish(no(admin::code::unavailable, "the page is stopping"));
}

} // namespace cm::web
