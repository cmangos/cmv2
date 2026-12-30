// SPDX-License-Identifier: MIT
#include "login/server/Worlds.h"

#include <cm/link/msg/StoreCentre.h>

#include <chrono>
#include <optional>
#include <utility>

namespace cm::login
{

namespace msg = link::msg;

namespace
{

// The number the store knows a world by: always the same, so that one that comes again gives back what it held.
constexpr std::uint64_t process_of(std::uint8_t realm) noexcept
{
    return 100 + std::uint64_t{realm};
}

msg::EntryResult entry_of(msg::ReserveResult result) noexcept
{
    switch (result)
    {
    case msg::ReserveResult::reserved: return msg::EntryResult::ok;
    case msg::ReserveResult::busy: return msg::EntryResult::busy;
    case msg::ReserveResult::not_found: return msg::EntryResult::not_found;
    case msg::ReserveResult::not_owner:
    case msg::ReserveResult::wrong_realm: return msg::EntryResult::not_yours;
    case msg::ReserveResult::quarantined:
    case msg::ReserveResult::must_rename: return msg::EntryResult::quarantined;
    case msg::ReserveResult::unavailable: break;
    }
    return msg::EntryResult::unavailable;
}

} // namespace

struct Worlds::Impl : std::enable_shared_from_this<Impl>
{
    Impl(cm::log::Log& given_log, std::string given_host, Handlers given) : log(given_log), host(std::move(given_host)), handlers(std::move(given)) {}

    cm::log::Log& log;
    std::string host;
    Handlers handlers;
    std::shared_ptr<link::Connection> map;
    std::optional<msg::WorldRealms> told;
    RulesTold rules_told;
    std::optional<msg::WorldsHosted> hosted; // the last it said, even gone: the store must not cut a map that only lost its link to us
    // Versions grow from one login service to the next: the store takes no older one.
    std::uint64_t version = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    bool stopped = false;

