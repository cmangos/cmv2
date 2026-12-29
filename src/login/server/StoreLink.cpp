// SPDX-License-Identifier: MIT
#include "login/server/StoreLink.h"

#include <cm/link/Tls.h>

#include <chrono>
#include <utility>

namespace cm::login
{

namespace msg = link::msg;

namespace
{
// A database on another machine may be long to say no; the one who asked waits 30 s.
constexpr std::chrono::seconds place_limit{20};
constexpr std::chrono::seconds erase_limit{60}; // it goes on without us, and says so when it is asked again
} // namespace

struct StoreLink::Impl
{
    Impl(cm::log::Log& given_log, Handlers given) : log(given_log), handlers(std::move(given)) {}

    cm::log::Log& log;
    Handlers handlers;
    std::shared_ptr<link::Reconnector> reconnector;
    std::string last_error;
    bool stopped = false;
};

StoreLink::StoreLink(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

StoreLink::~StoreLink()
{
    stop();
}

cm::expected<std::unique_ptr<StoreLink>, std::string> StoreLink::open(
    boost::asio::io_context& io, cm::log::Log& log, StoreLinkOptions const& options, Handlers handlers)
{
    auto tls = link::make_tls_context(options.key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    link::Reconnector::Options wanted;
    wanted.client.host = options.host;
    wanted.client.port = options.port;
    wanted.client.server_key = options.centre_key;
    wanted.client.name = "login";
    wanted.client.software = options.software;
    wanted.client.server_role = link::PeerRole::store;
    wanted.client.role = link::PeerRole::login;
    wanted.client.transport = options.transport;

    auto impl = std::make_shared<Impl>(log, std::move(handlers));
    impl->reconnector = link::Reconnector::create(io.get_executor(), std::move(*tls), std::move(wanted));
    std::weak_ptr<Impl> const weak = impl;
    impl->reconnector->on_connected([weak](std::shared_ptr<link::Connection> const& connection) {
        auto const self = weak.lock();
        if (!self || self->stopped)
            return;
        self->last_error.clear();
        self->log.info("connected to the store service ({})", connection->local() ? "same machine" : "network");
        connection->on<msg::RealmsReady>([weak](msg::RealmsReady const& ready) {
            if (auto const there = weak.lock(); there && !there->stopped)
                there->handlers.on_ready(ready);
        });
        connection->on<msg::CharacterCounts>([weak](msg::CharacterCounts const& counts) {
            if (auto const there = weak.lock(); there && !there->stopped)
                there->handlers.on_counts(counts);
        });
        self->handlers.on_connected();
    });
    impl->reconnector->on_disconnected([weak](link::Error const& error) {
        auto const self = weak.lock();
        if (!self || self->stopped)
            return;
        self->log.warning("the store service is gone: {}. The realms are shown offline until it is back", error.message);
        self->handlers.on_lost();
    });
    impl->reconnector->on_failed([weak](link::Error const& error, std::chrono::milliseconds) {
        auto const self = weak.lock();
        if (!self || self->stopped || self->last_error == error.message)
            return;
        self->last_error = error.message; // said once
        self->log.print(cm::log::Level::detail, "the store service cannot be reached yet: {}", error.message);
    });
    impl->reconnector->start();
    return std::unique_ptr<StoreLink>{new StoreLink(std::move(impl))};
}

void StoreLink::place(msg::RealmPlace const& wanted, std::function<void(cm::expected<void, std::string>)> done)
{
    auto const connection = m_impl->reconnector->connection();
    if (!connection)
        return done(cm::unexpected(std::string{"the store service, which keeps the characters, does not answer (cm status)"}));
    connection->request(wanted,
        [done = std::move(done)](cm::expected<msg::RealmPlaced, link::Error> const& answer) {
            if (!answer)
                return done(cm::unexpected("the store service did not answer: " + answer.error().message));
            if (!answer->done)
                return done(cm::unexpected(answer->why_not));
            done({});
        },
        place_limit);
}

void StoreLink::sessions(msg::SessionTable const& table, std::function<void(bool)> done)
{
    auto const connection = m_impl->reconnector->connection();
    if (!connection)
        return done(false);
    connection->request(table, [done = std::move(done)](cm::expected<msg::SessionTableApplied, link::Error> const& answer) { done(answer.has_value()); });
}

void StoreLink::erase(std::uint32_t account, std::function<void(cm::expected<std::uint32_t, std::string>)> done)
{
    auto const connection = m_impl->reconnector->connection();
    if (!connection)
        return done(cm::unexpected(std::string{"the store service, which keeps the characters, does not answer"}));
    connection->request(msg::AccountErase{.account = account},
        [done = std::move(done)](cm::expected<msg::AccountErased, link::Error> const& answer) {
            if (!answer)
                return done(cm::unexpected("the store service did not answer: " + answer.error().message));
            if (!answer->done)
                return done(cm::unexpected(answer->why_not));
            done(answer->characters);
        },
        erase_limit);
}

std::shared_ptr<link::Connection> StoreLink::connection() const
{
    return m_impl->reconnector->connection();
}

bool StoreLink::connected() const
{
    return connection() != nullptr;
}

std::optional<link::LinkStats> StoreLink::stats() const
{
    return connected() ? std::optional{m_impl->reconnector->stats()} : std::nullopt;
}

void StoreLink::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    m_impl->reconnector->stop(link::GoodbyeReason::shutdown, "the login service stops", std::chrono::seconds{2});
}

} // namespace cm::login
