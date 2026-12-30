// SPDX-License-Identifier: MIT
#include "login/server/RelayDoor.h"

#include <cm/link/PeerAuthority.h>
#include <cm/link/Text.h>
#include <cm/link/Tls.h>

#include <chrono>
#include <format>
#include <optional>
#include <utility>

namespace cm::login
{

namespace msg = link::msg;

namespace
{

constexpr std::uint64_t relay_id = 1; // there is one
constexpr std::uint64_t map_id = 2;   // likewise

msg::SessionEntry entry_of(Sessions::Held const& held)
{
    return {.relay = held.id.relay, .session = held.id.session, .account = held.account, .security = held.security,
        .expansion = link::last_expansion, .client_family = held.family};
}

} // namespace

struct RelayDoor::Impl : std::enable_shared_from_this<Impl>
{
    Impl(cm::log::Log& given_log, Sessions& given_sessions, Handlers given) : log(given_log), sessions(given_sessions), handlers(std::move(given)) {}

    cm::log::Log& log;
    Sessions& sessions;
    Handlers handlers;
    std::shared_ptr<link::Listener> listener;
    std::shared_ptr<link::Connection> relay; // the last one that came
    std::optional<msg::RelayRealms> told;
    RulesTold rules_told;
    std::map<std::uint8_t, std::string> why_not;
    std::map<std::uint64_t, Sessions::Id> kicks; // asked, not done yet
    std::uint64_t next_command = 1;
    std::uint64_t table_version = 0;
    bool stopped = false;

    void accept(std::shared_ptr<link::Connection> connection)
    {
        if (!stopped && connection->peer().role == link::PeerRole::map && handlers.on_map)
            return handlers.on_map(std::move(connection));
        if (stopped || connection->peer().role != link::PeerRole::relay)
            return connection->close();
        if (relay)
            relay->close(); // it came again before the end of its old link was seen
        relay = std::move(connection);
        told.reset();
        rules_told.forget();
        kicks.clear();
        log.info("the relay is connected ({})", relay->local() ? "same machine" : "network");
        std::weak_ptr<Impl> const weak = weak_from_this();
        relay->on<msg::RelayHello>([weak](msg::RelayHello const& hello, link::Responder<msg::RelayHello> const& answer) {
            if (auto const self = weak.lock(); self && !self->stopped)
                (void)answer.reply(self->welcome(hello));
        });
        relay->on<msg::SessionOpen>([weak](msg::SessionOpen const& asked, link::Responder<msg::SessionOpen> const& answer) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->open_session(asked, answer);
            else
                answer.fail(link::Errc::unavailable, "the login service stops");
        });
        relay->on<msg::SessionClose>([weak](msg::SessionClose const& asked, link::Responder<msg::SessionClose> const& answer) {
            if (auto const self = weak.lock(); self && !self->stopped)
                (void)answer.reply({.freed = self->close_session({relay_id, asked.session})});
        });
        relay->on<msg::EnterWorld>([weak](msg::EnterWorld const& asked, link::Responder<msg::EnterWorld> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return answer.fail(link::Errc::unavailable, "the login service stops");
            auto const* const held = self->sessions.find({relay_id, asked.session});
            if (held == nullptr)
                return void(answer.reply({.result = msg::EntryResult::no_session}));
            if (!self->handlers.enter)
                return void(answer.reply({.result = msg::EntryResult::no_host}));
            self->handlers.enter(*held, asked.character, [answer](msg::WorldEntry const& entry) { (void)answer.reply(entry); });
        });
        relay->on<msg::CommandAck>([weak](msg::CommandAck const& done) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            if (auto const kick = self->kicks.find(done.command_id); kick != self->kicks.end())
            {
                self->close_session(kick->second);
                self->kicks.erase(kick);
            }
        });
        relay->on<msg::RelayServes>([weak](msg::RelayServes const& serves) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->take_doors(serves);
        });
        relay->on_close([weak, which = std::weak_ptr{relay}](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->relay != which.lock())
                return;
            self->relay.reset();
            if (self->stopped)
                return;
            self->log.warning("the relay is gone: {}. The realms are shown offline until it is back", error.message);
            self->why_not.clear();
            self->handlers.on_doors({});
        });
        tell_realms();
        if (handlers.on_relay)
            handlers.on_relay();
    }

    void tell_realms()
    {
        if (!relay)
            return;
        if (!rules_told.tell(*relay, handlers.rules()))
        {
            log.warning("the relay was not told the rules of the game; its link starts again");
            return relay->close();
        }
        auto now = handlers.realms();
        if (told == now)
            return;
        if (auto const sent = relay->notify(now); !sent)
        {
            log.warning("the relay was not told the realms: {}; its link starts again", sent.error().message);
            return relay->close();
        }
        told = std::move(now);
    }

    void take_doors(msg::RelayServes const& serves)
    {
        std::set<std::uint8_t> open;
        std::map<std::uint8_t, std::string> closed;
        for (auto const& one : serves.realms)
        {
            if (one.why_not.empty())
                open.insert(one.realm);
            else
                closed.emplace(one.realm, one.why_not);
        }
        for (auto const& [realm, why] : closed)
            if (auto const before = why_not.find(realm); before == why_not.end() || before->second != why)
                log.warning("realm {} cannot be reached by its clients: {}", realm, why);
        why_not = std::move(closed);
        handlers.on_doors(std::move(open));
    }

    msg::RelayWelcome welcome(msg::RelayHello const& hello)
    {
        msg::RelayWelcome out;
        out.unknown = sessions.adopt(relay_id, hello.sessions, handlers.now());
        for (auto const& held : sessions.all())
            out.facts.push_back(sessions.tell(held.id, Sessions::Tells::later, handlers.now()));
        if (!hello.sessions.empty())
            log.info("the relay brought {} sessions back, {} of them closed", hello.sessions.size(), out.unknown.size());
        tell_store_all();
        return out;
    }

    void tell_store_all()
    {
        msg::SessionTable table;
        table.version = ++table_version;
        table.full = true;
        for (auto const& held : sessions.all())
            table.opened.push_back(entry_of(held));
        handlers.tell_store(table, [](bool) {});
    }

    void open_session(msg::SessionOpen const& asked, link::Responder<msg::SessionOpen> const& answer)
    {
        auto opening = sessions.open(relay_id, asked, handlers.now());
        if (opening.in_the_way)
            kick(*opening.in_the_way, msg::KickReason::logged_in_elsewhere);
        if (opening.answer.verdict != msg::SessionVerdict::ok)
        {
            if (opening.answer.verdict != msg::SessionVerdict::unavailable)
                log.info("{} from {} does not enter realm {}: {}", link::printable_text(asked.account), link::printable_text(asked.address), asked.realm,
                    opening.full ? "it is full" : link::to_string(opening.answer.verdict));
            return void(answer.reply(opening.answer));
        }
        Sessions::Id const id{relay_id, asked.session};
        msg::SessionTable table;
        table.version = ++table_version;
        table.opened.push_back(entry_of(*sessions.find(id)));
        handlers.tell_store(table, [weak = weak_from_this(), id, answer, opened = std::move(opening.answer)](bool known) mutable {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            if (!known) // without the store there is no character to show: it asks again
            {
                self->sessions.forget(id);
                opened.verdict = msg::SessionVerdict::unavailable;
            }
            else if (self->sessions.find(id) != nullptr) // as they are now, not when it asked
                opened.facts = self->sessions.tell(id, Sessions::Tells::opening, self->handlers.now());
            (void)answer.reply(opened);
        });
    }

    bool close_session(Sessions::Id id)
    {
        if (!sessions.close(id, handlers.now()))
            return false;
        msg::SessionTable table;
        table.version = ++table_version;
        table.closed.push_back({.relay = id.relay, .session = id.session});
        handlers.tell_store(table, [](bool) {});
        return true;
    }

    // Who was silenced while he plays is so at once, and speaks again as soon as he may.
    void tell_facts()
    {
        if (!relay)
            return;
        msg::AccountFacts facts{.full = false, .accounts = sessions.changed(handlers.now())};
        if (facts.accounts.empty())
            return;
        if (auto const sent = relay->notify(facts); !sent)
        {
            log.warning("the relay was not told of {} accounts: {}; its link starts again", facts.accounts.size(), sent.error().message);
            relay->close(); // and it is told of all of them
        }
    }

    void kick(Sessions::Held const& held, msg::KickReason why)
    {
        for (auto const& [command, id] : kicks)
            if (id == held.id)
                return; // asked already
        if (!relay)
            return;
        auto const command = next_command++;
        if (relay->notify(msg::Kick{.command_id = command, .session = held.id.session, .account = held.account, .reason = why, .message = {}}))
        {
            kicks.emplace(command, held.id);
            log.info("{} is sent away from realm {}: {}", held.name, held.realm, link::to_string(why));
        }
    }
};

