// SPDX-License-Identifier: MIT
#include "vault/server/Door.h"

#include <cm/link/Tls.h>

#include <algorithm>
#include <format>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

struct Door::Impl : std::enable_shared_from_this<Impl>
{
    Impl(cm::log::Log& given_log, Handlers given) : log(given_log), handlers(std::move(given)) {}

    cm::log::Log& log;
    Handlers handlers;
    std::optional<link::Fingerprint> relay;
    std::optional<link::Fingerprint> social;
    std::shared_ptr<link::PeerAuthority> authority = std::make_shared<link::PeerAuthority>();
    std::vector<std::weak_ptr<link::Connection>> game; // of maps and relays
    std::shared_ptr<link::Listener> listener;
    std::shared_ptr<link::Connection> login; // the last one that came
    bool stopped = false;

    void accept(std::shared_ptr<link::Connection> connection)
    {
        if (stopped)
            return connection->close();
        if (relay && connection->peer().key == *relay && handlers.on_relay)
            return handlers.on_relay(std::move(connection));
        if (social && connection->peer().key == *social && handlers.on_social)
            return handlers.on_social(std::move(connection));
        if (connection->peer().role != link::PeerRole::login)
            return accept_game(connection);
        if (login)
            login->close(); // it came again before the end of its old link was seen
        login = std::move(connection);
        log.info("the login service is connected ({})", login->local() ? "same machine" : "network");
        std::weak_ptr<Impl> const weak = weak_from_this();
        login->on<msg::RealmPlace>([weak](msg::RealmPlace wanted, link::Responder<msg::RealmPlace> answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return answer.fail(link::Errc::unavailable, "the store stops");
            self->handlers.on_place(std::move(wanted), [answer = std::move(answer)](msg::RealmPlaced const& placed) { (void)answer.reply(placed); });
        });
        login->on<msg::SessionTable>([weak](msg::SessionTable const& table, link::Responder<msg::SessionTable> const& answer) {
            if (auto const self = weak.lock(); self && !self->stopped && self->handlers.on_sessions)
                (void)answer.reply(self->handlers.on_sessions(table));
            else
                answer.fail(link::Errc::unavailable, "the store stops");
        });
        login->on<msg::PeerRegistry>([weak](msg::PeerRegistry const& registry) {
            if (auto const self = weak.lock())
                self->know(registry);
        });
        serve<msg::LeaseReserve>([](Handlers const& to, msg::LeaseReserve const& wanted, auto say) { to.on_reserve(wanted, std::move(say)); });
        serve<msg::LeaseGrant>([authority = authority](Handlers const& to, msg::LeaseGrant const& wanted, auto say) {
            auto const map = authority->process(wanted.holder);
            to.on_grant(wanted, map && map->role == link::PeerRole::map ? std::optional<std::int64_t>{map->realm} : std::nullopt, std::move(say));
        });
        serve<msg::AccountErase>([](Handlers const& to, msg::AccountErase const& wanted, auto say) { to.on_erase(wanted, std::move(say)); });
        login->on<msg::HolderOf>([weak](msg::HolderOf const& wanted, link::Responder<msg::HolderOf> const& answer) {
            if (auto const self = weak.lock(); self && !self->stopped)
                return self->handlers.on_find(wanted, [answer](std::optional<msg::Holder> const& holder) {
                    if (holder)
                        (void)answer.reply(*holder);
                    else
                        answer.fail(link::Errc::unavailable, "its database does not answer now");
                });
            answer.fail(link::Errc::unavailable, "the store stops");
        });
        login->on<msg::ProcessDead>([weak, from = std::weak_ptr{login}](msg::ProcessDead const& gone) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            // Without an ack, it is said again.
            self->handlers.on_dead(gone.process, [from, id = gone.command_id](bool written) {
                if (auto const to = from.lock(); to && written)
                    (void)to->notify(msg::CommandAck{.command_id = id, .result = link::CommandResult::done, .code = 0, .value = 0, .detail = {}});
            });
        });
        login->on_close([weak, which = std::weak_ptr{login}](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->login != which.lock())
                return;
            self->login.reset();
            if (!self->stopped)
                self->log.info("the login service is gone: {}", error.message);
        });
        handlers.on_login();
    }

    // A request of the login service whose answer comes later.
    template <class T, class F>
    void serve(F const& ask)
    {
        login->on<T>([weak = weak_from_this(), ask](T const& wanted, link::Responder<T> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return answer.fail(link::Errc::unavailable, "the store stops");
            ask(self->handlers, wanted, [answer](typename T::Reply const& reply) { (void)answer.reply(reply); });
        });
    }

    void accept_game(std::shared_ptr<link::Connection> const& connection)
    {
        auto const process = authority->process(connection->peer().id);
        if (!process)
            return connection->close(); // gone from the registry since it was let in
        std::erase_if(game, [](auto const& one) { return one.expired(); });
        game.push_back(connection);
        if (process->role == link::PeerRole::map)
            handlers.on_map(connection, *process);
        else
            log.info("{} {} is connected", link::to_string(process->role), process->name);
    }

    void know(msg::PeerRegistry const& registry)
    {
        std::vector<link::Fingerprint> gone;
        if (!authority->update(registry, gone))
            return;
        for (auto const& one : game)
            if (auto const connection = one.lock(); connection && std::ranges::find(gone, connection->peer().key) != gone.end())
                connection->goodbye(link::GoodbyeReason::revoked, "not a process of this server any more");
    }

    template <class T>
    void tell(T const& message, std::string_view what) const
    {
        if (!login)
            return;
        // Never lost quietly: it would be wrong until the next change. Without the link, it is told everything again.
        if (auto const sent = login->notify(message); !sent)
        {
            log.warning("the login service was not told {}: {}; its link starts again", what, sent.error().message);
            login->close();
        }
    }
};

