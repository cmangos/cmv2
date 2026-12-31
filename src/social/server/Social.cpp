// SPDX-License-Identifier: MIT
#include "social/server/Social.h"

#include <cm/link/PeerAuthority.h>
#include <cm/link/Reconnector.h>
#include <cm/link/Tls.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialMap.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/link/msg/StoreTicket.h>

#include <boost/asio/steady_timer.hpp>
#include <boost/json/array.hpp>

#include <array>
#include <chrono>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace cm::social
{

namespace asio = boost::asio;
namespace json = boost::json;
namespace msg = link::msg;
using namespace std::chrono_literals;
using ConnectionPtr = std::shared_ptr<link::Connection>;

namespace
{

constexpr ProcessId relay_id = 1; // there is one of each
constexpr ProcessId map_id = 2;
constexpr auto tick_every = 100ms;
constexpr auto pump_every = 2ms;

struct Session // of the relay
{
    RealmId realm = 0;
    Guid guid = 0;
};

std::int64_t number(auto value)
{
    return static_cast<std::int64_t>(value);
}

} // namespace

struct Social::Impl : std::enable_shared_from_this<Impl>
{
    Impl(asio::io_context& given_io, cm::log::Log& given_log, SocialOptions given)
        : io(given_io), log(given_log), options(std::move(given)), distributor(options.distribution), tick_timer(io), pump_timer(io)
    {
    }

    asio::io_context& io;
    cm::log::Log& log;
    SocialOptions options;
    Distributor distributor;
    Accounts accounts;
    std::map<RealmId, std::unique_ptr<Realm>> realms;
    std::unordered_map<SessionId, Session> sessions;
    std::shared_ptr<link::Listener> listener;
    ConnectionPtr relay; // the last one that came
    ConnectionPtr map;
    std::uint64_t relay_links = 0;
    std::shared_ptr<link::Reconnector> store;
    std::shared_ptr<gamedata::Dungeons const> dungeons;
    std::string last_error; // of the store, said once
    asio::steady_timer tick_timer;
    asio::steady_timer pump_timer;
    bool pumping = false;
    bool stopped = false;

    cm::expected<void, std::string> open()
    {
        auto tls = link::make_tls_context(options.server_key);
        if (!tls)
            return cm::unexpected("TLS: " + tls.error().message);
        auto authority = std::make_shared<link::PeerAuthority>();
        authority->pin_centre(options.relay, link::PeerRole::relay, relay_id, "relay");
        authority->pin_centre(options.map, link::PeerRole::map, map_id, "map");
        link::ServerOptions server;
        server.name = "social";
        server.role = link::PeerRole::social;
        server.software = options.software;
        server.transport = options.transport;
        auto const weak = weak_from_this();
        auto listening = link::Listener::listen(io.get_executor(), *tls, options.listen, std::move(authority), std::move(server), [weak](ConnectionPtr connection) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->accept(std::move(connection));
            else
                connection->close();
        });
        if (!listening)
            return cm::unexpected("the port " + std::to_string(options.listen.port()) + ": " + listening.error().message);
        listener = std::move(*listening);
        if (options.store.port != 0)
            if (auto const opened = open_store(); !opened)
                return opened;
        tick();
        return {};
    }

    Realm& realm(RealmId id)
    {
        auto& at = realms[id];
        if (!at)
        {
            at = std::make_unique<Realm>(id, distributor, accounts, options.limits);
            at->channels.set_resuming(relay_links <= 1);
            at->finder.set_dungeons(dungeons);
            at->people.set_store([this](msg::ContactWrite const& wanted, auto done) { return write(wanted, std::move(done)); });
            at->groups.set_store([this](msg::GroupEdit const& wanted, auto done) { return ask_store(wanted, "a group", std::move(done)); });
            at->guilds.set_store([this](msg::GuildEdit const& wanted, auto done) { return ask_store(wanted, "a guild", std::move(done)); },
                [this](msg::GuildLogQuery const& wanted, auto done) { return ask_store(wanted, "the log of a guild", std::move(done)); });
            at->calendar.set_store([this](msg::CalendarAsk const& wanted, auto done) { return ask_store(wanted, "the calendar", std::move(done)); });
            at->guilds.set_map([this, id](Player const& player, std::uint32_t guild, std::uint8_t rank) {
                if (map && !map->notify(msg::PlayerGuild{.realm = id, .character = player.guid, .guild = guild, .rank = rank}))
                    map->close(); // it must know
            });
            at->groups.set_map([this, id](Player const& player, Groups::OnMap const& its) {
                if (map && !map->notify(msg::PlayerGroup{.realm = id, .character = player.guid, .group = its.group, .subgroup = its.subgroup, .leads = its.leads}))
                    map->close();
            });
            if (store && store->connection())
            {
                at->people.contacts().connected();
                at->mirrors.connected({});
            }
        }
        return *at;
    }

    void tick()
    {
        auto const now = Clock::now();
        for (auto& [id, one] : realms)
            one->tick(now);
        load();
        pump();
        tick_timer.expires_after(tick_every);
        tick_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            if (auto const self = weak.lock(); self && !error && !self->stopped)
                self->tick();
        });
    }

    // What the relay's link could not take at once.
    void pump()
    {
        if (pumping || stopped || !distributor.backlog())
            return;
        pumping = true;
        pump_timer.expires_after(pump_every);
        pump_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            auto const self = weak.lock();
            if (!self)
                return;
            self->pumping = false;
            if (error || self->stopped)
                return;
            self->distributor.pump();
            self->pump();
        });
    }

    // Its messages, while it is the one that counts.
    template <class M, class F>
    void hear(ConnectionPtr const& from, ConnectionPtr Impl::* which, F work)
    {
        from->on<M>([weak = weak_from_this(), raw = std::weak_ptr{from}, which, work](M const& message) {
            auto const self = weak.lock();
            if (!self || self->stopped || (*self).*which != raw.lock())
                return;
            work(*self, message);
            self->pump();
        });
    }

    void accept(ConnectionPtr connection)
    {
        bool const is_relay = connection->peer().role == link::PeerRole::relay;
        auto const which = is_relay ? &Impl::relay : &Impl::map;
        auto& place = this->*which;
        if (place)
        {
            place->close(); // it came again before the end of its old link was seen
            is_relay ? relay_is_gone() : void();
        }
        place = std::move(connection);
        log.info("the {} is connected ({})", is_relay ? "relay" : "map", place->local() ? "same machine" : "network");
        place->on_close([weak = weak_from_this(), raw = std::weak_ptr{place}, which, is_relay](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || (*self).*which != raw.lock())
                return;
            ((*self).*which).reset();
            if (self->stopped)
                return;
            self->log.warning("the {} is gone: {}. Who is in the world stays as it was", is_relay ? "relay" : "map", error.message);
            if (is_relay)
                self->relay_is_gone();
        });
        if (is_relay)
            serve_relay();
        else
            serve_map();
    }

    // --- The relay ---

    void relay_is_gone()
    {
        distributor.detach(relay_id);
        for (auto& [id, one] : realms)
            one->chat.relay_gone(relay_id);
    }

    void serve_relay()
    {
        ++relay_links;
        for (auto& [id, one] : realms)
            one->channels.set_resuming(relay_links <= 1);
        distributor.attach(relay_id, std::make_shared<ConnectionPort>(relay));
        hear<msg::SocialPlayers>(relay, &Impl::relay, [](Impl& self, msg::SocialPlayers const& now) { self.take_players(now); });
        hear<msg::SocialPlayerGone>(relay, &Impl::relay, [](Impl& self, msg::SocialPlayerGone const& gone) {
            auto const at = self.sessions.find(gone.session);
            if (at == self.sessions.end())
                return;
            auto const session = at->second;
            self.sessions.erase(at);
            if (gone.epoch != 0)
                self.out(session, gone.epoch, gone.quit ? msg::LeaveReason::logout : msg::LeaveReason::linkdead);
        });
        hear<msg::CalendarCommand>(relay, &Impl::relay, [](Impl& self, msg::CalendarCommand const& command) {
            if (auto const at = self.sessions.find(command.session); at != self.sessions.end() && at->second.guid == command.character)
                self.realm(at->second.realm).calendar.command({.relay = relay_id, .session = command.session, .character = command.character}, command);
        });
        ask<msg::ChatSend>([](Chat& chat, msg::ChatSend message) { chat.on_chat(relay_id, std::move(message), Clock::now()); });
        ask<msg::AddonSend>([](Chat& chat, msg::AddonSend message) { chat.on_addon(relay_id, std::move(message), Clock::now()); });
        ask<msg::ChannelCommand>([](Chat& chat, msg::ChannelCommand message) { chat.on_channel(relay_id, std::move(message), Clock::now()); });
        ask<msg::ContactCommand>([](Chat& chat, msg::ContactCommand message) { chat.on_contact(relay_id, std::move(message), Clock::now()); });
        ask<msg::GroupCommand>([](Chat& chat, msg::GroupCommand message) { chat.on_group(relay_id, std::move(message), Clock::now()); });
        ask<msg::GuildCommand>([](Chat& chat, msg::GuildCommand message) { chat.on_guild(relay_id, std::move(message), Clock::now()); });
        ask<msg::DungeonCommand>([](Chat& chat, msg::DungeonCommand message) { chat.on_dungeon(relay_id, std::move(message), Clock::now()); });
        ask<msg::WhoQuery>([](Chat& chat, msg::WhoQuery message) { chat.on_who(relay_id, std::move(message), Clock::now()); });
    }

    // What a session asks, in its realm.
    template <class M, class F>
    void ask(F work)
    {
        hear<M>(relay, &Impl::relay, [work](Impl& self, M message) {
            if (auto const at = self.sessions.find(message.session); at != self.sessions.end())
                work(self.realm(at->second.realm).chat, std::move(message));
        });
    }

    void take_players(msg::SocialPlayers const& now)
    {
        if (now.full)
            sessions.clear();
        for (auto const& one : now.players)
        {
            accounts.set(one.account, Clock::now());
            sessions[one.session] = {.realm = one.realm, .guid = one.character};
        }
        if (!now.full)
            return;
        // Those who went while nobody could tell us.
        for (auto& [id, one] : realms)
            for (auto const guid : one->presence.guids())
                if (auto const* const player = one->presence.find(guid); !sessions.contains(player->route.session))
                    out({.realm = id, .guid = guid}, player->epoch, msg::LeaveReason::linkdead);
    }

    void out(Session const& who, Epoch epoch, msg::LeaveReason why)
    {
        Presence::Changes changes;
        auto& its = realm(who.realm);
        (void)its.presence.leave(map_id, who.guid, epoch, why, Clock::now(), changes);
        its.apply(changes, Clock::now());
    }

    // --- The map ---

    void serve_map()
    {
        hear<msg::SocialGameData>(map, &Impl::map, [](Impl& self, msg::SocialGameData const& data) {
            auto& its = self.realm(data.realm);
            its.rules.expansion = data.expansion;
            if (data.channels.empty())
                return self.log.info("realm {}: the channels of the game are not there, for the map has not the data of the client", data.realm);
            auto known = GameData::from(data);
            if (!known)
                return self.log.warning("realm {}: the channels of the game are not taken: {}", data.realm, known.error());
            self.log.info("realm {}: {} channels of the game ({})", data.realm, data.channels.size(), data.source);
            its.channels.set_data(std::move(*known));
        });
        map->on<msg::SocialHello>([weak = weak_from_this(), raw = std::weak_ptr{map}](msg::SocialHello const& hello, link::Responder<msg::SocialHello> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped || self->map != raw.lock())
                return answer.fail(link::Errc::unavailable, "the social service stops");
            auto const now = Clock::now();
            Presence::Changes changes;
            auto& its = self->realm(hello.realm);
            auto const taken = its.presence.resync(map_id, hello.players, now, changes);
            its.apply(changes, now);
            (void)answer.reply({static_cast<std::uint32_t>(taken)});
            for (auto const& one : hello.players)
            {
                its.guilds.tell_map(std::array{Guid{one.character}});
                its.groups.tell_map(std::array{Guid{one.character}});
            }
            self->load();
            self->pump();
        });
        hear<msg::PlayerEntered>(map, &Impl::map, [](Impl& self, msg::PlayerEntered const& entered) {
            auto const now = Clock::now();
            Presence::Changes changes;
            auto& its = self.realm(entered.realm);
            (void)its.presence.enter(map_id, entered.player, now, changes, entered.reason == msg::EnterReason::login);
            its.apply(changes, now);
            self.load();
        });
        hear<msg::PlayerLeft>(map, &Impl::map, [](Impl& self, msg::PlayerLeft const& left) {
            auto const now = Clock::now();
            Presence::Changes changes;
            auto& its = self.realm(left.realm);
            (void)its.presence.leave(map_id, left.character, left.epoch, left.reason, now, changes);
            its.apply(changes, now);
        });
        hear<msg::PlayerFacts>(map, &Impl::map,
            [](Impl& self, msg::PlayerFacts const& facts) { self.realm(facts.realm).facts(map_id, facts.character, facts.epoch, facts.facts); });
        hear<msg::GroupMemberStats>(map, &Impl::map, [](Impl& self, msg::GroupMemberStats const& stats) {
            for (auto& [id, one] : self.realms)
                if (id == stats.realm)
                    one->groups.stats(map_id, stats);
        });
        hear<msg::Announce>(map, &Impl::map, [](Impl& self, msg::Announce const& announce) { self.realm(announce.realm).people.announce(announce); });
    }

    // --- The store ---

    cm::expected<void, std::string> open_store()
    {
        auto tls = link::make_tls_context(options.store.key);
        if (!tls)
            return cm::unexpected("TLS: " + tls.error().message);
        link::Reconnector::Options wanted;
        wanted.client.host = options.store.host;
        wanted.client.port = options.store.port;
        wanted.client.server_key = options.store.centre_key;
        wanted.client.name = "social";
        wanted.client.software = options.software;
        wanted.client.server_role = link::PeerRole::store;
        wanted.client.role = link::PeerRole::social;
        wanted.client.transport = options.transport;
        store = link::Reconnector::create(io.get_executor(), std::move(*tls), std::move(wanted));
        auto const weak = weak_from_this();
        store->on_connected([weak](ConnectionPtr const& connection) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->last_error.clear();
            self->log.info("connected to the store ({})", connection->local() ? "same machine" : "network");
            connection->on<msg::ContactGone>([weak](msg::ContactGone const& gone) {
                auto const there = weak.lock();
                if (!there || there->stopped)
                    return;
                if (auto const at = there->realms.find(gone.realm); at != there->realms.end())
                    at->second->people.gone(gone);
                there->pump();
            });
            connection->on<msg::TicketAlert>([weak](msg::TicketAlert const& alert) {
                if (auto const there = weak.lock(); there && !there->stopped)
                    if (auto const at = there->realms.find(alert.realm); at != there->realms.end())
                    {
                        at->second->people.ticket(alert);
                        there->pump();
                    }
            });
            self->hear_changes<msg::GroupChanged>(connection);
            self->hear_changes<msg::GuildChanged>(connection);
            for (auto& [id, one] : self->realms)
            {
                one->people.contacts().connected(); // all of them again
                one->mirrors.connected(one->presence.guids());
            }
            // Asked once the link is ours: connection() is not, yet.
            asio::post(self->io, [weak] {
                if (auto const later = weak.lock(); later && !later->stopped)
                    later->load();
            });
        });
        store->on_disconnected([weak](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->log.warning("the store is gone: {}. The friends, the groups and the guilds stay as they are", error.message);
            for (auto& [id, one] : self->realms)
            {
                one->people.contacts().disconnected();
                one->mirrors.disconnected();
            }
        });
        store->on_failed([weak](link::Error const& error, std::chrono::milliseconds) {
            auto const self = weak.lock();
            if (self && !self->stopped && std::exchange(self->last_error, error.message) != error.message)
                self->log.print(cm::log::Level::detail, "the store cannot be reached yet: {}", error.message);
        });
        store->start();
        return {};
    }

    template <class Change>
    void hear_changes(ConnectionPtr const& connection)
    {
        connection->on<Change>([weak = weak_from_this()](Change const& change) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            if (auto const at = self->realms.find(change.realm); at != self->realms.end())
            {
                std::vector<Guid> ready;
                at->second->mirrors.apply(change, ready);
                at->second->mirrors_came(ready, Clock::now());
                self->load();
            }
            self->pump();
        });
    }

    // The lists of those who came, their groups and their guilds.
    void load()
    {
        auto const to = store ? store->connection() : nullptr;
        if (!to)
            return;
        for (auto& [id, one] : realms)
            while (auto asked = one->mirrors.next_load(Clock::now()))
                to->request(*asked, [weak = weak_from_this(), id, asked](cm::expected<msg::MirrorLoaded, link::Error> const& answer) {
                    auto const self = weak.lock();
                    if (!self || self->stopped)
                        return;
                    auto& its = self->realm(id);
                    if (!answer)
                    {
                        self->log.print(cm::log::Level::detail, "the store did not give the groups and the guilds: {}", answer.error().message);
                        return its.mirrors.failed(*asked, Clock::now());
                    }
                    std::vector<Guid> ready;
                    its.mirrors.loaded(*asked, *answer, ready);
                    its.mirrors_came(ready, Clock::now());
                    self->load();
                    self->pump();
                });
        for (auto& [id, one] : realms)
            while (auto asked = one->people.contacts().next_load(Clock::now()))
                to->request(*asked, [weak = weak_from_this(), id, asked](cm::expected<msg::ContactsLoaded, link::Error> const& answer) {
                    auto const self = weak.lock();
                    if (!self || self->stopped)
                        return;
                    auto& its = self->realm(id);
                    if (!answer)
                    {
                        self->log.print(cm::log::Level::detail, "the store did not give {} lists of friends: {}", asked->characters.size(), answer.error().message);
                        return its.people.contacts().failed(*asked, Clock::now());
                    }
                    std::vector<Guid> ready;
                    its.people.contacts().loaded(*asked, *answer, ready);
                    if (!ready.empty())
                        its.lists_came(ready, Clock::now());
                    self->load();
                    self->pump();
                });
    }

    bool write(msg::ContactWrite const& wanted, std::function<void(std::optional<msg::ContactWritten>)> done)
    {
        auto const to = store ? store->connection() : nullptr;
        if (!to)
            return false;
        to->request(wanted, [weak = weak_from_this(), done = std::move(done)](cm::expected<msg::ContactWritten, link::Error> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            if (!answer)
                self->log.warning("the store did not write a friend: {}", answer.error().message);
            done(answer ? std::optional{*answer} : std::nullopt);
            self->pump();
        });
        return true;
    }

    // Of a group or a guild.
    template <class Edit>
    bool ask_store(Edit const& wanted, std::string_view what, std::function<void(std::optional<typename Edit::Reply>)> done)
    {
        auto const to = store ? store->connection() : nullptr;
        if (!to)
            return false;
        to->request(wanted, [weak = weak_from_this(), what, done = std::move(done)](cm::expected<typename Edit::Reply, link::Error> const& answer) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            if (!answer)
                self->log.warning("the store did not answer about {}: {}", what, answer.error().message);
            done(answer ? std::optional{*answer} : std::nullopt);
            self->pump();
        });
        return true;
    }

    void stop()
    {
        if (std::exchange(stopped, true))
            return;
        tick_timer.cancel();
        pump_timer.cancel();
        if (listener)
            listener->stop();
        for (auto const& one : {relay, map})
            if (one)
                one->goodbye(link::GoodbyeReason::shutdown, "the social service stops");
        if (store)
            store->stop(link::GoodbyeReason::shutdown, "the social service stops", 2s);
    }

    [[nodiscard]] json::object status() const
    {
        json::array its_realms;
        std::int64_t players = 0;
        for (auto const& [id, one] : realms)
        {
            auto const here = number(one->presence.size());
            players += here;
            its_realms.push_back(json::object{{"realm", number(id)}, {"players", here}, {"channels", number(one->channels.channel_count())},
                {"whispers", number(one->chat.counters().whispers)}, {"channel_messages", number(one->channels.counters().messages)},
                {"groups", number(one->mirrors.groups())}, {"guilds", number(one->mirrors.guilds())}, {"dungeon_queue", number(one->finder.waiting())}, {"game_channels", one->channels.data() != nullptr}});
        }
        std::int64_t waiting = 0;
        std::int64_t dropped = 0;
        for (auto const& [id, its] : distributor.counters())
        {
            waiting += number(its.waiting_bytes);
            for (auto const one : its.dropped)
                dropped += number(one);
        }
        auto const word = [](bool there) { return there ? "connected" : "not connected"; };
        return {{"relay", word(relay != nullptr)}, {"map", word(map != nullptr)}, {"store", word(store && store->connection())}, {"players", players},
            {"waiting_bytes", waiting}, {"dropped", dropped}, {"realms", std::move(its_realms)}};
    }
};

Social::Social(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Social::~Social() // NOLINT(bugprone-exception-escape): a link that cannot be closed is the end
{
    m_impl->stop();
}

cm::expected<std::unique_ptr<Social>, std::string> Social::open(asio::io_context& io, cm::log::Log& log, SocialOptions options)
{
    auto impl = std::make_shared<Impl>(io, log, std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<Social>{new Social(std::move(impl))};
}

json::object Social::status() const
{
    return m_impl->status();
}

void Social::set_dungeons(std::shared_ptr<gamedata::Dungeons const> dungeons)
{
    m_impl->dungeons = std::move(dungeons);
    for (auto& [id, one] : m_impl->realms)
        one->finder.set_dungeons(m_impl->dungeons);
    m_impl->pump();
}

void Social::stop()
{
    m_impl->stop();
}

} // namespace cm::social
