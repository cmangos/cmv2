// SPDX-License-Identifier: MIT
// Who comes into the world, and a social service that answers faster than the map: nothing of its may reach the client before its own
// character does. The service is made up, so that the order is chosen and not left to chance.
#include "relay/Social.h"

#include "game/client/Version.h"
#include "game/client/packets/People.h"

#include <cm/link/Connection.h>
#include <cm/link/PeerAuthority.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialPeople.h>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

using namespace cm;
using namespace std::chrono_literals;
namespace asio = boost::asio;
namespace msg = link::msg;
using client::Opcode;
using client::VersionOf;
using link::Expansion;

namespace
{

constexpr std::uint64_t anna = 7;
constexpr std::uint32_t her_character = 11;
constexpr std::uint32_t bella = 12;

struct Shown
{
    std::uint64_t session = 0;
    Opcode opcode{};
    std::vector<std::uint8_t> body;
};

// The relay's side of the link, and a social service that says what the test wants, all on one thread.
class Service
{
    asio::io_context m_io{1}; // these two before all that uses them, to the end
    cm::log::Log m_log;

public:
    Service()
    {
        auto const centre = link::KeyPair::generate().value();
        auto const relay = link::KeyPair::generate().value();
        auto authority = std::make_shared<link::PeerAuthority>();
        authority->pin_centre(relay.fingerprint(), link::PeerRole::relay, 1, "relay");
        link::ServerOptions server;
        server.name = "social";
        server.role = link::PeerRole::social;
        server.software = "test";
        server.transport = link::Transport::network;
        m_listener = link::Listener::listen(m_io.get_executor(), link::make_tls_context(centre).value(), {asio::ip::address_v4::loopback(), 0},
            std::move(authority), std::move(server), [this](std::shared_ptr<link::Connection> connection) {
                m_link = std::move(connection);
                m_link->on<msg::SocialPlayers>([](msg::SocialPlayers const&) {});
                m_link->on<msg::SocialPlayerGone>([](msg::SocialPlayerGone const&) {});
                m_link->on<msg::ContactCommand>([this](msg::ContactCommand const& command) { asked.push_back(command); });
            }).value();
        link::Reconnector::Options wanted;
        wanted.client.host = "127.0.0.1";
        wanted.client.port = m_listener->local_endpoint().port();
        wanted.client.server_key = centre.fingerprint();
        wanted.client.name = "relay";
        wanted.client.software = "test";
        wanted.client.server_role = link::PeerRole::social;
        wanted.client.role = link::PeerRole::relay;
        wanted.client.transport = link::Transport::network;
        social = std::make_unique<relay::Social>(m_io, m_log, link::make_tls_context(relay).value(), std::move(wanted),
            [this](std::uint64_t session, Opcode opcode, std::span<const std::uint8_t> body) { shown.push_back({session, opcode, {body.begin(), body.end()}}); });
        BOOST_REQUIRE(runs_until([this] { return m_link && social->connected(); }));
    }
    ~Service()
    {
        social->stop();
        m_listener->stop();
        m_link->close();
        m_io.run_for(50ms);
    }
    Service(Service const&) = delete;
    Service& operator=(Service const&) = delete;

    bool runs_until(std::function<bool()> const& condition)
    {
        auto const until = std::chrono::steady_clock::now() + 20s;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() >= until)
                return false;
            m_io.restart();
            m_io.run_for(5ms);
        }
        return true;
    }
    // Said, and heard by the relay: an answer to a question asked behind it on the same link comes once it was read.
    template <class M>
    void says(M const& message)
    {
        BOOST_REQUIRE(m_link->notify(message).has_value());
        auto const before = std::ranges::count(shown, last, &Shown::session);
        BOOST_REQUIRE(m_link->notify(msg::ContactEvent{.sessions = {last}, .kind = msg::ContactEventKind::list, .result = {}, .name = {}, .contacts = {}}).has_value());
        BOOST_REQUIRE(runs_until([&] { return std::ranges::count(shown, last, &Shown::session) > before; }));
    }
    // One who plays already, told of whatever comes: what was said before is read by then.
    void someone_plays()
    {
        social->comes(last, Expansion::tbc, 1, 99, {.account = 2});
        social->is_in(last);
        social->is_shown(last);
    }
    [[nodiscard]] std::vector<Shown> to_anna() const
    {
        std::vector<Shown> out;
        std::ranges::copy_if(shown, std::back_inserter(out), [](Shown const& one) { return one.session == anna; });
        return out;
    }

    std::vector<msg::ContactCommand> asked;
    std::vector<Shown> shown;
    std::unique_ptr<relay::Social> social;

