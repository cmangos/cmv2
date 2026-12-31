// SPDX-License-Identifier: MIT
// The bench of the relay (real login and store services, on real files, and clients that speak as the real ones), with a map.
#pragma once

#include "map/Map.h"
#include "map/Players.h"
#include "relay/tests/Bench.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Movement.h"

namespace cm::map::test
{

using namespace relay::test;
using client::MovementInfo;

inline link::KeyPair const& map_key()
{
    static link::KeyPair const key = link::KeyPair::generate().value();
    return key;
}

inline Bench::Wanted with_map(Bench::Wanted wanted)
{
    wanted.map = map_key().fingerprint();
    return wanted;
}

class PlayBench : public Bench
{
public:
    struct Rules
    {
        std::chrono::milliseconds saves{30'000};
        std::chrono::milliseconds logout{300};
        std::chrono::milliseconds loading{120'000};
        std::chrono::milliseconds turn{20};
        bool items = false; // the cards of a few of them, and what a human warrior begins with
        bool taxis = false; // three nodes in a row from where they begin, 600 yards from each to the next, and free
        bool ships = false; // one, that goes back and forth over the head of those who begin
    };

    PlayBench() : PlayBench(Rules{}) {}
    explicit PlayBench(Rules rules, Bench::Wanted wanted = {})
        : Bench(with_map(wanted)), m_rules(rules), m_social(wanted.social), m_names(std::move(wanted.names))
    {
        m_to_store = std::make_unique<link::test::FaultProxy>(m_between, boost::asio::ip::tcp::endpoint{boost::asio::ip::address_v4::loopback(), store_link()});
        m_between_thread = std::thread{[this] {
            auto const work = boost::asio::make_work_guard(m_between);
            m_between.run();
        }};
        start_map();
        wait_for_worlds();
    }
    ~PlayBench()
    {
        for (auto& one : m_players)
            one->leave();
        stop_map();
        boost::asio::post(m_between, [this] {
            m_to_store.reset();
            m_between.stop();
        });
        m_between_thread.join();
    }

    void start_map()
    {
        m_io = std::make_unique<boost::asio::io_context>(1);
        MapOptions options;
        options.login = {"127.0.0.1", login_link()};
        options.key = map_key();
        options.server_key = centre_key();
        options.relay = relay_key();
        options.store.port = m_to_store->port();
        options.store.centre_key = centre_key().fingerprint();
        options.store.transport = link::Transport::network;
        options.store.every = m_rules.saves;
        options.turn = m_rules.turn;
        options.rules.loading = m_rules.loading;
        options.social.port = m_social;
        auto tables = std::make_shared<Tables>();
        for (auto const version : versions)
            if (auto const* const its = m_names ? &m_names->at(static_cast<std::size_t>(version)) : nullptr; its != nullptr && *its)
                tables->set_channels(version, **its);
        if (m_rules.items)
            for (auto const version : versions)
            {
                tables->set_item_cards(version, gamedata::ItemCards::parse("25\tA sword\t\titem_class=2 item_subclass=7 display_id=1542 inventory_type=21 max_durability=20\n"
                                                                           "38\tA shirt\t\titem_class=4 display_id=9891 inventory_type=4\n"
                                                                           "117\tJerky\t\tstackable=20 spell_1=433 spell_category_1=11\n").value());
                gamedata::CharStartOutfit outfit{.id = 1, .race = 1, .class_id = 1, .sex = maria("").gender};
                std::ranges::copy(std::array{38, 25, 117}, outfit.items.begin());
                tables->set_outfits(version, gamedata::Table{std::vector{outfit}});
            }
        if (m_rules.taxis)
            for (auto const version : versions)
                tables->set_flights(version, three_nodes());
        if (m_rules.ships)
            for (auto const version : versions)
                tables->set_transports(version, one_way());
        ok("rule.set", {{"name", "logout.time"}, {"value", std::format("{}", static_cast<double>(m_rules.logout.count()) / 1000)}});
        auto opened = Map::open(*m_io, its_log(), std::move(tables), std::move(options));
        BOOST_REQUIRE_MESSAGE(opened, (opened ? "" : opened.error()));
        m_map = std::move(*opened);
        m_thread = std::thread{[this] { m_io->run(); }};
    }
    void stop_map()
    {
        if (!m_map)
            return;
        boost::asio::post(*m_io, [this] { m_map->stop(10s, [] {}); });
        m_thread.join();
        m_map.reset();
    }
    // As if it was killed: nothing more is written.
    void kill_map()
    {
        m_io->stop();
        m_thread.join();
        m_map.reset();
        m_io.reset();
    }
    // Between the map and the store: what the store answers is held back; the link is cut.
    void hold_the_store(bool on)
    {
        boost::asio::post(m_between, [this, on] { m_to_store->freeze(link::test::FaultProxy::Direction::to_client, on); });
    }
    void cut_the_store()
    {
        boost::asio::post(m_between, [this] { m_to_store->cut_all(); });
    }
    void wait_for_worlds(std::size_t count = 3)
    {
        BOOST_REQUIRE_MESSAGE(eventually([&] {
            auto const status = relay_status();
            return worlds() == count && status.at("map").as_string() == "connected";
        }), "the worlds are not there: " << log());
    }
    // Those the login service can put a player in.
    std::size_t worlds() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(realms(), [](json::value const& one) { return one.as_object().contains("in_world"); }));
    }