Door::Door(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Door::~Door()
{
    stop();
}

cm::expected<std::unique_ptr<Door>, std::string> Door::open(
    boost::asio::io_context& io, cm::log::Log& log, DoorOptions const& options, Handlers handlers)
{
    auto tls = link::make_tls_context(options.key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    link::ServerOptions server;
    server.name = "store";
    server.role = link::PeerRole::store;
    server.software = options.software;
    server.transport = options.transport;
    auto impl = std::make_shared<Impl>(log, std::move(handlers));
    impl->authority->pin_centre(options.login, link::PeerRole::login, 1, "login");
    impl->relay = options.relay;
    if (options.relay)
        impl->authority->pin_centre(*options.relay, link::PeerRole::relay, 2, "relay");
    impl->social = options.social;
    if (options.social)
        impl->authority->pin_centre(*options.social, link::PeerRole::social, 3, "social");
    std::weak_ptr<Impl> const weak = impl;
    auto listening = link::Listener::listen(io.get_executor(), *tls, options.listen, impl->authority, std::move(server),
        [weak](std::shared_ptr<link::Connection> connection) {
            if (auto const self = weak.lock())
                self->accept(std::move(connection));
            else
                connection->close();
        });
    if (!listening)
        return cm::unexpected(std::format("the port {}:{}: {}", options.listen.address().to_string(), options.listen.port(), listening.error().message));
    impl->listener = std::move(*listening);
    return std::unique_ptr<Door>{new Door(std::move(impl))};
}

void Door::tell_ready(std::vector<std::uint8_t> const& realms)
{
    msg::RealmsReady out;
    for (auto const realm : realms)
        out.realms.push_back({realm});
    m_impl->tell(out, "which realms are ready");
}

void Door::tell_counts(msg::CharacterCounts const& counts)
{
    m_impl->tell(counts, "how many characters there are");
}

bool Door::connected() const noexcept
{
    return m_impl->login != nullptr;
}

std::optional<link::LinkStats> Door::stats() const
{
    return m_impl->login ? std::optional{m_impl->login->stats()} : std::nullopt;
}

boost::asio::ip::tcp::endpoint Door::endpoint() const
{
    return m_impl->listener->local_endpoint();
}

void Door::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    m_impl->listener->stop();
    if (m_impl->login)
        m_impl->login->goodbye(link::GoodbyeReason::shutdown, "the store stops");
}

} // namespace cm::vault
