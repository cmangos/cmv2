// SPDX-License-Identifier: MIT
#include "map/Map.h"

#include "map/Players.h"
#include "rules/Wire.h"

#include <cm/link/PeerAuthority.h>
#include <cm/link/Text.h>
#include <cm/link/Tls.h>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <format>
#include <span>
#include <utility>

namespace cm::map
{

namespace asio = boost::asio;
namespace json = boost::json;
namespace msg = link::msg;
using msg::WorldEnterResult;
using msg::WorldLeftReason;
using namespace std::chrono_literals;

namespace
{

using RealmId = std::uint8_t;
constexpr auto stats_every = 5s; // told of the players, to those of their groups who do not see them
constexpr std::uint64_t items_low = 500; // numbers of items to come: more are asked below that
constexpr std::uint32_t items_asked = 1000;
constexpr std::uint64_t corpses_low = 100; // numbers of corpses to come: more are asked below that
constexpr std::uint32_t corpses_asked = 500;
constexpr auto release_step = 10ms; // between two wakes for the movements that are held
constexpr std::uint64_t relay_id = 1; // there is one: the social service names it so too

std::string numbers(std::span<const std::uint32_t> all)
{
    std::string out;
    for (auto const one : all)
        out += (out.empty() ? "" : " ") + std::to_string(one);
    return out;
}

msg::LeaveReason told_as(WorldLeftReason why)
{
    return why == WorldLeftReason::logout ? msg::LeaveReason::logout : msg::LeaveReason::linkdead;
}

struct Realm
{
    msg::WorldRealm about;
    std::unique_ptr<World> world;
    std::shared_ptr<Keeper> keeper;
    std::map<Guid, std::uint64_t> sessions; // of those in the world, or on their way out
    std::map<Guid, std::uint64_t> here;     // epochs, of those the social service is told of
    std::map<Guid, msg::MemberStats> afar;  // how it was told that they are
};

struct Session
{
    RealmId realm = 0;
    Guid guid = 0;
    std::uint64_t epoch = 0;
    bool in_world = false; // else it is being loaded
    msg::AccountFact account;
    Clock::time_point account_at;
    std::string account_name;
};

} // namespace

struct Map::Impl : std::enable_shared_from_this<Impl>
{
    Impl(asio::io_context& given_io, cm::log::Log& given_log, std::shared_ptr<Tables const> given_tables, MapOptions given)
        : io(given_io), log(given_log), tables(std::move(given_tables)), options(std::move(given)), turn_timer(io), release_timer(io), stop_timer(io)
    {
    }

    asio::io_context& io;
    cm::log::Log& log;
    std::shared_ptr<Tables const> tables;
    MapOptions options;
    std::shared_ptr<link::Reconnector> login;
    std::shared_ptr<link::Reconnector> social;
    std::shared_ptr<link::Listener> listener;
    std::shared_ptr<link::Connection> relay; // the last one that came
    std::map<RealmId, Realm> realms;
    std::map<RealmId, std::vector<rules::Change>> changes; // of the rules of the game, of each realm: told by the login service, kept when it is gone
    [[nodiscard]] std::shared_ptr<rules::Game const> game_of(RealmId realm, link::Expansion version) const
    {
        auto const its = changes.find(realm);
        return std::make_shared<rules::Game const>(
            rules::game_of(rules::the_originals(), its != changes.end() ? its->second : std::vector<rules::Change>{}, rules::every_realm, version));
    }
    std::map<std::uint64_t, Session> sessions; // of the relay
    std::optional<msg::WorldsHosted> told;
    std::string last_error;
    asio::steady_timer turn_timer;
    asio::steady_timer release_timer; // of the movements that are held (World::release): one for all
    std::optional<Clock::time_point> release_at; // it is set
    Clock::time_point released{};                // the last time it went off
    asio::steady_timer stop_timer;
    std::function<void()> stopped; // set: it stops
    Clock::time_point stop_until;
    std::uint64_t entered = 0;
    Clock::time_point next_stats{};
    bool ended = false;

