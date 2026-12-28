// SPDX-License-Identifier: MIT
#include "vault/server/LoginDoor.h"

#include <cm/link/PeerAuthority.h>
#include <cm/link/Tls.h>

#include <format>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;

struct LoginDoor::Impl : std::enable_shared_from_this<Impl>
{
    Impl(cm::log::Log& given_log, Handlers given) : log(given_log), handlers(std::move(given)) {}

    cm::log::Log& log;
    Handlers handlers;
    std::shared_ptr<link::Listener> listener;
    std::shared_ptr<link::Connection> login; // the last one that came
    bool stopped = false;

    void accept(std::shared_ptr<link::Connection> connection)
    {
        if (stopped || connection->peer().role != link::PeerRole::login)
            return connection->close();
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

LoginDoor::LoginDoor(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

LoginDoor::~LoginDoor()
{
    stop();
}

cm::expected<std::unique_ptr<LoginDoor>, std::string> LoginDoor::open(
    boost::asio::io_context& io, cm::log::Log& log, DoorOptions const& options, Handlers handlers)
{
    auto tls = link::make_tls_context(options.key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    auto authority = std::make_shared<link::PeerAuthority>();
    authority->pin_centre(options.login, link::PeerRole::login, 1, "login");
    link::ServerOptions server;
    server.name = "store";
    server.role = link::PeerRole::store;
    server.software = options.software;
    server.transport = options.transport;
    auto impl = std::make_shared<Impl>(log, std::move(handlers));
    std::weak_ptr<Impl> const weak = impl;
    auto listening = link::Listener::listen(io.get_executor(), *tls, options.listen, std::move(authority), std::move(server),
        [weak](std::shared_ptr<link::Connection> connection) {
            if (auto const self = weak.lock())
                self->accept(std::move(connection));
            else
                connection->close();
        });
    if (!listening)
        return cm::unexpected(std::format("the port {}:{}: {}", options.listen.address().to_string(), options.listen.port(), listening.error().message));
    impl->listener = std::move(*listening);
    return std::unique_ptr<LoginDoor>{new LoginDoor(std::move(impl))};
}

void LoginDoor::tell_ready(std::vector<std::uint8_t> const& realms)
{
    msg::RealmsReady out;
    for (auto const realm : realms)
        out.realms.push_back({realm});
    m_impl->tell(out, "which realms are ready");
}

void LoginDoor::tell_counts(msg::CharacterCounts const& counts)
{
    m_impl->tell(counts, "how many characters there are");
}

bool LoginDoor::connected() const noexcept
{
    return m_impl->login != nullptr;
}

std::optional<link::LinkStats> LoginDoor::stats() const
{
    return m_impl->login ? std::optional{m_impl->login->stats()} : std::nullopt;
}

boost::asio::ip::tcp::endpoint LoginDoor::endpoint() const
{
    return m_impl->listener->local_endpoint();
}

void LoginDoor::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    m_impl->listener->stop();
    if (m_impl->login)
        m_impl->login->goodbye(link::GoodbyeReason::shutdown, "the store stops");
}

} // namespace cm::vault
