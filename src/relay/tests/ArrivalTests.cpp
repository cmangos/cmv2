// SPDX-License-Identifier: MIT
// Who comes into the world, and a social service that answers faster than the map: nothing of its may reach the client before its own
// character does. The service is made up, so that the order is chosen and not left to chance.
#include "relay/Social.h"

#include "game/client/Version.h"
#include "game/client/packets/People.h"

#include <cm/link/Connection.h>
#include <cm/link/PeerAuthority.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialPeople.h>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>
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
        BOOST_REQUIRE(m_link->notify(msg::ContactEvent{.to = {{.session = last, .character = her}}, .kind = msg::ContactEventKind::list, .result = {}, .name = {}, .contacts = {}}).has_value());
        BOOST_REQUIRE(runs_until([&] { return std::ranges::count(shown, last, &Shown::session) > before; }));
    }
    // One who plays already, told of whatever comes: what was said before is read by then.
    void someone_plays()
    {
        social->comes(last, Expansion::tbc, 1, her, {.account = 2});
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
    static constexpr std::uint32_t her = 98;

    std::shared_ptr<link::Listener> m_listener;
    std::shared_ptr<link::Connection> m_link;
};

msg::ContactEvent friends_of_anna(std::uint32_t character = her_character)
{
    msg::Contact friend_of_hers;
    friend_of_hers.guid = bella;
    friend_of_hers.name = "Bella";
    friend_of_hers.flags = msg::contact_flag::friend_;
    return {.to = {{.session = anna, .character = character}}, .kind = msg::ContactEventKind::list, .result = {}, .name = {}, .contacts = {friend_of_hers}};
}

msg::ChatEvent whisper(std::uint32_t character, std::string text)
{
    msg::ChatEvent out;
    out.to = {{.session = anna, .character = character}};
    out.type = msg::ChatEventType::whisper;
    out.sender.guid = 50;
    out.sender.name = "Carl";
    out.text = std::move(text);
    return out;
}

// Which of these words its client was sent, in their order.
std::vector<std::string> read_by_anna(Service const& service, std::vector<std::string> const& words)
{
    std::vector<std::string> out;
    for (auto const& one : service.to_anna())
        for (auto const& word : words)
            if (std::ranges::contains_subrange(one.body, word))
                out.push_back(word);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(who_comes_in)

// Who whispers is told that it was heard, as soon as the social service knows who comes in: it must be, however late its map is.
BOOST_AUTO_TEST_CASE(a_line_said_to_who_comes_in_is_read)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            Service service;
            service.someone_plays();
            auto& social = *service.social;
            social.comes(anna, version, 1, her_character, {.account = 1});
            service.says(whisper(her_character, "early"));
            social.is_in(anna);
            service.says(whisper(her_character, "sooner"));
            BOOST_TEST(service.to_anna().empty());
            social.is_shown(anna);
            service.says(whisper(her_character, "later"));
            std::vector<std::string> const all{"early", "sooner", "later"};
            BOOST_TEST(read_by_anna(service, all) == all, boost::test_tools::per_element());
        }
}

// Back to the list of the characters, then in with another one: what was said to the first is not for the second.
BOOST_AUTO_TEST_CASE(a_line_said_to_the_one_before_is_read_by_nobody)
{
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::tbc, 1, her_character, {.account = 1});
    social.is_in(anna);
    social.is_shown(anna);
    social.goes(anna, 1);
    social.comes(anna, Expansion::tbc, 1, bella, {.account = 1});
    service.says(whisper(her_character, "secret"));
    social.is_in(anna);
    social.is_shown(anna);
    service.says(whisper(her_character, "secret"));
    service.says(whisper(bella, "hello"));
    std::vector<std::string> const hello{"hello"};
    BOOST_TEST(read_by_anna(service, {"secret", "hello"}) == hello, boost::test_tools::per_element());
}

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

