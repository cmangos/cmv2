// SPDX-License-Identifier: MIT
#include "relay/Relay.h"

#include "rules/Wire.h"

#include "relay/ClientData.h"
#include "relay/Motd.h"
#include "relay/Tickets.h"
#include "relay/Translate.h"

#include "game/client/Handlers.h"
#include "game/client/Version.h"
#include "game/client/crypt/HeaderCrypt.h"
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Addons.h"
#include "game/client/packets/Auth.h"
#include "game/client/packets/Compress.h"
#include "game/client/packets/Frame.h"
#include "game/client/packets/Guild.h"
#include "game/client/packets/Ping.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "login/protocol/Builds.h"
#include "login/protocol/SessionProof.h"
#include "login/server/Admission.h"

#include <cm/bytes/Writer.h>
#include <cm/crypto/Random.h>
#include <cm/link/Idempotent.h>
#include <cm/link/Reconnector.h>
#include <cm/link/Text.h>
#include <cm/link/Tls.h>
#include <cm/link/msg/Placement.h>
#include <cm/link/msg/Session.h>
#include <cm/link/msg/StoreScreen.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/link/msg/World.h>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ip/v6_only.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace cm::relay
{

namespace asio = boost::asio;
namespace json = boost::json;
namespace msg = link::msg;
using asio::ip::tcp;
using boost::system::error_code;
using client::Opcode;
using client::ResponseCode;
using client::VersionOf;
using Clock = std::chrono::steady_clock;
using link::Expansion;

namespace
{

constexpr std::size_t max_body = std::size_t{70} * 1024;       // the largest packet of a client: its settings
constexpr std::size_t max_proof_bytes = std::size_t{10} * 1024; // before its proof: its account, its digest, its AddOns
constexpr std::chrono::seconds fast_ping{27}; // it pings every 30 s
constexpr std::size_t max_fast_pings = 2;     // in a row
constexpr std::array all_versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

// Why a character does not enter the world, as the three clients number it.
enum class LoginFailure : std::uint8_t
{
    failed = 0,
    no_world = 1,
    no_character = 5,
};

std::int64_t number(auto value)
{
    return static_cast<std::int64_t>(value);
}

std::optional<Expansion> version_of(std::uint32_t build)
{
    auto const known = build <= 0xFFFF ? login::find_accepted_build(static_cast<std::uint16_t>(build)) : std::nullopt;
    if (!known || known->major < 1 || known->major > link::expansion_count)
        return std::nullopt;
    return static_cast<Expansion>(known->major - 1);
}

// A creation, a deletion or a new name, asked of the store and not answered yet.
struct Write
{
    std::variant<msg::CharacterCreate, msg::CharacterDelete, msg::CharacterRename> asked;
    Clock::time_point until;
    bool told = false; // the client was told it failed, without anyone knowing: the list will say

    // The character it is about; 0: one that is not there yet.
    [[nodiscard]] std::uint32_t character() const
    {
        if (auto const* const deletion = std::get_if<msg::CharacterDelete>(&asked))
            return deletion->character;
        if (auto const* const rename = std::get_if<msg::CharacterRename>(&asked))
            return rename->character;
        return 0;
    }
};

struct Client
{
    enum class State : std::uint8_t
    {
        proving, // challenged
        opening, // the login service is asked: nothing more is read
        screen,
        entering, // its character is being given to the world: what it says waits
        playing,  // its packets go to the map
        leaving, // refused: once it has read why, it is closed
        closed,
    };

    Client(tcp::socket given, std::uint64_t given_id) : socket(std::move(given)), id(given_id), timer(socket.get_executor()), list_timer(socket.get_executor()), write_timer(socket.get_executor()), realm_timer(socket.get_executor()) {}

    tcp::socket socket;
    std::uint64_t id;
    asio::steady_timer timer; // its session's
    asio::steady_timer list_timer;
    asio::steady_timer write_timer;
    asio::steady_timer realm_timer;
    std::string address;
    std::string from; // its address, as the limits have it
    std::optional<login::Address> limited; // counted for its address
    State state = State::proving;
    std::uint16_t port = 0;
    std::optional<Expansion> version;
    msg::RelayRealm realm;
    client::AuthChallenge challenge;
    std::uint32_t short_seed = 0; // what a client older than 3.3.5a reads of the challenge
    msg::SessionOpen session;
    std::vector<std::uint8_t> addons;
    std::vector<std::uint8_t> key; // of its login, once it proved it
    KnownAccount account;
    std::optional<client::HeaderCrypt> crypt;
    client::Decoder decoder{client::Sender::client, max_body};
    std::array<std::uint8_t, 4096> buffer{};
    std::vector<std::uint8_t> waiting;
    std::vector<std::uint8_t> writing;
    bool is_writing = false;

    Clock::time_point since = Clock::now(); // of its state
    Clock::time_point heard = since;
    Clock::time_point active = since; // but its pings
    Clock::time_point window = since;
    std::size_t in_window = 0;
    std::optional<Clock::time_point> last_ping;
    std::size_t fast_pings = 0;

    std::map<std::uint32_t, bool> known; // its characters as it was told; whether one must be renamed
    bool wants_list = false;
    bool list_asked = false; // the store is asked now
    Clock::time_point list_until;
    std::optional<Write> write;
    std::uint64_t writes = 0; // begun: a list asked before the last one is old

    std::set<std::uint32_t> guilds_asked; // at the screen: answered once it is in the world

    std::uint32_t character = 0; // in the world, or on its way there
    std::uint64_t epoch = 0;     // the last one it was given under
    bool created = false; // in the world, and its client was given its own character
    Clock::time_point enter_until;
    std::shared_ptr<ClientData> data; // what its client keeps here; nothing: it asked for nothing yet
    std::shared_ptr<Tickets> tickets; // what its character wrote to the game masters; nothing: it asked for nothing yet
    bool greeted = false;             // in the world, and told its message of the day, if there is one
    bool settled = false;             // in the world, and past the moment when it hears of it
    bool data_refused = false;        // it said what no client says: written once
    std::uint64_t entries = 0; // begun: what comes of an older one is not for it any more

    [[nodiscard]] bool has_session() const noexcept { return state == State::screen || state == State::entering || state == State::playing; }
};

using ClientPtr = std::shared_ptr<Client>;
using State = Client::State;

struct Port
{
    std::shared_ptr<tcp::acceptor> acceptor; // nothing: it could not be opened
    std::string why_not;
    std::map<Expansion, msg::RelayRealm> realms;
};

struct Creations // of an account
{
    double left = static_cast<double>(max_creations);
    Clock::time_point at = Clock::now();
};

} // namespace

// NOLINTBEGIN(bugprone-unchecked-optional-access): the analysis does not see what a ClientPtr holds. A client has its version from its
// proof on, its write from begin() to its answer; each is looked at before it is used.
struct Relay::Impl : std::enable_shared_from_this<Impl>
{
    using Handler = void (Impl::*)(ClientPtr const&, std::span<const std::uint8_t>);

    Impl(asio::io_context& given_io, cm::log::Log& given_log, RelayOptions given)
        : io(given_io), log(given_log), options(std::move(given)), ports_timer(io), sweep_timer(io)
    {
    }

    asio::io_context& io;
    cm::log::Log& log;
    RelayOptions options;
    crypto::SystemRandom random;
    link::IdempotencyKeys keys;
    std::shared_ptr<Creation const> creation;
    std::array<client::HandlerTable<Handler>*, link::expansion_count> handlers{};
    std::vector<std::unique_ptr<client::HandlerTable<Handler>>> tables;
    std::array<std::vector<Opcode>, link::expansion_count> its_tickets; // of a client in the world, read by Tickets.h

    std::shared_ptr<link::Reconnector> login;
    std::shared_ptr<link::Reconnector> store;
    std::shared_ptr<link::Connection> login_link; // welcomed there
    std::unique_ptr<Social> social;
    std::shared_ptr<link::Reconnector> map; // where the login service says it is
    std::pair<std::string, std::uint16_t> map_at;
    std::map<std::uint8_t, bool> worlds; // by realm: it can be entered
    std::uint64_t directory = 0;         // the last one heard
    std::map<std::string, std::string, std::less<>> last_error; // by service: said once

    msg::RelayRealms realms;
    std::map<std::uint8_t, std::vector<rules::Change>> rules; // what is changed of them, of each realm
    [[nodiscard]] std::vector<rules::Change> rules_of(std::uint8_t realm) const
    {
        auto const its = rules.find(realm);
        return its != rules.end() ? its->second : std::vector<rules::Change>{};
    }
    login::AdmissionSettings limits;
    PacketLog packets{options.packets};
    client::UpdateCompressor compressor; // of all the clients: one thread
    std::map<std::uint16_t, Port> ports;
    std::map<std::uint8_t, std::string> doors; // by open realm: why its clients cannot come; empty: they can
    std::map<Expansion, std::optional<std::string>> lacks_said;
    std::optional<std::string> ports_said; // as on_ports was told
    std::optional<msg::RelayServes> served;    // as the login service was told
    asio::steady_timer ports_timer;
    asio::steady_timer sweep_timer;

    std::map<std::uint64_t, ClientPtr> clients;
    std::map<std::uint64_t, std::uint32_t> last_writes; // the sessions, and their accounts, whose client is gone and whose last settings are being written
    std::vector<std::pair<msg::Kick, std::function<void()>>> kicks; // done, and not said yet: they wait for these
    std::size_t unproven = 0;
    std::map<std::string, std::set<std::uint64_t>> early; // by address: those that are not at their characters, the oldest first
    // Their numbers go on from one relay to the next: the login service never takes one for another's.
    std::uint64_t next_session = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    login::AddressLimits addresses;
    std::unordered_map<std::uint32_t, Creations> creations;
    std::uint64_t accepted = 0;
    std::uint64_t opened = 0;
    std::uint64_t refused = 0; // by the login service
    std::uint64_t turned_away = 0; // too many
    bool stopped = false;

    // --- Start ---

    cm::expected<void, std::string> open()
    {
        for (auto const version : all_versions)
        {
            VersionOf const scope{version};
            auto& table = *tables.emplace_back(std::make_unique<client::HandlerTable<Handler>>());
            handlers.at(static_cast<std::size_t>(version)) = &table;
            std::vector<std::pair<Opcode, Handler>> wanted{{Opcode::CMSG_PING, &Impl::on_ping}, {Opcode::CMSG_CHAR_ENUM, &Impl::on_list},
                {Opcode::CMSG_CHAR_CREATE, &Impl::on_create}, {Opcode::CMSG_CHAR_DELETE, &Impl::on_delete},
                {Opcode::CMSG_CHAR_RENAME, &Impl::on_rename}, {Opcode::CMSG_PLAYER_LOGIN, &Impl::on_enter},
                {Opcode::CMSG_GUILD_QUERY, &Impl::on_guild_asked}};
            if (client::since(Expansion::tbc))
                wanted.emplace_back(Opcode::CMSG_REALM_SPLIT, &Impl::on_realm_split);
            if (client::since(Expansion::wotlk))
                wanted.emplace_back(Opcode::CMSG_READY_FOR_ACCOUNT_DATA_TIMES, &Impl::on_settings_wanted);
            for (auto const& one : std::initializer_list<std::pair<Opcode, Handler>>{{Opcode::CMSG_UPDATE_ACCOUNT_DATA, &Impl::on_settings},
                     {Opcode::CMSG_REQUEST_ACCOUNT_DATA, &Impl::on_settings_asked}, {Opcode::CMSG_TUTORIAL_FLAG, &Impl::on_tutorial_flag},
                     {Opcode::CMSG_TUTORIAL_CLEAR, &Impl::on_tutorial_clear}, {Opcode::CMSG_TUTORIAL_RESET, &Impl::on_tutorial_reset}})
                wanted.push_back(one);
            for (auto const opcode : ticket_opcodes())
                its_tickets.at(static_cast<std::size_t>(version)).push_back(opcode);
            for (auto const& [opcode, handler] : wanted)
                if (auto const on = table.on(opcode, handler); !on)
                    return on;
        }
        auto tls = link::make_tls_context(options.key);
        if (!tls)
            return cm::unexpected("TLS: " + tls.error().message);
        login = connect(*tls, options.login, link::PeerRole::login, "login", [this](auto const& to) { login_is_there(to); },
            [this] { login_is_gone(); });
        store = connect(*tls, options.store, link::PeerRole::store, "store", [this](auto const& to) { store_is_there(to); }, [] {});
        if (options.social.port != 0)
            social = std::make_unique<Social>(io, log, *tls, to(options.social, link::PeerRole::social),
                [this](std::uint64_t session, Opcode opcode, std::span<const std::uint8_t> body) {
                    if (auto const at = clients.find(session); at != clients.end() && at->second->state == State::playing)
                        send(ClientPtr{at->second}, opcode, body);
                });
        sweep();
        return {};
    }

    [[nodiscard]] link::Reconnector::Options to(RelayOptions::Service const& where, link::PeerRole role) const
    {
        link::Reconnector::Options wanted;
        wanted.client.host = where.host;
        wanted.client.port = where.port;
        wanted.client.server_key = options.centre_key;
        wanted.client.name = "relay";
        wanted.client.software = options.software;
        wanted.client.server_role = role;
        wanted.client.role = link::PeerRole::relay;
        wanted.client.transport = options.transport;
        return wanted;
    }

    std::shared_ptr<link::Reconnector> connect(link::TlsContext const& tls, RelayOptions::Service const& where, link::PeerRole role,
        std::string const& name, std::function<void(std::shared_ptr<link::Connection> const&)> there, std::function<void()> gone)
    {
        auto out = link::Reconnector::create(io.get_executor(), tls, to(where, role));
        auto const weak = weak_from_this();
        out->on_connected([weak, name, there = std::move(there)](std::shared_ptr<link::Connection> const& connection) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->last_error.erase(name);
            self->log.info("connected to the {} service ({})", name, connection->local() ? "same machine" : "network");
            there(connection);
        });
        out->on_disconnected([weak, name, gone = std::move(gone)](link::Error const& error) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->log.warning("the {} service is gone: {}. What the players ask of it waits", name, error.message);
            gone();
        });
        out->on_failed([weak, name](link::Error const& error, std::chrono::milliseconds) {
            auto const self = weak.lock();
            if (!self || self->stopped || std::exchange(self->last_error[name], error.message) == error.message)
                return;
            self->log.print(cm::log::Level::detail, "the {} service cannot be reached yet: {}", name, error.message);
        });
        out->start();
        return out;
    }

    template <class F>
    void after(asio::steady_timer& timer, std::chrono::milliseconds delay, F work)
    {
        timer.expires_after(delay);
        timer.async_wait([weak = weak_from_this(), work = std::move(work)](error_code const& error) {
            if (auto const self = weak.lock(); self && !error && !self->stopped)
                work(*self);
        });
    }

    void stop()
    {
        if (std::exchange(stopped, true))
            return;
        ports_timer.cancel();
        sweep_timer.cancel();
        for (auto& port : ports)
            close_port(port.second);
        auto const all = clients;
        for (auto const& one : all)
            drop(one.second);
        login->stop(link::GoodbyeReason::shutdown, "the relay stops", std::chrono::seconds{2});
        store->stop(link::GoodbyeReason::shutdown, "the relay stops", std::chrono::seconds{2});
        if (map)
            map->stop(link::GoodbyeReason::shutdown, "the relay stops", std::chrono::seconds{2});
        if (social)
            social->stop();
        login_link.reset();
    }

    // --- The login service ---

    void login_is_there(std::shared_ptr<link::Connection> const& connection)
    {
        directory = 0; // a clock set back between two login services: the new one is heard all the same
        auto const weak = weak_from_this();
        connection->on<msg::RelayRealms>([weak](msg::RelayRealms now) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->take_realms(std::move(now));
        });
        connection->on<msg::RealmRules>([weak](msg::RealmRules const& now) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            auto const& its = self->rules[now.realm] = rules::from_wire(now);
            if (self->social)
                self->social->set_rules(now.realm, rules::final_values(its, rules::every_realm));
        });
        connection->on<msg::Kick>([weak, to = std::weak_ptr{connection}](msg::Kick const& kick) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            self->on_kick(kick);
            // Once it is said to be done, its session is closed: what its client gave last is written before.
            self->kicks.emplace_back(kick, [to, id = kick.command_id] {
                if (auto const answer = to.lock())
                    (void)answer->notify(msg::CommandAck{.command_id = id, .result = link::CommandResult::done, .code = 0, .value = 0, .detail = {}});
            });
            self->answer_kicks();
        });
        connection->on<msg::ProcessDirectory>([weak](msg::ProcessDirectory const& now) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->take_world(now);
        });
        connection->on<msg::AccountFacts>([weak](msg::AccountFacts const& facts) {
            if (auto const self = weak.lock())
                self->take_facts(facts.accounts);
        });
        msg::RelayHello hello;
        hello.capacity = realms.max_clients;
        for (auto const& [id, c] : clients)
            if (c->has_session())
                hello.sessions.push_back({.session = id, .realm = c->realm.realm, .account = c->account.fact.account, .character = c->character});
        served.reset();
        connection->request(hello, [weak, connection_of = std::weak_ptr{connection}](cm::expected<msg::RelayWelcome, link::Error> const& welcome) {
            auto const self = weak.lock();
            auto const now = connection_of.lock();
            if (!self || self->stopped || !now)
                return;
            if (!welcome)
            {
                self->log.warning("the login service did not take the relay: {}", welcome.error().message);
                return now->close(); // and again
            }
            self->login_link = now;
            self->take_facts(welcome->facts);
            for (auto const id : welcome->unknown)
                if (auto const gone = self->clients.find(id); gone != self->clients.end())
                {
                    auto const c = gone->second;
                    self->drop(c, false);
                }
            self->tell_doors();
        });
    }

    void login_is_gone()
    {
        login_link.reset();
    }

    // Not of one that is still being opened: the answer that opens it has them too, and is the last word for now.
    void take_facts(std::vector<msg::AccountFact> const& facts)
    {
        for (auto const& fact : facts)
            for (auto const& [id, c] : clients)
            {
                if (!c->has_session() || c->account.fact.account != fact.account)
                    continue;
                c->account = {.fact = fact};
                if (c->state == State::screen)
                    continue; // told when it goes in
                if (social)
                    social->account(id, fact);
                // What is said around goes by the map.
                if (auto const world = map ? map->connection() : nullptr; world && !world->notify(msg::WorldAccount{.session = id, .account = fact}))
                    world->close();
            }
    }

    void on_kick(msg::Kick const& kick)
    {
        std::vector<ClientPtr> out;
        // One that is being opened too: it is held at the login service already.
        for (auto const& [id, c] : clients)
            if ((c->has_session() || c->state == State::opening) && (kick.session == id || (kick.session == 0 && c->account.fact.account == kick.account)))
                out.push_back(c);
        for (auto const& c : out)
        {
            log.info("{} is sent away: {}", c->session.account, link::to_string(kick.reason));
            drop(c, false);
        }
    }

    // Those of which nothing is being written any more.
    void answer_kicks()
    {
        std::vector<std::function<void()>> done;
        std::erase_if(kicks, [&](auto& one) {
            auto const& kick = one.first;
            if (std::ranges::any_of(last_writes, [&](auto const& its) { return kick.session == its.first || (kick.session == 0 && kick.account == its.second); }))
                return false;
            done.push_back(std::move(one.second));
            return true;
        });
        for (auto const& answer : done)
            answer();
    }

    // What the realms that are open lack, once they are known.
    void say_what_lacks()
    {
        if (!creation)
            return;
        for (auto const& realm : realms.realms)
        {
            if (!realm.open)
                continue;
            auto const& why = creation->why_not(realm.expansion);
            auto& before = lacks_said[realm.expansion];
            if (before == why)
                continue;
            before = why;
            if (why.empty())
                log.info("characters can be created on the realms of {}", link::to_string(realm.expansion));
            else
                log.warning("no character can be created on the realms of {}: {}", link::to_string(realm.expansion), why);
        }
    }

    // --- The ports ---

    void take_realms(msg::RelayRealms now)
    {
        bool const moved = now.address != realms.address;
        realms = std::move(now);
        say_what_lacks();
        limits.exempt_loopback = options.exempt_loopback;
        limits.max_per_address = realms.max_per_address;
        limits.per_address_per_minute = realms.per_address_per_minute;
        std::map<std::uint16_t, std::map<Expansion, msg::RelayRealm>> wanted;
        doors.clear();
        for (auto const& realm : realms.realms)
        {
            if (!realm.open)
                continue;
            auto const [there, first] = wanted[realm.port].try_emplace(realm.expansion, realm);
            doors[realm.realm] = first ? std::string{}
                                       : std::format("its port {} is that of {}, of the same version of the game: give it another (cm realm set {} --port <port>)",
                                             realm.port, there->second.name, realm.realm);
        }
        std::erase_if(ports, [&](auto& port) {
            bool const gone = moved || !wanted.contains(port.first);
            if (gone)
                close_port(port.second);
            return gone;
        });
        for (auto& [port, its_realms] : wanted)
            ports[port].realms = std::move(its_realms);
        open_ports();
    }

    static void close_port(Port& port)
    {
        error_code ignored;
        if (port.acceptor)
            (void)port.acceptor->close(ignored);
        port.acceptor.reset();
    }

    void open_ports()
    {
        bool again = false;
        std::string all;
        for (auto& [number, port] : ports)
        {
            if (!port.acceptor)
            {
                auto const before = std::exchange(port.why_not, open_port(number, port));
                if (port.why_not.empty())
                    log.info("game clients are awaited on {}:{}", realms.address, number);
                else if (port.why_not != before)
                    log.error("no game client can come: {}. Tried again every {} s", port.why_not,
                        std::chrono::duration_cast<std::chrono::seconds>(options.times.port).count());
            }
            if (!port.why_not.empty())
            {
                again = true;
                all += (all.empty() ? "" : "; ") + port.why_not;
            }
            for (auto const& one : port.realms)
                doors[one.second.realm] = port.why_not;
        }
        if (again)
            after(ports_timer, options.times.port, [](Impl& self) { self.open_ports(); });
        if (options.on_ports && ports_said != all)
            options.on_ports(all);
        ports_said = std::move(all);
        tell_doors();
    }

    std::string open_port(std::uint16_t number, Port& port)
    {
        error_code error;
        auto const address = asio::ip::make_address(realms.address, error);
        auto acceptor = std::make_shared<tcp::acceptor>(io);
        if (!error)
        {
            tcp::endpoint const endpoint{address, number};
            (void)acceptor->open(endpoint.protocol(), error);
#ifndef _WIN32 // there, it would share a port that another program has
            if (!error)
                (void)acceptor->set_option(tcp::acceptor::reuse_address(true), error);
#endif
            if (!error && address.is_v6() && address.is_unspecified())
                (void)acceptor->set_option(asio::ip::v6_only(false), error);
            if (!error)
                (void)acceptor->bind(endpoint, error);
            if (!error)
                (void)acceptor->listen(asio::socket_base::max_listen_connections, error);
        }
        if (error)
            return std::format("port {} of {}: {}", number, realms.address, error.message());
        port.acceptor = acceptor;
        accept(acceptor, number);
        return {};
    }

    void accept(std::shared_ptr<tcp::acceptor> const& acceptor, std::uint16_t port)
    {
        acceptor->async_accept([weak = weak_from_this(), acceptor, port](error_code const& error, tcp::socket socket) {
            auto const self = weak.lock();
            if (!self || self->stopped || !acceptor->is_open())
                return;
            if (!error)
            {
                self->greet(std::move(socket), port);
                return self->accept(acceptor, port);
            }
            // Out of files, and the like: later.
            auto const timer = std::make_shared<asio::steady_timer>(self->io, std::chrono::milliseconds{100});
            timer->async_wait([weak, acceptor, port, timer](error_code const&) {
                if (auto const later = weak.lock(); later && !later->stopped && acceptor->is_open())
                    later->accept(acceptor, port);
            });
        });
    }

    void tell_doors()
    {
        if (!login_link)
            return;
        msg::RelayServes now;
        for (auto const& [realm, why_not] : doors)
            now.realms.push_back({.realm = realm, .why_not = why_not});
        if (served == now)
            return;
        if (login_link->notify(now))
            served = std::move(now);
    }

    // --- A client ---

    void greet(tcp::socket socket, std::uint16_t port)
    {
        ++accepted;
        error_code error;
        auto const from = socket.remote_endpoint(error);
        auto const its_port = ports.find(port);
        if (error || its_port == ports.end())
            return;
        std::optional<login::Address> limited;
        auto address = login::address_of(from.address());
        if (unproven >= max_unproven)
            make_room(std::ranges::max_element(early, {}, [](auto const& one) { return one.second.size(); })->first, {});
        if (clients.size() >= realms.max_clients || unproven >= max_unproven)
        {
            ++turned_away;
            return;
        }
        auto key = address.key;
        switch (addresses.arrive(address, Clock::now(), limits))
        {
        case login::AddressLimits::Verdict::pass: limited = std::move(address); break;
        case login::AddressLimits::Verdict::exempt: break;
        case login::AddressLimits::Verdict::too_many:
        case login::AddressLimits::Verdict::too_fast: ++turned_away; return;
        }
        if (limited)
            if (auto const its = early.find(key); its != early.end() && its->second.size() >= max_unproven_per_address && !make_room(key, options.times.held))
            {
                ++turned_away;
                return addresses.leave(*limited);
            }
        (void)socket.set_option(tcp::no_delay(true), error);
        auto const c = std::make_shared<Client>(std::move(socket), next_session++);
        c->limited = std::move(limited);
        c->from = std::move(key);
        early[c->from].insert(c->id);
        auto const shown = from.address();
        c->address = shown.is_v6() && shown.to_v6().is_v4_mapped() ? asio::ip::make_address_v4(asio::ip::v4_mapped, shown.to_v6()).to_string() : shown.to_string();
        c->port = port;
        ++unproven;
        clients.emplace(c->id, c);

        std::array<std::uint8_t, 4> seed{};
        if (!random.fill(seed) || !random.fill(c->challenge.seeds))
        {
            log.error("no random numbers: a client is not served");
            return drop(c);
        }
        for (auto const byte : seed)
            c->challenge.server_seed = (c->challenge.server_seed << 8U) | byte;
        // Nobody knows yet whose version it is. 3.3.5a's challenge is longer: the others read the beginning, which is always 1,
        // and leave the rest. Their proof is then good for any connection: the login service takes each once. Where no client of
        // 3.3.5a is awaited, the short one.
        bool const with_wotlk = its_port->second.realms.contains(Expansion::wotlk);
        c->short_seed = with_wotlk ? 1 : c->challenge.server_seed;
        {
            VersionOf const scope{with_wotlk ? Expansion::wotlk : Expansion::classic};
            send(c, Opcode::SMSG_AUTH_CHALLENGE, client::write(c->challenge));
        }
        read(c);
    }

    // The oldest of this address that has proven nothing for so long goes. False: they all wait for the login service.
    bool make_room(std::string const& address, std::chrono::milliseconds held)
    {
        bool others = false;
        auto const now = Clock::now();
        for (auto const id : early.at(address))
        {
            auto const c = clients.at(id);
            if (c->state != State::proving && c->state != State::leaving)
                continue;
            if (now - c->since < held)
            {
                others = true; // just come, as many do at once behind one address: the limit of the address is enough
                continue;
            }
            ++turned_away;
            drop(c);
            return true;
        }
        return others;
    }

    void not_early(Client const& c)
    {
        auto const its = early.find(c.from);
        if (its != early.end() && its->second.erase(c.id) != 0 && its->second.empty())
            early.erase(its);
    }

    void read(ClientPtr const& c)
    {
        c->socket.async_read_some(asio::buffer(c->buffer), [weak = weak_from_this(), c](error_code const& error, std::size_t size) {
            auto const self = weak.lock();
            if (!self || c->state == State::closed)
                return;
            if (error)
                return self->drop(c);
            if (c->state == State::leaving)
                return self->read(c); // until it closes, or its time is over
            c->decoder.feed(std::span{c->buffer}.first(size));
            if (c->state == State::proving && c->decoder.pending() > max_proof_bytes)
                return self->drop(c);
            self->process(c);
            if (c->state == State::entering && c->decoder.pending() > max_body)
                return self->drop(c); // it waits for the world, and says too much meanwhile
            if (c->state != State::closed && c->state != State::opening)
                self->read(c);
        });
    }

    void process(ClientPtr const& c)
    {
        std::optional<VersionOf> scope;
        if (c->version)
            scope.emplace(*c->version);
        auto const now = Clock::now();
        if (now - c->window >= std::chrono::seconds{1})
        {
            c->window = now;
            c->in_window = 0;
        }
        while (c->state == State::proving || c->state == State::screen || c->state == State::playing)
        {
            auto const packet = c->decoder.next_view();
            if (!packet || (*packet && ++c->in_window > max_packets))
            {
                log.info("{} is cut: {}", c->address, packet ? std::string{"too many packets"} : packet.error());
                return drop(c);
            }
            if (!*packet)
                return;
            c->heard = now;
            auto const& [opcode, body] = **packet;
            if (c->state == State::proving)
                return on_proof(c, opcode, body);
            if (log.enabled(cm::log::Level::debug))
            {
                auto const name = opcode <= 0xFFFF ? client::find_opcode(static_cast<std::uint16_t>(opcode)) : std::nullopt;
                log.debug("{} > {}, {} bytes", c->address, name ? client::to_string(*name) : std::string_view{"?"}, body.size());
            }
            if (opcode <= 0xFFFF)
                write_down(c, PacketLog::From::client, static_cast<std::uint16_t>(opcode), body);
            if (c->state == State::playing && !is_ours(opcode))
            {
                if (to_the_game_masters(c, opcode, body))
                    continue;
                if (!social || !social->take(c->id, static_cast<std::uint16_t>(opcode), body))
                    to_world(c, static_cast<std::uint16_t>(opcode), body);
                continue;
            }
            auto const* const handler = opcode <= 0xFFFF ? handlers.at(static_cast<std::size_t>(*c->version))->find(static_cast<std::uint16_t>(opcode)) : nullptr;
            if (handler == nullptr)
                continue; // a sign of life, what is of the world: nothing to say to it here
            if (*handler != &Impl::on_ping)
                c->active = now;
            (this->**handler)(c, body);
        }
    }

    // Of one that plays: what is not for the map.
    static bool is_ours(std::uint32_t opcode)
    {
        constexpr std::array ours{Opcode::CMSG_PING, Opcode::CMSG_UPDATE_ACCOUNT_DATA, Opcode::CMSG_REQUEST_ACCOUNT_DATA,
            Opcode::CMSG_TUTORIAL_FLAG, Opcode::CMSG_TUTORIAL_CLEAR, Opcode::CMSG_TUTORIAL_RESET};
        return std::ranges::any_of(ours, [opcode](Opcode one) { return client::wire(one) == opcode; });
    }

    bool to_the_game_masters(ClientPtr const& c, std::uint32_t opcode, std::span<const std::uint8_t> body)
    {
        auto const& all = its_tickets.at(static_cast<std::size_t>(*c->version));
        auto const which = std::ranges::find_if(all, [opcode](Opcode one) { return client::wire(one) == opcode; });
        return which != all.end() && tickets_of(c).take(*which, body);
    }

    Tickets& tickets_of(ClientPtr const& c)
    {
        if (c->tickets)
            return *c->tickets;
        auto const weak = weak_from_this();
        Tickets::Hooks hooks;
        hooks.store = [weak] {
            auto const self = weak.lock();
            return self ? self->store->connection() : nullptr;
        };
        hooks.next_key = [weak] {
            auto const self = weak.lock();
            return self ? self->keys.next() : 1;
        };
        hooks.send = [weak, it = std::weak_ptr{c}, its = c->entries](Opcode opcode, std::span<const std::uint8_t> body) {
            auto const self = weak.lock();
            if (auto const to = it.lock(); self && to && to->state == State::playing && to->entries == its)
                self->send(to, opcode, body);
        };
        hooks.attempt = std::min(hooks.attempt, options.times.request);
        hooks.again = options.times.again;
        hooks.give_up = options.times.request;
        hooks.between = options.times.ticket;
        c->tickets = std::make_shared<Tickets>(io.get_executor(), *c->version, c->id, c->account.fact.account, c->character, std::move(hooks));
        return *c->tickets;
    }

    void send(ClientPtr const& c, Opcode opcode, std::span<const std::uint8_t> body)
    {
        if (auto const number = client::wire(opcode))
            send(c, *number, body);
        else
            log.error("{} is not in {}", client::to_string(opcode), link::to_string(*c->version));
    }

    void send(ClientPtr const& c, std::uint16_t number, std::span<const std::uint8_t> body)
    {
        auto const named = client::find_opcode(number);
        if (c->state == State::closed || c->state == State::leaving || !named)
            return;
        auto const opcode = *named;
        auto const header = client::server_header(opcode, body.size(), c->crypt ? &*c->crypt : nullptr);
        if (!header)
            return log.error("{}", header.error());
        log.debug("{} < {}, {} bytes", c->address, client::to_string(opcode), body.size());
        write_down(c, PacketLog::From::server, number, body);
        c->waiting.insert(c->waiting.end(), header->bytes.begin(), header->bytes.begin() + header->size);
        c->waiting.insert(c->waiting.end(), body.begin(), body.end());
        if (c->waiting.size() > (c->state == State::playing ? max_waiting_in_world : max_waiting))
        {
            log.info("{} is cut: it does not read what it is sent", c->address);
            return drop(c);
        }
        write(c);
    }

    // A large update goes compressed, as the official servers send it: `body` is the compressor's then, until the next one.
    void pack(std::uint16_t& number, std::span<const std::uint8_t>& body)
    {
        auto const opcode = client::find_opcode(number);
        if (!opcode || !client::goes_compressed(*opcode, body.size()))
            return;
        auto const smaller = compressor.compress(body);
        if (!smaller)
            return log.warning("{}: sent as it is", smaller.error()); // the clients read both
        number = client::wire(Opcode::SMSG_COMPRESSED_UPDATE_OBJECT).value();
        body = *smaller;
    }

    void write_down(ClientPtr const& c, PacketLog::From from, std::uint16_t number, std::span<const std::uint8_t> body)
    {
        if (!c->crypt) // it proved nothing yet
            return;
        if (auto const wrong = packets.add(c->id, c->session.account, c->session.build, from, number, body); !wrong.empty())
            log.warning("{}", wrong);
    }

    void write(ClientPtr const& c)
    {
        if (c->is_writing || c->waiting.empty())
            return;
        c->is_writing = true;
        std::swap(c->waiting, c->writing);
        asio::async_write(c->socket, asio::buffer(c->writing), [weak = weak_from_this(), c](error_code const& error, std::size_t) {
            c->is_writing = false;
            c->writing.clear();
            auto const self = weak.lock();
            if (!self || c->state == State::closed)
                return;
            if (error)
                return self->drop(c);
            self->write(c);
            // Closed by us at once, the last bytes could be lost: it is told that nothing follows, and it closes.
            error_code ignored;
            if (c->state == State::leaving && !c->is_writing)
                (void)c->socket.shutdown(tcp::socket::shutdown_send, ignored);
        });
    }

    // `tell`: the login service, that its session is over.
    void drop(ClientPtr const& c, bool tell = true)
    {
        auto const before = std::exchange(c->state, State::closed);
        if (before == State::closed)
            return;
        c->timer.cancel();
        c->list_timer.cancel();
        c->write_timer.cancel();
        c->realm_timer.cancel();
        if (before == State::entering || before == State::playing)
            leave_world(c);
        error_code ignored;
        (void)c->socket.shutdown(tcp::socket::shutdown_both, ignored);
        (void)c->socket.close(ignored);
        clients.erase(c->id);
        packets.ended(c->id);
        not_early(*c);
        if (c->limited)
            addresses.leave(*c->limited);
        if (before == State::proving || before == State::opening)
            --unproven;
        if (before == State::opening && tell)
            close_session(c->id); // it may be open there already
        if (before == State::screen || before == State::entering || before == State::playing)
        {
            log.info("{} leaves {}", c->session.account, c->realm.name);
            // What its client gave last is written first: the store takes nothing of a closed session.
            if (c->data)
            {
                last_writes.emplace(c->id, c->account.fact.account);
                c->data->finish([weak = weak_from_this(), id = c->id, tell] {
                    auto const self = weak.lock();
                    if (!self)
                        return;
                    self->last_writes.erase(id);
                    if (self->stopped)
                        return;
                    if (tell)
                        self->close_session(id);
                    self->answer_kicks();
                });
            }
            if (tell && (!c->data || stopped))
                close_session(c->id);
        }
    }

    void close_session(std::uint64_t id) const
    {
        if (login_link) // without it: not brought back, it is closed there
            login_link->request(msg::SessionClose{.session = id, .reason = stopped ? msg::CloseReason::relay_stopping : msg::CloseReason::client_left},
                [](auto const&) {}, options.times.request);
    }

    // Told why, then closed.
    void refuse(ClientPtr const& c, ResponseCode code)
    {
        ++refused;
        client::AuthResponse response;
        response.code = code;
        if (auto const body = client::write(response))
            send(c, Opcode::SMSG_AUTH_RESPONSE, *body);
        if (c->state == State::closed)
            return;
        bool const reads = c->state == State::proving;
        --unproven;
        c->state = State::leaving;
        c->since = Clock::now();
        if (!reads)
            read(c);
    }

    // --- Its session ---

    void on_proof(ClientPtr const& c, std::uint32_t opcode, std::span<const std::uint8_t> body)
    {
        // The packet and its first field are the same in every version.
        VersionOf const any{Expansion::classic};
        if (opcode != client::wire(Opcode::CMSG_AUTH_SESSION) || body.size() < 4)
            return drop(c);
        std::uint32_t const build = std::uint32_t{body[0]} | std::uint32_t{body[1]} << 8U | std::uint32_t{body[2]} << 16U | std::uint32_t{body[3]} << 24U;
        auto const version = version_of(build);
        auto const port = ports.find(c->port);
        auto const realm = version && port != ports.end() ? port->second.realms.find(*version) : std::map<Expansion, msg::RelayRealm>::iterator{};
        if (!version || port == ports.end() || realm == port->second.realms.end())
        {
            log.info("{} is refused: no realm of its version here (build {}, port {})", c->address, build, c->port);
            return refuse(c, ResponseCode::AUTH_VERSION_MISMATCH);
        }
        c->version = version;
        c->realm = realm->second;
        VersionOf const its{*version};
        auto auth = client::read_auth_session(body);
        if (!auth)
        {
            log.info("{} is cut: {}", c->address, auth.error());
            return drop(c);
        }
        // As the login takes them. What anyone sends goes no further: neither to the logs, nor to the other services.
        if (link::printable_text(auth->account) != auth->account)
        {
            log.info("{} is refused: no account has such a name", c->address);
            return refuse(c, ResponseCode::AUTH_UNKNOWN_ACCOUNT);
        }
        c->addons = std::move(auth->addons);
        auto& session = c->session;
        session.session = c->id;
        session.realm = c->realm.realm;
        session.build = static_cast<std::uint16_t>(build);
        session.client_family = login::client_family_of(session.build).value_or("");
        session.account = auth->account;
        session.address = c->address;
        session.proof = client::session_proof(*auth, client::since(Expansion::wotlk) ? c->challenge.server_seed : c->short_seed);
        c->state = State::opening;
        c->since = Clock::now();
        open_session(c);
    }

    void open_session(ClientPtr const& c)
    {
        if (c->state != State::opening)
            return;
        auto const again = [this, c] {
            if (Clock::now() - c->since < options.times.opening)
                return after(c->timer, options.times.again, [c](Impl& self) { self.open_session(c); });
            VersionOf const scope{*c->version};
            if (encrypt(c))
                refuse(c, ResponseCode::AUTH_UNAVAILABLE);
        };
        if (!login_link)
            return again();
        login_link->request(
            c->session,
            [weak = weak_from_this(), c, again](cm::expected<msg::SessionOpened, link::Error> const& answer) {
                auto const self = weak.lock();
                if (!self || self->stopped)
                    return;
                if (c->state != State::opening) // gone meanwhile
                {
                    if (answer && answer->verdict == msg::SessionVerdict::ok)
                        self->close_session(c->id);
                    return;
                }
                if (answer)
                    c->key = answer->session_key;
                if (!answer || answer->verdict == msg::SessionVerdict::unavailable)
                    return again();
                c->account.fact.account = answer->account;
                auto const waited = Clock::now() - c->since;
                if (waited >= self->options.times.answer)
                    return self->session_opened(c, *answer);
                self->after(c->timer, std::chrono::ceil<std::chrono::milliseconds>(self->options.times.answer - waited), [c, known = *answer](Impl& later) {
                    if (c->state == State::opening)
                        later.session_opened(c, known);
                });
            },
            options.times.request);
    }

    // One that proved its login reads the rest encrypted, a refusal too. False: it could not be, and it is refused.
    bool encrypt(ClientPtr const& c)
    {
        if (c->key.empty())
            return true; // it proved nothing, or nobody could tell
        auto crypt = client::HeaderCrypt::make(c->key);
        if (!crypt)
        {
            log.error("{}: {}", c->session.account, crypt.error());
            refuse(c, ResponseCode::AUTH_SYSTEM_ERROR);
            return false;
        }
        c->crypt = std::move(*crypt);
        c->decoder.set_crypt(&*c->crypt);
        return true;
    }

    void session_opened(ClientPtr const& c, msg::SessionOpened const& answer)
    {
        VersionOf const scope{*c->version};
        if (!encrypt(c))
            return;
        if (answer.verdict != msg::SessionVerdict::ok)
        {
            log.info("{} from {} is refused at {}: {}", c->session.account, c->address, c->realm.name, link::to_string(answer.verdict));
            return refuse(c, response_of(answer.verdict));
        }
        ++opened;
        --unproven;
        c->state = State::screen;
        not_early(*c);
        c->since = c->heard = c->active = Clock::now();
        c->account = {.fact = answer.facts};
        c->account.fact.account = answer.account;
        log.info("{} from {} is at the characters of {}", c->session.account, c->address, c->realm.name);
        if (!c->addons.empty())
        {
            if (auto const listed = client::read_addon_block(std::exchange(c->addons, {})))
                send(c, Opcode::SMSG_ADDON_INFO, client::write(client::answer_addons(*listed)));
            else
                log.info("{}: {}", c->session.account, listed.error());
        }
        client::AuthResponse response;
        response.full = true;
        response.expansion = static_cast<std::uint8_t>(std::min(answer.facts.expansion, *c->version));
        if (auto const body = client::write(response))
            send(c, Opcode::SMSG_AUTH_RESPONSE, *body);
        process(c);
        if (c->state != State::closed)
            read(c);
    }

    // --- Its characters ---

    void on_list(ClientPtr const& c, std::span<const std::uint8_t> /*empty*/)
    {
        c->wants_list = true;
        c->list_until = Clock::now() + options.times.screen;
        list(c);
    }

    // For the client, or for us: what became of a write that was not answered.
    void list(ClientPtr const& c)
    {
        if (c->state != State::screen || c->list_asked || (!c->wants_list && !(c->write && c->write->told)))
            return;
        if (c->write && !c->write->told)
            return; // after it
        auto const again = [this, c] {
            if (c->wants_list && Clock::now() >= c->list_until)
            {
                log.warning("{}: the store did not give the list of the characters", c->session.account);
                c->wants_list = false;
                VersionOf const scope{*c->version};
                send(c, Opcode::SMSG_CHAR_ENUM, std::array<std::uint8_t, 1>{0xFF}); // more than it can hold: it says that the list failed
            }
            after(c->list_timer, options.times.again, [c](Impl& self) { self.list(c); });
        };
        auto const to = store->connection();
        if (!to)
            return again();
        c->list_asked = true;
        to->request(
            msg::CharacterList{.session = c->id, .realm = c->realm.realm, .account = c->account.fact.account},
            [weak = weak_from_this(), c, again, writes = c->writes](cm::expected<msg::CharacterListReply, link::Error> const& answer) {
                c->list_asked = false;
                auto const self = weak.lock();
                if (!self || self->stopped || c->state != State::screen)
                    return;
                if (c->writes != writes)
                    return self->list(c); // or after what began meanwhile
                if (!answer)
                    return again();
                self->listed(c, answer->characters);
            },
            options.times.request);
    }

    void listed(ClientPtr const& c, std::vector<msg::CharacterSummary> characters)
    {
        VersionOf const scope{*c->version};
        c->write.reset(); // asked after it: whatever became of it is in there
        c->known.clear();
        for (auto& one : characters)
        {
            c->known[one.identity.guid] = (one.at_login & msg::at_login::rename) != 0;
            if (creation && one.outfit.empty() && (one.at_login & msg::at_login::initialise) != 0)
                one.outfit = creation->outfit(*c->version, one.identity.race, one.identity.class_id, one.identity.gender);
        }
        if (!std::exchange(c->wants_list, false))
            return;
        auto const body = client::write_char_enum(to_char_enum(characters));
        if (!body)
        {
            log.error("{}: {}", c->session.account, body.error());
            return drop(c);
        }
        send(c, Opcode::SMSG_CHAR_ENUM, *body);
    }

    void answer(ClientPtr const& c, Opcode opcode, ResponseCode code)
    {
        auto const body = client::write_char_result(code);
        if (body)
            send(c, opcode, *body);
        else
            log.error("{}", body.error());
    }

    void on_create(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const wanted = client::read_char_create(body);
        if (!wanted)
            return answer(c, Opcode::SMSG_CHAR_CREATE, ResponseCode::CHAR_CREATE_ERROR);
        if (c->write)
            return answer(c, Opcode::SMSG_CHAR_CREATE, ResponseCode::CHAR_CREATE_ERROR);
        auto const start = creation ? creation->check(*c->version, *wanted, c->account.fact.expansion, rules_of(c->realm.realm)) : cm::unexpected(ResponseCode::CHAR_CREATE_DISABLED);
        if (!start)
            return answer(c, Opcode::SMSG_CHAR_CREATE, start.error());
        auto request = to_create(*wanted);
        request.level = start->level;
        request.start = start->place;
        if (!link::code_points(request.name) || request.name.size() > msg::max_name_bytes)
            return answer(c, Opcode::SMSG_CHAR_CREATE, ResponseCode::CHAR_NAME_INVALID_CHARACTER);
        if (!may_create(c->account.fact.account))
        {
            log.info("{} makes too many characters", c->session.account);
            return answer(c, Opcode::SMSG_CHAR_CREATE, ResponseCode::CHAR_CREATE_ERROR);
        }
        begin(c, std::move(request));
    }

    bool may_create(std::uint32_t account)
    {
        auto& its = creations[account];
        auto const now = Clock::now();
        its.left = std::min(static_cast<double>(max_creations), its.left + (std::chrono::duration<double>(now - its.at).count() / 60));
        its.at = now;
        if (its.left < 1)
            return false;
        its.left -= 1;
        return true;
    }

    void on_delete(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const guid = client::read_char_delete(body);
        if (!guid)
            return drop(c);
        if (c->write || *guid > link::limits::max_character || !c->known.contains(static_cast<std::uint32_t>(*guid)))
            return answer(c, Opcode::SMSG_CHAR_DELETE, delete_code(msg::DeleteResult::busy));
        begin(c, msg::CharacterDelete{.key = 0, .session = 0, .realm = 1, .account = 0, .character = static_cast<std::uint32_t>(*guid)});
    }

    void on_rename(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const wanted = client::read_char_rename(body);
        if (!wanted)
            return drop(c);
        auto const known = wanted->guid <= link::limits::max_character ? c->known.find(static_cast<std::uint32_t>(wanted->guid)) : c->known.end();
        if (c->write || known == c->known.end())
            return answer(c, Opcode::SMSG_CHAR_RENAME, ResponseCode::CHAR_NAME_FAILURE);
        if (!link::code_points(wanted->name))
            return answer(c, Opcode::SMSG_CHAR_RENAME, ResponseCode::CHAR_NAME_INVALID_CHARACTER);
        begin(c, msg::CharacterRename{.key = 0, .session = 0, .realm = 1, .account = 0, .character = known->first, .name = wanted->name, .declined_names = {}});
    }

    template <class Request>
    void begin(ClientPtr const& c, Request request)
    {
        request.key = keys.next();
        request.session = c->id;
        request.realm = c->realm.realm;
        request.account = c->account.fact.account;
        ++c->writes;
        c->write = Write{.asked = std::move(request), .until = Clock::now() + options.times.screen};
        ask_write(c);
    }

    // Asked again until it is answered: the store does once what it is asked twice.
    void ask_write(ClientPtr const& c)
    {
        if (c->state != State::screen || !c->write || c->write->told)
            return;
        auto const again = [this, c] {
            if (Clock::now() < c->write->until)
                return after(c->write_timer, options.times.again, [c](Impl& self) { self.ask_write(c); });
            log.warning("{}: the store did not answer about a character", c->session.account);
            c->write->told = true;
            VersionOf const scope{*c->version};
            std::visit([&](auto const& asked) { written(c, asked, std::nullopt); }, c->write->asked);
            list(c); // the truth, whenever it comes
        };
        auto const to = store->connection();
        if (!to)
            return again();
        std::visit(
            [&]<class Request>(Request const& asked) {
                to->request(
                    asked,
                    [weak = weak_from_this(), c, again](cm::expected<typename Request::Reply, link::Error> const& answer) {
                        auto const self = weak.lock();
                        if (!self || self->stopped || c->state != State::screen || !c->write || c->write->told)
                            return;
                        // Refused: it does not know this session yet, just started.
                        if (!answer)
                            return again();
                        auto const done = std::get<Request>(std::move(c->write->asked));
                        c->write.reset();
                        VersionOf const scope{*c->version};
                        self->written(c, done, std::optional{*answer});
                        self->list(c); // if it waited for this
                    },
                    options.times.request);
            },
            c->write->asked);
    }

    void written(ClientPtr const& c, msg::CharacterCreate const& asked, std::optional<msg::CharacterCreated> const& done)
    {
        if (done && done->result == msg::CreateResult::ok)
        {
            c->known.emplace(done->character, false);
            log.info("{} made {} on {}", c->session.account, asked.name, c->realm.name);
        }
        else if (done)
            creations[c->account.fact.account].left += 1; // it was refused: it counts for nothing
        answer(c, Opcode::SMSG_CHAR_CREATE, done ? create_code(*done) : ResponseCode::CHAR_CREATE_ERROR);
    }

    void written(ClientPtr const& c, msg::CharacterDelete const& asked, std::optional<msg::CharacterDeleted> const& done)
    {
        if (done && done->result == msg::DeleteResult::ok)
        {
            c->known.erase(asked.character);
            log.info("{} deleted the character {} of {}", c->session.account, asked.character, c->realm.name);
        }
        answer(c, Opcode::SMSG_CHAR_DELETE, delete_code(done ? done->result : msg::DeleteResult::unavailable));
    }

    void written(ClientPtr const& c, msg::CharacterRename const& asked, std::optional<msg::CharacterRenamed> const& done)
    {
        client::CharRenamed told{.code = ResponseCode::CHAR_NAME_FAILURE, .now = {}};
        if (done)
            told.code = rename_code(*done);
        if (done && done->result == msg::RenameResult::ok)
        {
            c->known[asked.character] = false;
            told.now = {.guid = asked.character, .name = done->name};
            log.info("{} renamed the character {} of {}: {}", c->session.account, asked.character, c->realm.name, done->name);
            forget_name(c->realm.realm, asked.character);
        }
        if (auto const body = client::write_char_renamed(told))
            send(c, Opcode::SMSG_CHAR_RENAME, *body);
    }

    // Those who play may show its old name for as long as they do: each asks for it again. The map first, which answers them.
    void forget_name(std::uint8_t realm, std::uint32_t character)
    {
        if (auto const world = map ? map->connection() : nullptr; world && !world->notify(msg::WorldRenamed{.realm = realm, .character = character}))
            world->close();
        auto const body = client::write_invalidate_player(character);
        std::vector<ClientPtr> to;
        for (auto const& [id, c] : clients)
            if (c->state == State::playing && c->realm.realm == realm)
                to.push_back(c);
        for (auto const& c : to)
        {
            VersionOf const scope{*c->version};
            send(c, Opcode::SMSG_INVALIDATE_PLAYER, body);
        }
    }

    // --- The world ---

    void take_world(msg::ProcessDirectory const& now)
    {
        if (now.version < directory)
            return;
        directory = now.version;
        auto const world = std::ranges::find(now.processes, link::ProcessKind::map, &msg::DirectoryProcess::kind);
        worlds[now.realm] = world != now.processes.end() && world->ready;
        if (world == now.processes.end() || world->port == 0 || map_at == std::pair{world->host, world->port})
            return;
        if (map)
        {
            map->stop(link::GoodbyeReason::shutdown, "the map is elsewhere", std::chrono::seconds{2});
            out_of_the_world(); // those of the one that is gone
        }
        map_at = {world->host, world->port};
        auto tls = link::make_tls_context(options.key);
        if (!tls)
            return log.error("TLS: {}", tls.error().message);
        map = connect(*tls, {.host = world->host, .port = world->port}, link::PeerRole::map, "map", [this](auto const& to) { map_is_there(to); },
            [this, which = map_at] {
                if (which == map_at) // else those who play are in another one
                    out_of_the_world();
            });
    }

    void map_is_there(std::shared_ptr<link::Connection> const& connection)
    {
        auto const weak = weak_from_this();
        connection->on<msg::ServerPacket>([weak](msg::ServerPacket const& packet) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            auto number = packet.number;
            std::span<const std::uint8_t> body = packet.body;
            bool packed = false; // once, for all those it goes to: they are of one realm
            for (auto const id : packet.sessions)
                if (auto const to = self->clients.find(id); to != self->clients.end() && to->second->state == State::playing)
                {
                    auto const c = to->second;
                    VersionOf const scope{*c->version};
                    if (!std::exchange(packed, true))
                        self->pack(number, body);
                    if (packet.number == client::wire(Opcode::SMSG_ACCOUNT_DATA_TIMES))
                    {
                        self->settle(c, packet.body);
                        continue;
                    }
                    self->send(c, number, body);
                    if (!c->greeted && packet.number == client::wire(before_motd()))
                        self->say_motd(c);
                    if (packet.number == client::wire(Opcode::SMSG_NEW_WORLD))
                        c->heard = Clock::now(); // it loads another map: its silence counts from there, as for who enters
                    if (!c->created && self->social && packet.number == client::wire(Opcode::SMSG_UPDATE_OBJECT))
                    {
                        c->created = true;
                        self->social->is_shown(c->id);
                    }
                }
        });
        connection->on<msg::WorldLeft>([weak](msg::WorldLeft const& left) {
            auto const self = weak.lock();
            if (!self || self->stopped)
                return;
            auto const at = self->clients.find(left.session);
            if (at == self->clients.end() || at->second->state != State::playing)
                return;
            auto const c = at->second;
            self->log.info("{} leaves the world: {}", c->session.account, link::to_string(left.reason));
            if (left.reason == msg::WorldLeftReason::kicked)
                return self->drop(c);
            self->back_to_its_characters(c, left.reason == msg::WorldLeftReason::logout);
        });
    }

    // The link to the map fell: it writes the characters it can, and nobody is in its worlds any more.
    void out_of_the_world()
    {
        auto const all = clients;
        for (auto const& one : all)
            if (one.second->state == State::playing)
                back_to_its_characters(one.second);
    }

    // This packet alone brings a client out of the world, whether it asked for it (`quit`) or not.
    void back_to_its_characters(ClientPtr const& c, bool quit = false)
    {
        c->state = State::screen;
        not_among_the_people(*c, quit);
        c->character = 0;
        c->active = Clock::now();
        VersionOf const scope{*c->version};
        send(c, Opcode::SMSG_LOGOUT_COMPLETE, {});
    }

    void not_among_the_people(Client& c, bool quit = false) const
    {
        auto const epoch = std::exchange(c.epoch, 0);
        if (social)
            social->goes(c.id, epoch, quit);
    }

    void leave_world(ClientPtr const& c)
    {
        ++c->entries;
        not_among_the_people(*c);
        if (map)
            if (auto const to = map->connection())
                (void)to->notify(msg::WorldLeave{.session = c->id});
    }

    void to_world(ClientPtr const& c, std::uint16_t number, std::span<const std::uint8_t> body)
    {
        auto const to = map->connection();
        if (!to)
            return; // it is about to be told
        // Lost, what it did would not be what it sees: the link starts again, and everyone with it.
        if (auto const sent = to->notify(msg::ClientPacket{.session = c->id, .number = number, .body = {body.begin(), body.end()}}); !sent)
        {
            log.warning("the map does not take the packets of the players any more: {}", sent.error().message);
            to->close();
        }
    }

    // Asked again until it is in, or too late: the world it was in may still be writing it.
    void enter_world(ClientPtr const& c)
    {
        if (c->state != State::entering)
            return;
        auto const its = ++c->entries;
        auto const again = [this, c] {
            if (Clock::now() < c->enter_until)
                return after(c->timer, options.times.again, [c](Impl& self) { self.enter_world(c); });
            log.warning("{}: character {} cannot enter the world now", c->session.account, c->character);
            refuse_entry(c, LoginFailure::no_world);
        };
        auto const world = map ? map->connection() : nullptr;
        if (!login_link || !world)
            return again();
        login_link->request(msg::EnterWorld{.session = c->id, .character = c->character},
            [weak = weak_from_this(), c, its, again](cm::expected<msg::WorldEntry, link::Error> const& given) {
                auto const self = weak.lock();
                if (!self || self->stopped || c->state != State::entering || c->entries != its)
                    return; // given all the same: whoever wants it next takes it back
                if (!given)
                    return again();
                switch (given->result)
                {
                case msg::EntryResult::ok: return self->enter_map(c, given->epoch, again);
                case msg::EntryResult::busy:
                case msg::EntryResult::unavailable:
                case msg::EntryResult::no_session: // it is told of it again, just started
                case msg::EntryResult::no_host: return again();
                case msg::EntryResult::not_found:
                case msg::EntryResult::not_yours:
                case msg::EntryResult::deleted: return self->refuse_entry(c, LoginFailure::no_character);
                case msg::EntryResult::quarantined: return self->refuse_entry(c, LoginFailure::failed);
                }
            },
            options.times.request);
    }

    void enter_map(ClientPtr const& c, std::uint64_t epoch, std::function<void()> const& again)
    {
        auto const world = map ? map->connection() : nullptr;
        if (!world)
            return again();
        c->epoch = epoch;
        world->request(msg::WorldEnter{.session = c->id, .realm = c->realm.realm, .character = c->character, .epoch = epoch, .account = c->account.now(), .account_name = c->session.account},
            [weak = weak_from_this(), c, its = c->entries, again](cm::expected<msg::WorldEntered, link::Error> const& entered) {
                auto const self = weak.lock();
                if (!self || self->stopped || c->state != State::entering || c->entries != its)
                    return; // the map was told that it left
                if (!entered || entered->result != msg::WorldEnterResult::ok)
                    return again();
                c->state = State::playing;
                c->created = false;
                c->settled = false;
                c->greeted = false;
                c->tickets.reset(); // of its last time there
                self->log.info("{} is in the world of {}", c->session.account, c->realm.name);
                VersionOf const scope{*c->version};
                if (self->social)
                {
                    self->social->is_in(c->id);
                    for (auto const guild : std::exchange(c->guilds_asked, {}))
                    {
                        bytes::Writer number{4};
                        number.u32(guild);
                        (void)self->social->take(c->id, client::wire(Opcode::CMSG_GUILD_QUERY).value(), std::move(number).take());
                    }
                }
                self->process(c); // what it said meanwhile
            },
            options.times.request);
    }

    void refuse_entry(ClientPtr const& c, LoginFailure why)
    {
        leave_world(c); // it may be let in too late
        c->state = State::screen;
        c->character = 0;
        VersionOf const scope{*c->version};
        send(c, Opcode::SMSG_CHARACTER_LOGIN_FAILED, std::array{static_cast<std::uint8_t>(why)});
        process(c);
    }

    void on_enter(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const guid = client::read_player_login(body);
        if (!guid)
            return drop(c);
        auto const known = *guid <= link::limits::max_character ? c->known.find(static_cast<std::uint32_t>(*guid)) : c->known.end();
        std::optional<LoginFailure> why;
        if (known == c->known.end())
            why = LoginFailure::no_character;
        else if (known->second || (c->write && c->write->character() == known->first))
            why = LoginFailure::failed; // to be renamed first; or its new name, its deletion, not known yet
        else if (auto const world = worlds.find(c->realm.realm); world == worlds.end()) // no map ever came
            why = LoginFailure::no_world;
        if (why)
            return send(c, Opcode::SMSG_CHARACTER_LOGIN_FAILED, std::array{static_cast<std::uint8_t>(*why)});
        c->state = State::entering;
        c->character = known->first;
        c->enter_until = Clock::now() + options.times.screen;
        if (social)
            social->comes(c->id, *c->version, c->realm.realm, c->character, c->account.now());
        // What its client keeps here first: it is told of it as it arrives.
        data_of(c).load(c->character, std::min(options.times.settings, options.times.screen / 2), [weak = weak_from_this(), it = std::weak_ptr{c}] {
            auto const self = weak.lock();
            if (auto const to = it.lock(); self && to && !self->stopped)
                self->enter_world(to);
        });
    }

    // The guild of one of its characters, for the colours of a tabard. The social service answers who plays: it is asked then, for the client
    // does not ask twice, and would have no name for that guild in the world either.
    void on_guild_asked(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const guild = client::read_guild_query(body);
        if (guild && *guild != 0 && c->guilds_asked.size() < client::max_char_enum)
            c->guilds_asked.insert(*guild);
    }

    void on_realm_split(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        if (auto const asked = client::read_realm_split(body))
            send(c, Opcode::SMSG_REALM_SPLIT, client::write_realm_split(*asked));
    }

    // --- What its client keeps here (ClientData.h) ---

    ClientData& data_of(ClientPtr const& c)
    {
        if (c->data)
            return *c->data;
        auto const weak = weak_from_this();
        ClientData::Hooks hooks;
        hooks.store = [weak] {
            auto const self = weak.lock();
            return self ? self->store->connection() : nullptr;
        };
        hooks.next_key = [weak] {
            auto const self = weak.lock();
            return self ? self->keys.next() : 1;
        };
        hooks.send = [weak, it = std::weak_ptr{c}](Opcode opcode, std::span<const std::uint8_t> body) {
            auto const self = weak.lock();
            if (auto const to = it.lock(); self && to && (to->state == State::playing || (to->state == State::screen && to->version == Expansion::wotlk)))
                self->send(to, opcode, body);
        };
        hooks.late = [weak, it = std::weak_ptr{c}](ClientData::Late what) {
            auto const self = weak.lock();
            if (auto const to = it.lock(); self && to && !self->stopped)
                self->settle_late(to, what);
        };
        hooks.warn = [weak, name = c->session.account](std::string const& line) {
            if (auto const self = weak.lock())
                self->log.warning("{}: {}", name, line);
        };
        hooks.request_timeout = options.times.request;
        hooks.again = options.times.again;
        c->data = std::make_shared<ClientData>(io.get_executor(), *c->version, c->id, c->account.fact.account, std::move(hooks));
        return *c->data;
    }

    // What a client keeps here does not name its realm: the store learns it from the list of its characters. Just started, it knows that
    // of nobody.
    void store_is_there(std::shared_ptr<link::Connection> const& connection)
    {
        auto const all = clients;
        for (auto const& one : all)
            say_its_realm(one.second);
        connection->on<msg::TicketAlert>([weak = weak_from_this()](msg::TicketAlert const& alert) {
            if (auto const self = weak.lock(); self && !self->stopped)
                self->ticket_changed(alert);
        });
    }

    void ticket_changed(msg::TicketAlert const& alert)
    {
        auto const at = std::ranges::find_if(clients, [&](auto const& one) {
            return one.second->state == State::playing && one.second->character == alert.author && one.second->realm.realm == alert.realm;
        });
        if (at == clients.end())
            return; // it will ask
        auto const c = at->second;
        VersionOf const scope{*c->version};
        tickets_of(c).changed(alert.change);
    }

    void say_its_realm(ClientPtr const& c)
    {
        auto const to = store->connection();
        if (!to || !c->has_session())
            return;
        to->request(
            msg::CharacterList{.session = c->id, .realm = c->realm.realm, .account = c->account.fact.account},
            [weak = weak_from_this(), c](cm::expected<msg::CharacterListReply, link::Error> const& answer) {
                // Refused: the login service did not tell it of the sessions yet.
                if (auto const self = weak.lock(); self && !self->stopped && !answer && c->has_session())
                    self->after(c->realm_timer, self->options.times.again, [c](Impl& later) { later.say_its_realm(c); });
            },
            options.times.request);
    }

    // Once for each entry: not when it goes to another map. As it is now: the one its realm had when it connected may be old.
    void say_motd(ClientPtr const& c)
    {
        c->greeted = true;
        auto const realm = std::ranges::find(realms.realms, c->realm.realm, &msg::RelayRealm::realm);
        if (realm == realms.realms.end())
            return;
        for (auto const& packet : motd_packets(realm->motd))
            send(c, packet.opcode, packet.body);
    }

    // The map says when its client hears of what it keeps, and of which slots; the relay says what. The tutorials come behind: their place
    // is there, after the client knows its world and before it sees itself.
    void settle(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        std::uint32_t slots = client::account_slots_mask | client::character_slots_mask;
        if (client::since(Expansion::wotlk))
        {
            auto const told = client::read_account_data_slot_times(body);
            if (!told)
                return log.error("{}", told.error());
            slots = told->slots;
        }
        auto& data = data_of(c);
        if (data.known())
            tell_times(c, slots);
        if ((slots & client::character_slots_mask) == 0)
            return; // the account's come first in 3.3.5a, then its own
        c->settled = true;
        send(c, Opcode::SMSG_TUTORIAL_FLAGS, data.tutorial_flags());
    }

    void settle_late(ClientPtr const& c, ClientData::Late what)
    {
        VersionOf const scope{*c->version};
        if (c->state == State::screen)
        {
            if (what == ClientData::Late::settings && c->data->character() == 0)
                tell_times(c, client::account_slots_mask);
            return;
        }
        if (c->state != State::playing || !c->settled)
            return; // it hears of it in its time
        if (what == ClientData::Late::tutorials)
            return send(c, Opcode::SMSG_TUTORIAL_FLAGS, c->data->tutorial_flags());
        if (client::since(Expansion::wotlk))
            tell_times(c, client::account_slots_mask);
        tell_times(c, client::character_slots_told);
    }

    void tell_times(ClientPtr const& c, std::uint32_t slots)
    {
        if (auto const body = c->data->account_data_times(slots))
            send(c, Opcode::SMSG_ACCOUNT_DATA_TIMES, *body);
        else
            log.error("{}", body.error());
    }

    // 3.3.5a's client at its characters. Not answered before it is known: told that nothing is kept, it would send its own over it.
    void on_settings_wanted(ClientPtr const& c, std::span<const std::uint8_t> /*empty*/)
    {
        auto& data = data_of(c);
        if (data.character() == 0 && data.loading())
            return; // it is answered once
        data.load(0, options.times.settings, [weak = weak_from_this(), it = std::weak_ptr{c}] {
            auto const self = weak.lock();
            auto const to = it.lock();
            if (!self || !to || self->stopped || to->state != State::screen || !to->data->known())
                return;
            VersionOf const scope{*to->version};
            self->tell_times(to, client::account_slots_mask);
        });
    }

    void taken(ClientPtr const& c, cm::expected<void, std::string> const& done)
    {
        if (!done && !std::exchange(c->data_refused, true))
            log.info("{}: {}", c->session.account, done.error());
    }

    void on_settings(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        if (c->data || client::since(Expansion::wotlk)) // 3.3.5a's waits to hear that they came, at its characters too
            taken(c, data_of(c).on_update(body));
    }

    void on_settings_asked(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        if (c->data)
            taken(c, c->data->on_request(body));
    }

    void on_tutorial_flag(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        if (c->data)
            taken(c, c->data->on_tutorial_flag(body));
    }

    void on_tutorial_clear(ClientPtr const& c, std::span<const std::uint8_t> /*empty*/)
    {
        if (c->data)
            c->data->on_tutorial_clear();
    }

    void on_tutorial_reset(ClientPtr const& c, std::span<const std::uint8_t> /*empty*/)
    {
        if (c->data)
            c->data->on_tutorial_reset();
    }

    void on_ping(ClientPtr const& c, std::span<const std::uint8_t> body)
    {
        auto const ping = client::read_ping(body);
        if (!ping)
            return drop(c);
        auto const now = Clock::now();
        c->fast_pings = c->last_ping && now - *c->last_ping < fast_ping ? c->fast_pings + 1 : 0;
        c->last_ping = now;
        if (c->fast_pings > max_fast_pings)
        {
            log.info("{} is cut: it pings too fast", c->session.account);
            return drop(c);
        }
        send(c, Opcode::SMSG_PONG, client::write_pong(ping->sequence));
    }

    // --- Now and then ---

    void sweep()
    {
        auto const now = Clock::now();
        std::vector<ClientPtr> late;
        for (auto const& one : clients)
        {
            auto const& c = one.second;
            auto const& times = options.times;
            if ((c->state == State::proving && now - c->since > times.proof) || (c->state == State::leaving && now - c->since > times.proof) ||
                (c->has_session() && now - c->heard > times.silent) || (c->state == State::screen && now - c->active > times.idle))
                late.push_back(c);
        }
        for (auto const& c : late)
        {
            if (c->has_session())
                log.info("{} is cut: nothing done for too long", c->session.account);
            drop(c);
        }
        addresses.prune(now, limits);
        std::erase_if(creations, [now](auto const& one) { return now - one.second.at > std::chrono::minutes{max_creations}; });
        after(sweep_timer, options.times.sweep, [](Impl& self) { self.sweep(); });
    }

    [[nodiscard]] json::object status() const
    {
        std::map<std::uint8_t, std::int64_t> at_screen;
        std::map<std::uint8_t, std::int64_t> in_world;
        for (auto const& one : clients)
            if (one.second->state == State::screen)
                ++at_screen[one.second->realm.realm];
            else if (one.second->state == State::playing)
                ++in_world[one.second->realm.realm];
        json::array its_realms;
        std::int64_t players = 0;
        std::int64_t playing = 0;
        for (auto const& realm : realms.realms)
        {
            auto const door = doors.find(realm.realm);
            auto const count = at_screen[realm.realm];
            auto const inside = in_world[realm.realm];
            players += count;
            playing += inside;
            json::object row{{"realm", number(realm.realm)}, {"name", realm.name}, {"expansion", number(static_cast<int>(realm.expansion))},
                {"port", number(realm.port)}, {"served", door != doors.end() && door->second.empty()}, {"at_characters", count}, {"in_world", inside}};
            if (door != doors.end() && !door->second.empty())
                row["why_not"] = door->second;
            its_realms.push_back(std::move(row));
        }
        json::array not_created;
        for (auto const version : all_versions)
            if (auto const why = creation ? creation->why_not(version) : std::string{"the data of the client are being read"}; !why.empty())
                not_created.push_back(json::object{{"version", link::to_string(version)}, {"why_not", why}});
        auto const& packed = compressor.counters();
        return {{"login", login_link ? "connected" : "not connected"}, {"store", store->connection() ? "connected" : "not connected"},
            {"map", map && map->connection() ? "connected" : "not connected"}, {"social", social && social->connected() ? "connected" : "not connected"}, {"address", realms.address}, {"realms", std::move(its_realms)}, {"no_creation", std::move(not_created)},
            {"clients", json::object{{"open", number(clients.size())}, {"at_characters", players}, {"in_world", playing}, {"proving", number(unproven)},
                            {"max", number(realms.max_clients)}, {"accepted", number(accepted)}, {"sessions", number(opened)}, {"refused", number(refused)},
                            {"turned_away", number(turned_away)}}},
            {"compressed", json::object{{"packets", number(packed.packets)}, {"bytes_in", number(packed.bytes_in)}, {"bytes_out", number(packed.bytes_out)},
                               {"time_us", number(packed.time.count() / 1000)}, {"longest_us", number(packed.longest.count() / 1000)}}}};
    }
};