    void accept(std::shared_ptr<link::Connection> connection)
    {
        if (map)
            map->close(); // it came again before the end of its old link was seen
        map = std::move(connection);
        told.reset();
        rules_told.forget();
        log.info("the map is connected ({})", map->local() ? "same machine" : "network");
        std::weak_ptr<Impl> const weak = weak_from_this();
        map->on<msg::WorldsHosted>([weak](msg::WorldsHosted now) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->hosted = std::move(now);
            self->tell_store();
            self->tell_relay();
        });
        map->on_close([weak, which = std::weak_ptr{map}](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->map != which.lock())
                return;
            self->map.reset();
            if (self->stopped)
                return;
            self->log.warning("the map is gone: {}. Nobody enters the world until it is back", error.message);
            self->tell_relay();
        });
        look();
    }

    void look()
    {
        if (!map)
            return;
        if (!rules_told.tell(*map, handlers.rules())) // first: a world has them when it opens
        {
            log.warning("the map was not told the rules of the game; its link starts again");
            return map->close();
        }
        auto now = handlers.realms();
        if (told == now)
            return;
        if (auto const sent = map->notify(now); !sent)
        {
            log.warning("the map was not told the realms: {}; its link starts again", sent.error().message);
            return map->close();
        }
        told = std::move(now);
    }

    void tell_store()
    {
        auto const store = handlers.store();
        if (!store || !hosted)
            return;
        msg::PeerRegistry registry;
        registry.version = ++version;
        for (auto const& world : hosted->worlds)
            registry.peers.push_back({.id = process_of(world.realm), .role = link::PeerRole::map, .realm = world.realm, .name = "map", .key = world.key});
        if (!store->notify(registry))
            store->close(); // and it is told everything again
    }

    [[nodiscard]] msg::HostedWorld const* world_of(std::uint8_t realm) const
    {
        if (!map || !hosted)
            return nullptr;
        for (auto const& world : hosted->worlds)
            if (world.realm == realm && world.ready)
                return &world;
        return nullptr;
    }

    // One for each realm that has a world; none, once the map is gone.
    void tell_relay()
    {
        if (!hosted)
            return;
        ++version;
        for (auto const& world : hosted->worlds)
        {
            msg::ProcessDirectory directory{.realm = world.realm, .version = version, .processes = {}};
            if (map)
                directory.processes.push_back({.process = process_of(world.realm), .kind = link::ProcessKind::map, .ready = world.ready, .host = host,
                    .port = hosted->port, .maps = {}});
            handlers.tell_relay(directory);
        }
    }

    void enter(Sessions::Held const& session, std::uint32_t character, std::function<void(msg::WorldEntry const&)> done)
    {
        auto const no = [&done](msg::EntryResult why) { done({.result = why}); };
        if (world_of(session.realm) == nullptr)
            return no(msg::EntryResult::no_host);
        auto const store = handlers.store();
        if (!store)
            return no(msg::EntryResult::unavailable);
        msg::LeaseReserve const reserve{.character = character, .account = session.account, .realm = session.realm, .relay = session.id.relay,
            .session = session.id.session};
        store->request(reserve, [weak = weak_from_this(), reserve, name = session.name, done = std::move(done)](cm::expected<msg::Reserved, link::Error> const& reserved) {
            auto const self = weak.lock();
            if (!self || self->stopped || !reserved)
                return done({.result = msg::EntryResult::unavailable});
            if (reserved->result != msg::ReserveResult::reserved)
                return done({.result = entry_of(reserved->result)});
            self->grant(reserve, name, reserved->position, done);
        });
    }

    void grant(msg::LeaseReserve const& reserved, std::string const& name, msg::Position const& at, std::function<void(msg::WorldEntry const&)> const& done)
    {
        auto const store = handlers.store();
        if (!store || world_of(reserved.realm) == nullptr)
            return done({.result = msg::EntryResult::unavailable});
        msg::LeaseGrant const grant{.character = reserved.character, .realm = reserved.realm, .relay = reserved.relay, .session = reserved.session,
            .holder = process_of(reserved.realm)};
        store->request(grant, [weak = weak_from_this(), grant, name, at, done](cm::expected<msg::Granted, link::Error> const& granted) {
            auto const self = weak.lock();
            if (!self || !granted)
                return done({.result = msg::EntryResult::unavailable});
            switch (granted->result)
            {
            case msg::GrantResult::granted:
                self->log.info("{} enters realm {} with character {}", name, grant.realm, grant.character);
                return done({.result = msg::EntryResult::ok, .process = grant.holder, .map = at.map, .instance = at.instance, .epoch = granted->epoch});
            case msg::GrantResult::busy:
            case msg::GrantResult::not_reserved: return done({.result = msg::EntryResult::busy});
            case msg::GrantResult::wrong_realm: // the store has not heard of this world yet
            case msg::GrantResult::unavailable: break;
            }
            done({.result = msg::EntryResult::unavailable});
        });
    }
};

Worlds::Worlds(cm::log::Log& log, std::string host, Handlers handlers) : m_impl(std::make_shared<Impl>(log, std::move(host), std::move(handlers))) {}

Worlds::~Worlds()
{
    stop();
}

void Worlds::accept(std::shared_ptr<link::Connection> connection)
{
    if (m_impl->stopped)
        return connection->close();
    m_impl->accept(std::move(connection));
}

void Worlds::look()
{
    if (!m_impl->stopped)
        m_impl->look();
}

void Worlds::tell_store()
{
    m_impl->tell_store();
}

void Worlds::tell_relay()
{
    m_impl->tell_relay();
}

void Worlds::enter(Sessions::Held const& session, std::uint32_t character, std::function<void(msg::WorldEntry const&)> done)
{
    m_impl->enter(session, character, std::move(done));
}

bool Worlds::connected() const noexcept
{
    return m_impl->map != nullptr;
}

std::optional<std::uint32_t> Worlds::players(std::uint8_t realm) const
{
    auto const* const world = m_impl->world_of(realm);
    return world == nullptr ? std::nullopt : std::optional{world->players};
}

void Worlds::stop()
{
    if (std::exchange(m_impl->stopped, true))
        return;
    if (m_impl->map)
        m_impl->map->goodbye(link::GoodbyeReason::shutdown, "the login service stops");
}

} // namespace cm::login