// Whatever the social service says goes the same way: held for who comes in, and for nobody but the one it names.
BOOST_AUTO_TEST_CASE(all_that_it_says_names_its_character)
{
    auto const all = [](std::uint32_t character, auto const& say) {
        std::vector<msg::Recipient> const to{{.session = anna, .character = character}};
        say(whisper(character, "a line"));
        msg::AddonEvent addon;
        addon.to = to;
        addon.sender.guid = 50;
        addon.sender.name = "Carl";
        addon.text = {'X', '\t', 'y'};
        say(addon);
        msg::SystemEvent system;
        system.to = to;
        system.name = "Nobody";
        say(system);
        msg::ChannelEvent channel;
        channel.to = to;
        channel.kind = msg::ChannelEventKind::you_joined;
        channel.channel.name = "tea";
        say(channel);
        msg::ChatEvent line = whisper(character, "in a channel");
        line.type = msg::ChatEventType::channel;
        line.channel.name = "tea";
        say(line);
        msg::GuildEvent guild;
        guild.to = to;
        guild.kind = msg::GuildEventKind::motd;
        guild.text = "Tea at five";
        say(guild);
        msg::GroupEvent group;
        group.to = to;
        group.verb = msg::GroupVerb::invite;
        group.name = "Nobody";
        group.code = msg::GroupCode::unavailable;
        say(group);
        msg::DungeonEvent dungeon;
        dungeon.to = to;
        dungeon.kind = msg::DungeonEventKind::notice;
        say(dungeon);
        msg::CalendarEvent calendar;
        calendar.to = to;
        calendar.news.kind = msg::CalendarNewsKind::error;
        calendar.news.error = msg::CalendarError::internal;
        say(calendar);
        msg::WhoResult who;
        who.to = to;
        say(who);
        msg::WhoisResult whois;
        whois.to = to;
        whois.name = "Nobody";
        say(whois);
        msg::AnnounceEvent announce;
        announce.to = to;
        announce.text = "A restart";
        say(announce);
    };
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::wotlk, 1, bella, {.account = 1});
    // For the one before: nothing, at any time.
    all(her_character, [&](auto const& event) { service.says(event); });
    social.is_in(anna);
    all(her_character, [&](auto const& event) { service.says(event); });
    social.is_shown(anna);
    all(her_character, [&](auto const& event) { service.says(event); });
    BOOST_TEST(service.to_anna().empty());
    // For itself: each of them at once, once it is there.
    std::vector<Shown> in_the_world;
    all(bella, [&](auto const& event) {
        auto const before = service.to_anna().size();
        service.says(event);
        BOOST_TEST_CONTEXT("event 0x" << std::hex << static_cast<unsigned>(event.opcode))
            BOOST_TEST(service.to_anna().size() > before);
    });
    in_the_world = service.to_anna();
    // The same, all of it, in the same order, when it was said before.
    social.goes(anna, 1);
    social.comes(anna, Expansion::wotlk, 1, bella, {.account = 1});
    all(bella, [&](auto const& event) { service.says(event); });
    BOOST_TEST(service.to_anna().size() == in_the_world.size());
    social.is_in(anna);
    social.is_shown(anna);
    auto const told = service.to_anna();
    BOOST_REQUIRE(told.size() == 2 * in_the_world.size());
    for (std::size_t i = 0; i < in_the_world.size(); ++i)
        BOOST_TEST((told[in_the_world.size() + i].opcode == in_the_world[i].opcode));
}

// A guild that talks a lot while a map is slow: what is told only once still has its place.
BOOST_AUTO_TEST_CASE(talk_does_not_take_the_place_of_the_friends)
{
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::tbc, 1, her_character, {.account = 1});
    social.is_in(anna);
    for (int i = 0; i < 150; ++i)
        service.says(whisper(her_character, "blah"));
    service.says(friends_of_anna());
    social.is_shown(anna);
    auto const told = service.to_anna();
    BOOST_REQUIRE(told.size() == 51u);
    BOOST_TEST((told.back().opcode == Opcode::SMSG_CONTACT_LIST));
}

// In the order they were said, whoever said them: a friend that came in meanwhile, its group, the message of the day of its guild.
BOOST_AUTO_TEST_CASE(all_of_it_waits_in_its_order)
{
    Service service;
    service.someone_plays();
    auto& social = *service.social;
    social.comes(anna, Expansion::wotlk, 1, her_character, {.account = 1});
    msg::GuildEvent day;
    day.to = {{.session = anna, .character = her_character}};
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
    service.says(friends_of_anna());
    BOOST_TEST(service.to_anna().empty());
    service.says(friends_of_anna(her_character + 100)); // its own
    BOOST_TEST(service.to_anna().size() == 1u);
}

BOOST_AUTO_TEST_SUITE_END()