    cm::expected<void, std::string> open()
    {
        boost::system::error_code not_an_address;
        auto const address = asio::ip::make_address(options.listen, not_an_address);
        if (not_an_address)
            return cm::unexpected(options.listen + " is not an address");
        auto tls = link::make_tls_context(options.key);
        auto server_tls = link::make_tls_context(options.server_key);
        if (!tls || !server_tls)
            return cm::unexpected("TLS: " + (tls ? server_tls : tls).error().message);
        auto authority = std::make_shared<link::PeerAuthority>();
        authority->pin_centre(options.relay, link::PeerRole::relay, relay_id, "relay");
        link::ServerOptions server;
        server.name = "map";
        server.role = link::PeerRole::map;
        server.software = options.store.software;
        server.transport = options.store.transport;
        std::weak_ptr<Impl> const weak = weak_from_this();
        auto listening = link::Listener::listen(io.get_executor(), *server_tls, {address, 0}, std::move(authority), std::move(server),
            [weak](std::shared_ptr<link::Connection> connection) {
                if (auto const self = weak.lock(); self && !self->stopped)
                    self->accept(std::move(connection));
                else
                    connection->close();
            });
        if (!listening)
            return cm::unexpected("no port for the relay: " + listening.error().message);
        listener = std::move(*listening);

        login = link::Reconnector::create(io.get_executor(), *tls, to(options.login, link::PeerRole::login));
        if (options.social.port != 0)
            open_social(*tls);
        login->on_connected([weak](std::shared_ptr<link::Connection> const& connection) {
            auto const self = weak.lock();
            if (!self || self->ended)
                return;
            self->last_error.clear();
            self->log.info("connected to the login service ({})", connection->local() ? "same machine" : "network");
            connection->on<msg::WorldRealms>([weak](msg::WorldRealms const& now) {
                if (auto const there = weak.lock(); there && !there->stopped)
                    there->take_realms(now);
            });
            connection->on<msg::RealmRules>([weak](msg::RealmRules const& now) {
                if (auto const there = weak.lock(); there && !there->stopped)
                    there->take_rules(now);
            });
            self->told.reset();
            self->tell_worlds();
        });
        login->on_disconnected([weak](link::Error const& error) {
            if (auto const self = weak.lock(); self && !self->ended)
                self->log.warning("the login service is gone: {}. Those who play go on, nobody comes in", error.message);
        });
        login->on_failed([weak](link::Error const& error, std::chrono::milliseconds) {
            auto const self = weak.lock();
            if (self && !self->ended && std::exchange(self->last_error, error.message) != error.message)
                self->log.print(cm::log::Level::detail, "the login service cannot be reached yet: {}", error.message);
        });
        login->start();
        turn();
        return {};
    }

    [[nodiscard]] link::Reconnector::Options to(MapOptions::Service const& where, link::PeerRole role) const
    {
        link::Reconnector::Options wanted;
        wanted.client.host = where.host;
        wanted.client.port = where.port;
        wanted.client.server_key = options.store.centre_key;
        wanted.client.name = "map";
        wanted.client.software = options.store.software;
        wanted.client.server_role = role;
        wanted.client.role = link::PeerRole::map;
        wanted.client.transport = options.store.transport;
        return wanted;
    }

    // --- The social service: who is where, realm by realm ---

    void open_social(link::TlsContext const& tls)
    {
        std::weak_ptr<Impl> const weak = weak_from_this();
        social = link::Reconnector::create(io.get_executor(), tls, to(options.social, link::PeerRole::social));
        social->on_connected([weak](std::shared_ptr<link::Connection> const& connection) {
            auto const self = weak.lock();
            if (!self || self->ended)
                return;
            self->log.info("connected to the social service ({})", connection->local() ? "same machine" : "network");
            connection->on<msg::PlayerGuild>([weak](msg::PlayerGuild const& its) {
                auto const there = weak.lock();
                if (!there || there->ended)
                    return;
                if (auto const at = there->realms.find(its.realm); at != there->realms.end())
                    at->second.world->set_guild(its.character, its.guild, its.rank);
            });
            connection->on<msg::PlayerGroup>([weak](msg::PlayerGroup const& its) {
                auto const there = weak.lock();
                if (!there || there->ended)
                    return;
                if (auto const at = there->realms.find(its.realm); at != there->realms.end())
                    at->second.world->set_group(its.character, its.group, its.subgroup, its.leads);
            });
            for (auto& [id, realm] : self->realms)
                self->tell_realm(connection, id, realm);
        });
        social->on_disconnected([weak](link::Error const& error) {
            if (auto const self = weak.lock(); self && !self->ended)
                self->log.warning("the social service is gone: {}. Those who play go on", error.message);
        });
        social->start();
    }

    void tell_realm(std::shared_ptr<link::Connection> const& to_whom, RealmId id, Realm& realm)
    {
        tell_channels(to_whom, id, realm);
        realm.afar.clear();
        msg::SocialHello hello{.realm = id, .players = {}};
        for (auto const& [guid, epoch] : realm.here)
            if (auto one = presence(realm, guid, epoch))
                hello.players.push_back(std::move(*one));
        to_whom->request(hello, [weak = weak_from_this(), from = std::weak_ptr{to_whom}](cm::expected<msg::SocialWelcome, link::Error> const& welcome) {
            auto const self = weak.lock();
            auto const connection = from.lock();
            if (!self || self->ended || welcome || !connection)
                return;
            self->log.warning("the social service did not take the players: {}", welcome.error().message);
            connection->close(); // and again
        });
    }