private:
    static constexpr std::uint64_t last = 99;

    std::shared_ptr<link::Listener> m_listener;
    std::shared_ptr<link::Connection> m_link;
};

msg::ContactEvent friends_of_anna()
{
    msg::Contact friend_of_hers;
    friend_of_hers.guid = bella;
    friend_of_hers.name = "Bella";
    friend_of_hers.flags = msg::contact_flag::friend_;
    return {.sessions = {anna}, .kind = msg::ContactEventKind::list, .result = {}, .name = {}, .contacts = {friend_of_hers}};
}

} // namespace

BOOST_AUTO_TEST_SUITE(who_comes_in)

// The map tells its client that it has no friends just before its own character, on another link: given before, its list would be
// wiped, and nobody would give it again.
BOOST_AUTO_TEST_CASE(its_friends_wait_for_its_own_character)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            Service service;
            service.someone_plays();
            auto& social = *service.social;
            social.comes(anna, version, 1, her_character, {.account = 1});
            social.is_in(anna);
            BOOST_REQUIRE(service.runs_until([&] { return std::ranges::contains(service.asked, anna, &msg::ContactCommand::session); }));
            service.says(friends_of_anna());
            BOOST_TEST(service.to_anna().empty());

            social.is_shown(anna);
            auto told = service.to_anna();
            VersionOf const scope{version};
            if (version == Expansion::classic)
            {
                BOOST_REQUIRE(told.size() == 2u);
                BOOST_TEST((told[0].opcode == Opcode::SMSG_FRIEND_LIST));
                BOOST_TEST(static_cast<int>(told[0].body.at(0)) == 1); // one friend
                BOOST_TEST((told[1].opcode == Opcode::SMSG_IGNORE_LIST));
            }
            else
            {
                BOOST_REQUIRE(told.size() == 1u);
                BOOST_TEST((told[0].opcode == Opcode::SMSG_CONTACT_LIST));
                auto const list = client::read_contact_list(told[0].body).value();
                BOOST_TEST(list.lists == client::contact_lists::all);
                BOOST_REQUIRE(list.lines.size() == 1u);
                BOOST_TEST(list.lines[0].guid == bella);
            }

            // In the world, at once; and never twice.
            social.is_shown(anna);
            BOOST_TEST(service.to_anna().size() == told.size());
            service.says(friends_of_anna());
            BOOST_TEST(service.to_anna().size() == 2 * told.size());
        }
}

// In the order they were said, whoever said them: a friend that came in meanwhile, its group, the message of the day of its guild.
BOOST_AUTO_TEST_CASE(all_of_it_waits_in_its_order)
{
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::wotlk, 1, her_character, {.account = 1});
    msg::GuildEvent day;
    day.sessions = {anna};
    day.kind = msg::GuildEventKind::motd;
    day.text = "Tea at five";
    service.says(day); // before its map has said that it is in
    social.is_in(anna);
    service.says(friends_of_anna());
    auto comes_in = friends_of_anna();
    comes_in.kind = msg::ContactEventKind::status;
    comes_in.contacts[0].online = true;
    service.says(comes_in);
    BOOST_TEST(service.to_anna().empty());
    social.is_shown(anna);
    auto const told = service.to_anna();
    BOOST_REQUIRE(told.size() == 3u);
    BOOST_TEST((told[0].opcode == Opcode::SMSG_GUILD_EVENT));
    BOOST_TEST((told[1].opcode == Opcode::SMSG_CONTACT_LIST));
    BOOST_TEST((told[2].opcode == Opcode::SMSG_FRIEND_STATUS));
}

// What waited for one that went away is not for the next that comes with the same client.
BOOST_AUTO_TEST_CASE(what_waited_goes_with_it)
{
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::tbc, 1, her_character, {.account = 1});
    social.is_in(anna);
    service.says(friends_of_anna());
    social.goes(anna, 1);
    social.is_shown(anna);
    social.comes(anna, Expansion::tbc, 1, her_character + 100, {.account = 1});
    service.says(friends_of_anna()); // late: that of the one before
    social.is_in(anna);
    social.is_shown(anna);
    BOOST_TEST(service.to_anna().empty());
    service.says(friends_of_anna()); // its own
    BOOST_TEST(service.to_anna().size() == 1u);
}

BOOST_AUTO_TEST_SUITE_END()