    static std::string account_of(Expansion version, std::string const& name) { return name + std::to_string(realm_of(version)); }
    // Its character, made, and in the world.
    Player& in_world(Expansion version, std::string const& name, std::uint8_t class_id = 1)
    {
        auto one = maria(name);
        one.class_id = class_id;
        auto& player = *m_players.emplace_back(std::make_unique<Player>(at_screen(version, account_of(version, name))));
        BOOST_REQUIRE((player.create(one) == ResponseCode::CHAR_CREATE_SUCCESS));
        enter(player);
        return player;
    }
    // The same, of a game master.
    Player& master_in_world(Expansion version, std::string const& name)
    {
        account(account_of(version, name), {{"gm", 2}});
        auto& player = *m_players.emplace_back(std::make_unique<Player>(this->player(version, account_of(version, name))));
        BOOST_REQUIRE((player.enter().code == ResponseCode::AUTH_OK));
        BOOST_REQUIRE((player.create(maria(name)) == ResponseCode::CHAR_CREATE_SUCCESS));
        enter(player);
        return player;
    }
    static void type(Player& player, std::string const& line)
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_MESSAGECHAT,
            client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = line}).value());
    }
    // With its first character. What it is told as its own creation.
    client::CreatedObject enter(Player& player)
    {
        auto const list = player.list();
        BOOST_REQUIRE((list && !list->empty()));
        auto const self = player.enter_world(list->front().guid);
        BOOST_REQUIRE_MESSAGE(self.has_value(), log());
        return *self;
    }
    static void move(Player& player, std::uint64_t guid, float x, std::uint32_t ms, Opcode opcode = Opcode::MSG_MOVE_HEARTBEAT, std::uint32_t flags = 0)
    {
        player.move(guid, {.x = x}, ms, opcode, flags);
    }
    static void log_out(Player& player)
    {
        player.send(Opcode::CMSG_LOGOUT_REQUEST);
        BOOST_REQUIRE(player.comes_out());
    }
    // A command of the map, on its thread.
    cm::admin::Result of_map(std::string_view name, json::object args = {})
    {
        cm::admin::Dispatcher dispatcher{"map", map_commands()};
        dispatcher.add("player.list", [this](cm::admin::Args const& given, cm::admin::Caller const&) { return m_map->players(given); });
        dispatcher.add("player.kick", [this](cm::admin::Args const& given, cm::admin::Caller const&) { return m_map->kick(given); });
        std::promise<cm::admin::Result> done;
        boost::asio::post(*m_io, [&] { done.set_value(dispatcher.dispatch({1, std::string{name}, std::move(args)}, {"test"})); });
        return done.get_future().get();
    }
    // As the store has it on its disk.
    json::object stored(Expansion version, std::string const& name) const
    {
        return ok("char.show", {{"realm", realm_of(version)}, {"character", name}}).as_object();
    }

    std::uint64_t guid(Expansion version, std::string const& name) const { return static_cast<std::uint64_t>(stored(version, name).at("id").as_int64()); }

    static constexpr float start_x = Player::Where{}.x;
    static constexpr float start_y = Player::Where{}.y;
    static constexpr float start_z = Player::Where{}.z;

    static constexpr std::uint32_t mehley = 176231; // the ship: one of the original game, by a way invented here
    static constexpr float keel = start_z + 10;
    static std::uint64_t ship(Expansion version) { return std::uint64_t{client::transport_guid_high(version, true)} << 48U | mehley; }

private:
    static gamedata::Transports one_way()
    {
        std::vector<movement::ShipNode> nodes;
        for (float const x : {-50.0F, 0.0F, 50.0F, 100.0F, 150.0F})
            nodes.push_back({.map = 0, .at = {start_x + x, start_y, keel}});
        return gamedata::Transports{{{292, std::move(nodes)}}};
    }
    static gamedata::Flights three_nodes()
    {
        constexpr std::uint32_t gryphon = 541;
        auto const at = [](float x, float z) { return movement::Point{start_x + x, start_y, start_z + z}; };
        auto const path = [&](std::uint32_t id, std::uint32_t from, std::uint32_t to, float x) {
            return gamedata::FlightPath{.id = id, .from = from, .to = to, .price = 0, .points = {{0, at(x, 5)}, {0, at(x + 100, 60)}, {0, at(x + 500, 60)}, {0, at(x + 600, 1)}}};
        };
        return gamedata::Flights{{{2, 0, at(0, 0), 0, gryphon}, {4, 0, at(600, 0), 0, gryphon}, {12, 0, at(1200, 0), 0, gryphon}}, {path(20'001, 2, 4, 0), path(20'002, 4, 12, 600)}};
    }

    Rules m_rules;
    std::uint16_t m_social = 0;
    std::shared_ptr<relay::ChannelNames const> m_names;
    boost::asio::io_context m_between{1};
    std::unique_ptr<link::test::FaultProxy> m_to_store;
    std::thread m_between_thread;
    std::unique_ptr<boost::asio::io_context> m_io;
    std::unique_ptr<Map> m_map;
    std::thread m_thread;
    std::vector<std::unique_ptr<Player>> m_players;
};

} // namespace cm::map::test