    void tell_channels(std::shared_ptr<link::Connection> const& to_whom, RealmId id, Realm const& realm) const
    {
        auto const& channels = tables->channels(realm.about.expansion);
        auto data = channels ? channels->message() : msg::SocialGameData{};
        data.realm = id;
        data.expansion = realm.about.expansion;
        (void)to_whom->notify(data);
    }

    [[nodiscard]] static std::optional<msg::PlayerPresence> presence(Realm const& realm, Guid guid, std::uint64_t epoch)
    {
        auto facts = realm.world->facts(guid);
        auto const session = realm.sessions.find(guid);
        if (!facts || session == realm.sessions.end())
            return std::nullopt;
        return msg::PlayerPresence{.character = guid, .account = realm.world->account(guid), .route = {.relay = relay_id, .session = session->second},
            .epoch = epoch, .facts = std::move(*facts)};
    }

    // Lost, it would be wrong until the next connection: the link starts again.
    template <class T>
    void tell_social(T const& message) const
    {
        if (auto const to_whom = social ? social->connection() : nullptr; to_whom && !to_whom->notify(message))
            to_whom->close();
    }

    void came_in(RealmId id, Realm& realm, Guid guid, std::uint64_t epoch)
    {
        realm.here[guid] = epoch;
        if (auto one = presence(realm, guid, epoch))
            tell_social(msg::PlayerEntered{.realm = id, .player = std::move(*one), .reason = msg::EnterReason::login});
    }

    void went_out(RealmId id, Realm& realm, Guid guid, WorldLeftReason why)
    {
        auto const at = realm.here.find(guid);
        if (at == realm.here.end())
            return;
        tell_social(msg::PlayerLeft{.realm = id, .character = guid, .epoch = at->second, .reason = told_as(why)});
        realm.here.erase(at);
        realm.afar.erase(guid);
    }

    // How they are, when it changed. Lost, it is said again with the next change.
    void tell_afar(RealmId id, Realm& realm) const
    {
        auto const to_whom = social ? social->connection() : nullptr;
        if (!to_whom)
            return;
        for (auto const& [guid, epoch] : realm.here)
        {
            auto now = realm.world->afar(guid);
            if (!now)
                continue;
            auto const [last, is_new] = realm.afar.try_emplace(guid);
            if (!is_new && last->second == now->stats)
                continue;
            last->second = now->stats;
            now->seen_by.resize(std::min(now->seen_by.size(), msg::max_group_members));
            (void)to_whom->notify(
                msg::GroupMemberStats{.realm = id, .character = guid, .epoch = epoch, .stats = std::move(now->stats), .served = std::move(now->seen_by)});
        }
    }

    void changed(RealmId id, Guid guid)
    {
        auto const at = realms.find(id);
        if (at == realms.end())
            return;
        auto const here = at->second.here.find(guid);
        if (here == at->second.here.end())
            return;
        if (auto facts = at->second.world->facts(guid))
            tell_social(msg::PlayerFacts{.realm = id, .character = guid, .epoch = here->second, .facts = std::move(*facts)});
    }

    // --- The worlds ---

    // Before its world, or while one plays in it.
    void take_rules(msg::RealmRules const& now)
    {
        changes[now.realm] = rules::from_wire(now);
        auto const at = realms.find(now.realm);
        if (at == realms.end())
            return;
        log.info("{}: {} changes of the original rules of the game", at->second.about.name, now.changes.size());
        at->second.world->set_game(game_of(now.realm, at->second.about.expansion));
    }

    void take_realms(msg::WorldRealms const& now)
    {
        for (auto const& one : now.realms)
        {
            auto const at = realms.find(one.realm);
            if (at != realms.end() && at->second.about.expansion == one.expansion)
            {
                at->second.about = one;
                continue;
            }
            if (at != realms.end())
                close_world(one.realm);
            open_world(one);
        }
        std::vector<RealmId> gone;
        for (auto const& [id, realm] : realms)
            if (std::ranges::find(now.realms, id, &msg::WorldRealm::realm) == now.realms.end())
                gone.push_back(id);
        for (auto const id : gone)
        {
            close_world(id);
            changes.erase(id);
        }
        tell_worlds();
        if (options.on_worlds)
            options.on_worlds();
    }