// NOLINTEND(bugprone-unchecked-optional-access)

Relay::Relay(std::shared_ptr<Impl> impl) : m_impl(std::move(impl)) {}

Relay::~Relay() // NOLINT(bugprone-exception-escape): a socket that cannot be closed is the end
{
    stop();
}

cm::expected<std::unique_ptr<Relay>, std::string> Relay::open(asio::io_context& io, cm::log::Log& log, RelayOptions options)
{
    auto impl = std::make_shared<Impl>(io, log, std::move(options));
    if (auto const opened = impl->open(); !opened)
        return cm::unexpected(opened.error());
    return std::unique_ptr<Relay>{new Relay(std::move(impl))};
}

void Relay::set_creation(std::shared_ptr<Creation const> creation)
{
    m_impl->creation = std::move(creation);
    m_impl->say_what_lacks();
}

void Relay::set_channels(std::shared_ptr<ChannelNames const> names)
{
    if (m_impl->social)
        m_impl->social->set_channels(std::move(names));
}

void Relay::set_zones(std::shared_ptr<AllZoneNames const> zones)
{
    if (m_impl->social)
        m_impl->social->set_zones(std::move(zones));
}

PacketLog& Relay::packets() noexcept
{
    return m_impl->packets;
}

json::object Relay::status() const
{
    return m_impl->status();
}

std::size_t Relay::clients() const noexcept
{
    return m_impl->clients.size();
}

void Relay::stop()
{
    m_impl->stop();
}

} // namespace cm::relay