RelayDoor::RelayDoor(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

RelayDoor::~RelayDoor()
{
    stop();
}

cm::expected<std::unique_ptr<RelayDoor>, std::string> RelayDoor::open(
    boost::asio::io_context& io, cm::log::Log& log, RelayDoorOptions const& options, Sessions& sessions, Handlers handlers)
{
    auto tls = link::make_tls_context(options.key);
    if (!tls)
        return cm::unexpected("TLS: " + tls.error().message);
    auto authority = std::make_shared<link::PeerAuthority>();
    authority->pin_centre(options.relay, link::PeerRole::relay, relay_id, "relay");
    if (options.map)
        authority->pin_centre(*options.map, link::PeerRole::map, map_id, "map");
    link::ServerOptions server;
    server.name = "login";
    server.role = link::PeerRole::login;
    server.software = options.software;
    server.transport = options.transport;
    auto impl = std::make_shared<Impl>(log, sessions, std::move(handlers));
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
    return std::unique_ptr<RelayDoor>{new RelayDoor(std::move(impl))};
}

void RelayDoor::look()
{
    if (m_impl->stopped)
        return;
    m_impl->tell_realms();
    m_impl->tell_facts();
    m_impl->sessions.purge(m_impl->handlers.now());
    for (auto const& [held, why] : m_impl->sessions.ended(m_impl->handlers.now()))
        m_impl->kick(held, why);
}

void RelayDoor::tell_store_all()
{
    m_impl->tell_store_all();
}

void RelayDoor::tell_relay(msg::ProcessDirectory const& directory)
{
    if (!m_impl->relay)
        return;
    if (auto const sent = m_impl->relay->notify(directory); !sent)
        m_impl->relay->close(); // and it is told everything again
}

bool RelayDoor::connected() const noexcept
{
    return m_impl->relay != nullptr;
}

std::map<std::uint8_t, std::string> const& RelayDoor::why_not() const noexcept
{
    return m_impl->why_not;
}

boost::asio::ip::tcp::endpoint RelayDoor::endpoint() const
{
    return m_impl->listener->local_endpoint();
}

void RelayDoor::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    m_impl->listener->stop();
    if (m_impl->relay)
        m_impl->relay->goodbye(link::GoodbyeReason::shutdown, "the login service stops");
}

} // namespace cm::login