    void open_world(msg::WorldRealm const& about)
    {
        auto const id = about.realm;
        std::weak_ptr<Impl> const weak = weak_from_this();
        auto keeper = Keeper::open(io, log, about.name, options.store,
            {.state = [weak, id](Guid guid) -> std::optional<Character> {
                 auto const self = weak.lock();
                 auto const at = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{};
                 return self && at != self->realms.end() ? at->second.world->state(guid, Clock::now()) : std::nullopt;
             },
                .wanted =
                    [weak, id](Guid guid, WorldLeftReason why) {
                        if (auto const self = weak.lock())
                            self->out(id, guid, why);
                    },
                .left =
                    [weak, id](Guid guid, WorldLeftReason why) {
                        if (auto const self = weak.lock())
                            self->has_left(id, guid, why);
                    },
                .on_ready =
                    [weak] {
                        if (auto const self = weak.lock())
                            self->tell_worlds();
                    },
                .named =
                    [weak, id](msg::CharacterName const& who) {
                        auto const self = weak.lock();
                        if (auto const at = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{}; self && at != self->realms.end())
                            at->second.world->named({.guid = who.character, .name = who.name, .race = who.race, .gender = who.gender,
                                .class_id = who.class_id, .declined_names = who.declined_names});
                    },
                .reserved =
                    [weak, id](msg::ReserveKind kind, std::uint64_t first, std::uint64_t last) {
                        auto const self = weak.lock();
                        auto const at = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{};
                        if (!self || at == self->realms.end())
                            return;
                        if (kind == msg::ReserveKind::corpse)
                            at->second.world->give_corpse_numbers(first, last);
                        else
                            at->second.world->give_item_ids(first, last);
                    },
                .notice =
                    [weak, id](Guid guid, msg::Notice const& notice) {
                        auto const self = weak.lock();
                        if (auto const at = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{}; self && at != self->realms.end())
                            at->second.world->noticed(guid, notice);
                    }});
        if (!keeper)
            return log.error("no world for {}: {}", about.name, keeper.error());
        auto& realm = realms[id];
        realm.about = about;
        realm.keeper = std::move(*keeper);
        realm.world = std::make_unique<World>(about.expansion, tables, log,
            World::Handlers{.send = [this](std::span<const std::uint64_t> to, client::Opcode opcode, Bytes const& body) { send(to, opcode, body); },
                .logged_out = [this, id](Guid guid) { out(id, guid, WorldLeftReason::logout); },
                .flooded =
                    [this, id](Guid guid, std::string_view why) {
                        log.warning("character {} is put out: {}", guid, why);
                        asio::post(io, [weak = weak_from_this(), id, guid] { // not from within its packet
                            if (auto const self = weak.lock())
                                self->out(id, guid, WorldLeftReason::returned);
                        });
                    },
                .changed = [this, id](Guid guid) { changed(id, guid); },
                .moved = [keeper = realm.keeper.get()](Guid guid) { keeper->soon(guid); }, // nothing waits for it
                .lost =
                    [this, id](Guid guid) {
                        log.warning("character {} is put out: its client did not come to its new map", guid);
                        cut(id, guid);
                    },
                .together =
                    [this, id, keeper = realm.keeper.get()](Guid a, Guid b, std::function<bool()> const& change) {
                        return keeper->together(a, b, change, [weak = weak_from_this(), id, a, b] {
                            auto const self = weak.lock();
                            if (auto const its = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{}; self && its != self->realms.end())
                                its->second.world->kept(a, b);
                        });
                    },
                .post =
                    [this, id, keeper = realm.keeper.get()](Guid guid, PostAction const& action) {
                        return keeper->act(guid, action, [weak = weak_from_this(), id, guid](msg::EconomyReply const* reply) {
                            auto const self = weak.lock();
                            auto const its = self ? self->realms.find(id) : std::map<RealmId, Realm>::iterator{};
                            return !self || its == self->realms.end() || its->second.world->posted(guid, reply, Clock::now());
                        });
                    },
                .look =
                    [this, id, keeper = realm.keeper.get()](Guid guid, std::uint64_t number, PostQuestion const& question) {
                        keeper->look(guid, question, [weak = weak_from_this(), id, guid, number](PostAnswer const& answer) {
                            auto const self = weak.lock();
                            if (!self)
                                return;
                            asio::post(self->io, [weak, id, guid, number, answer] { // never from within what the world asks
                                auto const there = weak.lock();
                                if (auto const its = there ? there->realms.find(id) : std::map<RealmId, Realm>::iterator{}; there && its != there->realms.end())
                                    its->second.world->answered(guid, number, answer, Clock::now());
                            });
                        });
                    },
                .who_is = [keeper = realm.keeper.get()](Guid guid) { keeper->who_is(guid); }},
            options.rules);
        realm.world->set_game(game_of(id, about.expansion));
        log.info("a world for {} ({})", about.name, link::to_string(about.expansion));
        if (auto const to_whom = social ? social->connection() : nullptr)
            tell_realm(to_whom, id, realm);
        if (auto const& lacks = tables->why_not(about.expansion); !lacks.empty())
            log.warning("{}: no animation for the emotes, and what is ours alone is known of the races: {}", about.name, lacks);
        if (!tables->item_cards(about.expansion))
            log.info("{}: nothing is known of the items, nobody can move his nor is given what he begins with: {}", about.name, tables->items_why_not(about.expansion));
        if (auto const* const procs = tables->procs(about.expansion); procs != nullptr)
        {
            log.info("{}: {}", about.name, procs->told());
            log.debug("{}: the auras that wait for a script: {}", about.name, numbers(procs->scripts()));
        }
        if (auto const* const terrain = tables->terrain(about.expansion); terrain == nullptr)
            log.info("{}: neither the ground nor the walls are known: the spells go through them, and the weather is that of whole zones", about.name);
        else
            for (auto const& lacks : terrain->said())
                log.info("{}: {}", about.name, lacks);
        if (tables->objects(about.expansion) == nullptr)
            log.info("{}: a closed door would hide nobody: {}", about.name, tables->objects_why_not(about.expansion));
    }

    // Its realm is gone, and its characters with it.
    void close_world(RealmId id)
    {
        auto const at = realms.find(id);
        log.info("the world of {} is closed", at->second.about.name);
        auto const its = at->second.sessions;
        at->second.keeper->stop();
        for (auto const& [guid, session] : its)
            has_left(id, guid, WorldLeftReason::lost);
        std::erase_if(sessions, [id](auto const& one) { return one.second.realm == id; });
        realms.erase(at);
    }

    void tell_worlds()
    {
        auto const to = login ? login->connection() : nullptr;
        if (!to)
            return;
        msg::WorldsHosted now;
        now.port = listener->local_endpoint().port();
        for (auto const& [id, realm] : realms)
            now.worlds.push_back({.realm = id, .key = realm.keeper->key().digest(), .ready = realm.keeper->ready() && !stopped,
                .players = static_cast<std::uint32_t>(realm.world->size())});
        if (told == now)
            return;
        if (to->notify(now))
            told = std::move(now);
        else
            to->close();
    }

    void turn()
    {
        auto const now = Clock::now();
        for (auto& [id, realm] : realms)
        {
            realm.world->turn(now);
            if (realm.world->item_ids_left() < items_low)
                realm.keeper->reserve(msg::ReserveKind::item, items_asked);
            if (realm.world->corpse_numbers_left() < corpses_low)
                realm.keeper->reserve(msg::ReserveKind::corpse, corpses_asked);
            realm.keeper->turn(now);
            if (now >= next_stats)
                tell_afar(id, realm);
        }
        if (now >= next_stats)
            next_stats = now + stats_every;
        tell_worlds();
        arm_release();
        turn_timer.expires_after(options.turn);
        turn_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            if (auto const self = weak.lock(); self && !error && !self->ended)
                self->turn();
        });
    }

    // Those that are due together go together: it goes off every 10 ms at the most, whatever how many there are.
    void arm_release()
    {
        std::optional<Clock::time_point> next;
        for (auto const& [id, realm] : realms)
            if (auto const due = realm.world->next_release(); due && (!next || *due < *next))
                next = due;
        if (!next)
            return;
        auto const at = std::max(*next, released + release_step);
        if (release_at && *release_at <= at)
            return;
        release_at = at;
        release_timer.expires_at(at);
        release_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
            auto const self = weak.lock();
            if (!self || error || self->ended)
                return;
            self->release_at.reset();
            self->released = Clock::now();
            for (auto& [id, realm] : self->realms)
                realm.world->release(self->released);
            self->arm_release();
        });
    }

    // --- The relay ---

    void accept(std::shared_ptr<link::Connection> connection)
    {
        if (relay)
        {
            relay->close(); // it came again before the end of its old link was seen
            relay_is_gone();
        }
        relay = std::move(connection);
        log.info("the relay is connected ({})", relay->local() ? "same machine" : "network");
        std::weak_ptr<Impl> const weak = weak_from_this();
        std::weak_ptr<link::Connection> const which = relay;
        relay->on<msg::WorldEnter>([weak, which](msg::WorldEnter const& wanted, link::Responder<msg::WorldEnter> const& answer) {
            if (auto const self = weak.lock(); self && self->relay == which.lock())
                self->enter(wanted, answer);
        });
        relay->on<msg::WorldLeave>([weak, which](msg::WorldLeave const& gone) {
            if (auto const self = weak.lock(); self && self->relay == which.lock())
                self->client_is_gone(gone.session);
        });
        relay->on<msg::WorldAccount>([weak, which](msg::WorldAccount const& changed) {
            auto const self = weak.lock();
            if (!self || self->relay != which.lock())
                return;
            auto const at = self->sessions.find(changed.session);
            if (at == self->sessions.end())
                return;
            auto& session = at->second;
            session.account = changed.account;
            session.account_at = Clock::now();
            if (auto const realm = self->realms.find(session.realm); session.in_world && realm != self->realms.end())
                realm->second.world->set_account(session.guid, session.account, session.account_at);
        });
        relay->on<msg::WorldRenamed>([weak, which](msg::WorldRenamed const& who) {
            auto const self = weak.lock();
            if (!self || self->relay != which.lock())
                return;
            if (auto const realm = self->realms.find(who.realm); realm != self->realms.end())
                realm->second.world->renamed(who.character);
        });
        relay->on<msg::ClientPacket>([weak, which](msg::ClientPacket const& packet) {
            if (auto const self = weak.lock(); self && self->relay == which.lock())
                self->packet(packet);
        });
        relay->on_close([weak, which](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->relay != which.lock())
                return;
            self->relay.reset();
            if (!self->ended)
                self->log.warning("the relay is gone: {}. Its {} players are written and leave", error.message, self->sessions.size());
            self->relay_is_gone();
        });
    }

    void relay_is_gone()
    {
        auto const all = std::exchange(sessions, {});
        for (auto const& [id, session] : all)
            if (session.in_world)
                out(session.realm, session.guid, WorldLeftReason::returned);
    }

    void send(std::span<const std::uint64_t> to, client::Opcode opcode, Bytes const& body)
    {
        auto const number = client::wire(opcode);
        if (!relay || !number)
            return;
        if (auto const sent = relay->notify(msg::ServerPacket{.sessions = {to.begin(), to.end()}, .number = *number, .body = body}); !sent)
        {
            // Lost, its clients would not see what is there: the link starts again.
            log.warning("the relay does not take the packets of the game any more: {}", sent.error().message);
            relay->close();
        }
    }

    // --- A player ---

    void enter(msg::WorldEnter const& wanted, link::Responder<msg::WorldEnter> const& answer)
    {
        auto const say = [answer](WorldEnterResult result) { (void)answer.reply({result}); };
        auto const at = realms.find(wanted.realm);
        if (stopped || at == realms.end())
            return say(WorldEnterResult::unavailable);
        client_is_gone(wanted.session); // asked again: its client dropped what it was sent the first time, it comes in anew
        sessions[wanted.session] = {.realm = wanted.realm, .guid = wanted.character, .epoch = wanted.epoch, .in_world = false, .account = wanted.account, .account_at = Clock::now(),
            .account_name = wanted.account_name};
        at->second.keeper->load(wanted.character, wanted.epoch, [weak = weak_from_this(), wanted, say](cm::expected<Character, WorldEnterResult> loaded) {
            auto const self = weak.lock();
            if (!self)
                return;
            auto const session = self->sessions.find(wanted.session);
            bool const waits = session != self->sessions.end() && session->second.epoch == wanted.epoch;
            auto const its = self->realms.find(wanted.realm);
            if (!loaded || its == self->realms.end())
            {
                if (waits)
                    self->sessions.erase(session);
                return say(loaded ? WorldEnterResult::unavailable : loaded.error());
            }
            auto& realm = its->second;
            if (!waits || self->stopped) // its client went away: it was here all the same
            {
                realm.keeper->leave(wanted.character, WorldLeftReason::returned);
                return say(WorldEnterResult::unavailable);
            }
            self->log.info("{} comes into the world of {}", loaded->identity.name, realm.about.name);
            say(WorldEnterResult::ok); // the relay hears it before the first packet
            session->second.in_world = true;
            realm.sessions[wanted.character] = wanted.session;
            ++self->entered;
            auto const race = loaded->identity.race;
            if (realm.world->enter(wanted.session, std::move(*loaded), wanted.account, Clock::now()))
            {
                // As it is now: it may have changed while its character was read.
                realm.world->set_account(wanted.character, session->second.account, session->second.account_at);
                self->came_in(wanted.realm, realm, wanted.character, wanted.epoch);
            }
            else
            {
                self->log.error("character {} cannot come in: its race, {}, is not known", wanted.character, race);
                self->out(wanted.realm, wanted.character, WorldLeftReason::returned);
            }
        });
    }

    void client_is_gone(std::uint64_t id)
    {
        auto const at = sessions.find(id);
        if (at == sessions.end())
            return;
        auto const session = at->second;
        sessions.erase(at);
        if (session.in_world)
            out(session.realm, session.guid, WorldLeftReason::returned);
    }

    void packet(msg::ClientPacket const& packet)
    {
        auto const at = sessions.find(packet.session);
        if (at == sessions.end() || !at->second.in_world)
            return;
        if (auto const realm = realms.find(at->second.realm); realm != realms.end())
        {
            realm->second.world->packet(at->second.guid, packet.number, packet.body, Clock::now());
            arm_release();
        }
    }

    // Written for the last time, then nowhere in the world. Its client hears of it once that is on the disk.
    void out(RealmId id, Guid guid, WorldLeftReason why)
    {
        auto const at = realms.find(id);
        if (at == realms.end())
            return;
        at->second.keeper->leave(guid, why);
        at->second.world->remove(guid);
        went_out(id, at->second, guid, why);
    }

    // Its client at once: its character is written and given back after, as that of a client that is gone.
    void cut(RealmId id, Guid guid)
    {
        auto& realm = realms.at(id);
        if (auto const its = realm.sessions.find(guid); its != realm.sessions.end())
        {
            auto const session = its->second;
            sessions.erase(session);
            if (relay && !relay->notify(msg::WorldLeft{.session = session, .reason = WorldLeftReason::kicked}))
                relay->close();
        }
        out(id, guid, WorldLeftReason::kicked);
    }

    void has_left(RealmId id, Guid guid, WorldLeftReason why)
    {
        auto const at = realms.find(id);
        if (at == realms.end())
            return;
        auto& realm = at->second;
        realm.world->remove(guid);
        went_out(id, realm, guid, why);
        auto const its = realm.sessions.find(guid);
        if (its == realm.sessions.end())
            return;
        auto const session = its->second;
        realm.sessions.erase(its);
        log.info("character {} is out of the world of {}: {}", guid, realm.about.name, link::to_string(why));
        auto const its_client = sessions.find(session);
        if (its_client == sessions.end() || !its_client->second.in_world || its_client->second.realm != id || its_client->second.guid != guid)
            return; // gone, or on its way in again meanwhile
        sessions.erase(its_client);
        if (relay && !relay->notify(msg::WorldLeft{.session = session, .reason = why}))
            relay->close();
    }

    // --- The end ---

    void stop(std::chrono::milliseconds within, std::function<void()> done)
    {
        stopped = std::move(done);
        stop_until = Clock::now() + within;
        for (auto& [id, realm] : realms)
        {
            auto const all = realm.sessions;
            for (auto const& [guid, session] : all)
                out(id, guid, WorldLeftReason::stopping);
        }
        tell_worlds();
        wait_for_the_store();
    }

    void wait_for_the_store()
    {
        std::size_t waiting = 0;
        for (auto const& [id, realm] : realms)
            waiting += realm.keeper->waiting();
        if (waiting != 0 && Clock::now() < stop_until)
        {
            stop_timer.expires_after(20ms);
            return stop_timer.async_wait([weak = weak_from_this()](boost::system::error_code const& error) {
                if (auto const self = weak.lock(); self && !error)
                    self->wait_for_the_store();
            });
        }
        if (waiting != 0)
            log.error("{} last writes did not reach the store in time: what they had is lost", waiting);
        end();
        if (auto const done = std::exchange(stopped, [] {}))
            done();
    }

    void end()
    {
        if (std::exchange(ended, true))
            return;
        turn_timer.cancel();
        release_timer.cancel();
        stop_timer.cancel();
        if (listener)
            listener->stop();
        if (relay)
            relay->goodbye(link::GoodbyeReason::shutdown, "the map stops");
        for (auto& [id, realm] : realms)
            realm.keeper->stop();
        for (auto const& one : {login, social})
            if (one)
                one->stop(link::GoodbyeReason::shutdown, "the map stops", 2s);
    }

    // --- Those who look at the players from outside ---

    // The one that was named, or the only one.
    [[nodiscard]] cm::expected<RealmId, admin::ApiError> realm_of(admin::Args const& args) const
    {
        auto const no = [](std::string_view code, std::string text) { return cm::unexpected(admin::make_error(code, std::move(text))); };
        if (auto const given = args.integer("realm"))
        {
            auto const id = static_cast<RealmId>(*given); // checked: 1 to 255
            if (realms.contains(id))
                return id;
            return no(admin::code::not_found, std::format("no world for a realm {} (cm realm list)", *given));
        }
        if (realms.size() == 1)
            return realms.begin()->first;
        return no(admin::code::invalid_argument, realms.empty() ? "no realm yet: cm realm create <name>" : "which realm? --realm <number> (cm realm list)");
    }

    [[nodiscard]] std::string_view account_name(Realm const& realm, Guid guid) const
    {
        auto const its = realm.sessions.find(guid);
        auto const session = its == realm.sessions.end() ? sessions.end() : sessions.find(its->second);
        return session == sessions.end() ? std::string_view{} : std::string_view{session->second.account_name};
    }

    [[nodiscard]] admin::Result players(admin::Args const& args) const
    {
        auto const id = realm_of(args);
        if (!id)
            return cm::unexpected(id.error());
        auto const& realm = realms.at(*id);
        bool const brief = args.boolean("brief").value_or(false);
        auto const limit = static_cast<std::size_t>(args.integer("limit").value_or(max_players_told));
        auto const now = Clock::now();
        auto const unix_now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch());
        json::array rows;
        rows.reserve(std::min(limit, realm.world->size()));
        realm.world->each([&](World::Present const& one) {
            if (rows.size() >= limit)
                return;
            rows.push_back(brief ? to_brief_json(one)
                                 : to_json(one, account_name(realm, one.character.identity.guid),
                                       (unix_now - std::chrono::duration_cast<std::chrono::seconds>(now - one.entered)).count()));
        });
        return json::object{{"players", std::move(rows)}, {"total", static_cast<std::int64_t>(realm.world->size())}};
    }

    [[nodiscard]] admin::Result kick(admin::Args const& args)
    {
        auto const id = realm_of(args);
        if (!id)
            return cm::unexpected(id.error());
        auto& realm = realms.at(*id);
        auto const wanted = args.required_text("character");
        auto const key = link::fold_case(wanted);
        json::object out;
        realm.world->each([&](World::Present const& one) {
            auto const& who = one.character.identity;
            if (std::to_string(who.guid) == wanted || link::fold_case(who.name) == key) // no name holds a digit
                out = {{"id", std::int64_t{who.guid}}, {"name", who.name}, {"account", account_name(realm, who.guid)}, {"kicked", true}};
        });
        if (out.empty())
            return cm::unexpected(admin::make_error(admin::code::not_found, "no such player in the world of this realm (cm player list)"));
        cut(*id, static_cast<Guid>(out.at("id").as_int64()));
        return out;
    }

    [[nodiscard]] json::object status() const
    {
        json::array worlds;
        std::int64_t players = 0;
        for (auto const& [id, realm] : realms)
        {
            auto const inside = static_cast<std::int64_t>(realm.world->size());
            players += inside;
            json::object row{{"realm", std::int64_t{id}}, {"name", realm.about.name}, {"expansion", static_cast<std::int64_t>(realm.about.expansion)},
                {"store", realm.keeper->ready() ? "connected" : "not connected"}, {"players", inside},
                {"writes_waiting", static_cast<std::int64_t>(realm.keeper->waiting())}};
            if (auto const& lacks = tables->why_not(realm.about.expansion); !lacks.empty())
                row["lacks"] = lacks;
            worlds.push_back(std::move(row));
        }
        return {{"login", login->connection() ? "connected" : "not connected"}, {"relay", relay ? "connected" : "not connected"},
            {"social", social && social->connection() ? "connected" : "not connected"},
            {"port", std::int64_t{listener->local_endpoint().port()}}, {"players", players}, {"entered", static_cast<std::int64_t>(entered)},
            {"worlds", std::move(worlds)}};
    }
};

Map::Map(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Map::~Map() // NOLINT(bugprone-exception-escape): a link that cannot be closed is the end
{
    m_impl->end();
}

cm::expected<std::unique_ptr<Map>, std::string> Map::open(
    asio::io_context& io, cm::log::Log& log, std::shared_ptr<Tables const> tables, MapOptions options)
{
    auto impl = std::make_shared<Impl>(io, log, std::move(tables), std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<Map>{new Map(std::move(impl))};
}

void Map::set_tables(std::shared_ptr<Tables const> tables)
{
    m_impl->tables = std::move(tables);
    auto const social = m_impl->social ? m_impl->social->connection() : nullptr;
    for (auto& [id, realm] : m_impl->realms)
    {
        realm.world->set_tables(m_impl->tables);
        if (social)
            m_impl->tell_channels(social, id, realm);
    }
}

json::object Map::status() const
{
    return m_impl->status();
}

admin::Result Map::players(admin::Args const& args) const
{
    return m_impl->players(args);
}

admin::Result Map::kick(admin::Args const& args)
{
    return m_impl->kick(args);
}

void Map::stop(std::chrono::milliseconds within, std::function<void()> done)
{
    m_impl->stop(within, std::move(done));
}

} // namespace cm::map
