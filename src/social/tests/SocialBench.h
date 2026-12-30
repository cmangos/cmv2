// SPDX-License-Identifier: MIT
// Every service there is, real, each on its thread, and clients that speak as the real ones: the bench of the map, with the social service.
#pragma once

#include "map/tests/PlayBench.h"
#include "social/server/Social.h"

#include "game/client/Languages.h"
#include "game/client/packets/Channel.h"
#include "game/client/packets/Group.h"
#include "game/client/packets/Guild.h"
#include <cm/bytes/Writer.h>
#include "game/client/packets/People.h"

#include <future>

namespace cm::map::test
{

namespace msg = link::msg;
using client::ChannelNotice;
using client::ChatType;
using client::FriendResult;

inline constexpr std::uint32_t elwynn = 12; // where the humans begin
inline constexpr std::uint32_t westfall = 40;
inline constexpr std::uint32_t stormwind = 1519;
inline constexpr std::uint32_t city = 3459;

inline link::KeyPair const& social_key()
{
    static link::KeyPair const key = link::KeyPair::generate().value();
    return key;
}

inline std::shared_ptr<relay::ChannelNames const> channel_names()
{
    auto out = std::make_shared<relay::ChannelNames>();
    for (auto const version : versions)
        out->at(static_cast<std::size_t>(version)) = gamedata::GameChannels::of(version, {{1, 0x3}, {2, 0x3B}},
            {{elwynn, 0, true}, {westfall, 0, true}, {stormwind, 0x108, true}, {city, 0x200, true}},
            {{"enUS", {{1, "General - %s"}, {2, "Trade - %s"}}, {{1, "General"}, {2, "Trade"}},
                {{elwynn, "Elwynn Forest"}, {westfall, "Westfall"}, {stormwind, "Stormwind City"}, {city, "City"}}},
                {"frFR", {{1, "Général - %s"}, {2, "Commerce - %s"}}, {}, {{elwynn, "Forêt d'Elwynn"}, {westfall, "Marche de l'Ouest"}}}}).value();
    return out;
}

inline std::shared_ptr<relay::AllZoneNames const> zone_names()
{
    auto out = std::make_shared<relay::AllZoneNames>();
    for (auto const version : versions)
        out->at(static_cast<std::size_t>(version)) = relay::ZoneNames{{{{elwynn, "Elwynn Forest"}, {westfall, "Westfall"}, {stormwind, "Stormwind City"}},
            {{elwynn, "Forêt d'Elwynn"}, {westfall, "Marche de l'Ouest"}}}};
    return out;
}

inline Bench::Wanted with_social()
{
    Bench::Wanted wanted;
    wanted.social = link::test::pick_port();
    wanted.social_key = social_key().fingerprint();
    wanted.names = channel_names();
    wanted.zones = zone_names();
    return wanted;
}

// For the small levels of who has just been made.
inline std::shared_ptr<gamedata::Dungeons const> some_dungeons()
{
    using Type = gamedata::Dungeons::Type;
    return std::make_shared<gamedata::Dungeons const>(std::vector<gamedata::Dungeons::Dungeon>{
        {.id = 258, .type = Type::random, .min_level = 1, .max_level = 58, .group = 1},
        {.id = 4, .type = Type::dungeon, .map = 389, .min_level = 1, .max_level = 21, .group = 1},
        {.id = 204, .type = Type::dungeon, .map = 601, .min_level = 70, .max_level = 80, .group = 4},
    });
}

class SocialBench : public PlayBench
{
public:
    explicit SocialBench(Bench::Wanted const& wanted = with_social()) : PlayBench(Rules{}, wanted), m_port(wanted.social) { start_social(); }
    ~SocialBench() { stop_social(); }

    void start_social()
    {
        m_io = std::make_unique<asio::io_context>(1);
        social::SocialOptions options;
        options.listen = {asio::ip::address_v4::loopback(), m_port};
        options.server_key = centre_key();
        options.relay = relay_key();
        options.map = map_key().fingerprint();
        options.store = {.host = "127.0.0.1", .port = store_link(), .key = social_key(), .centre_key = centre_key().fingerprint()};
        options.software = "test";
        options.transport = link::Transport::network;
        BOOST_REQUIRE(eventually([&] {
            auto opened = social::Social::open(*m_io, its_log(), options);
            if (opened)
                m_social = std::move(*opened);
            return m_social != nullptr;
        }));
        m_social->set_dungeons(some_dungeons());
        m_thread = std::thread{[this] { m_io->run(); }};
        wait_until_linked();
    }
    void wait_until_linked()
    {
        BOOST_REQUIRE_MESSAGE(eventually([this] {
            auto const now = social_status();
            return now.at("relay").as_string() == "connected" && now.at("map").as_string() == "connected" && now.at("store").as_string() == "connected" &&
                   now.at("realms").as_array().size() == 3;
        }), "the social service is alone: " << log());
    }
    // As if it was killed.
    void kill_social()
    {
        m_io->stop();
        m_thread.join();
        m_social.reset();
        m_io.reset();
        BOOST_REQUIRE(eventually([this] { return relay_status().at("social").as_string() == "not connected"; }));
    }
    void stop_social()
    {
        if (!m_social)
            return;
        asio::post(*m_io, [this] { m_social->stop(); });
        m_thread.join();
        m_social.reset();
    }
    json::object social_status()
    {
        std::promise<json::object> promise;
        asio::post(*m_io, [&] { promise.set_value(m_social->status()); });
        return promise.get_future().get();
    }
    std::int64_t people() { return social_status().at("players").as_int64(); }

    // --- What a client says and hears ---

    static void talk(Player& player, ChatType type, std::string const& text, std::string const& to = {})
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = type, .language = client::language_common, .target = to, .text = text}).value());
    }
    static void whisper(Player& player, std::string const& to, std::string const& text) { talk(player, ChatType::CHAT_MSG_WHISPER, text, to); }
    // The next line of this kind.
    static client::ChatRead line(Player& player, ChatType type, std::chrono::milliseconds timeout = 40s)
    {
        for (;;)
        {
            auto const body = player.wait_for(Opcode::SMSG_MESSAGECHAT, timeout);
            BOOST_REQUIRE_MESSAGE(body.has_value(), "no such line: " << client::to_string(type));
            VersionOf const scope{player.version()};
            if (auto read = client::read_chat_line(Opcode::SMSG_MESSAGECHAT, *body); read && read->type == type)
                return std::move(*read);
        }
    }
    static client::FriendStatus friend_status(Player& player)
    {
        auto const body = player.wait_for(Opcode::SMSG_FRIEND_STATUS);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{player.version()};
        return client::read_friend_status(*body).value();
    }
    // Its friends, as it is given them; 1.12.1: a u8, then each.
    static std::vector<std::uint64_t> friends(Player& player)
    {
        VersionOf const scope{player.version()};
        std::vector<std::uint64_t> out;
        if (player.version() == Expansion::classic)
        {
            auto const body = player.wait_for(Opcode::SMSG_FRIEND_LIST);
            BOOST_REQUIRE(body.has_value());
            std::size_t at = 1;
            for (std::uint8_t i = 0; i < body->at(0); ++i)
            {
                out.push_back(body->at(at)); // small numbers here
                at += body->at(at + 8) != 0 ? 21 : 9;
            }
            return out;
        }
        auto const body = player.wait_for(Opcode::SMSG_CONTACT_LIST);
        BOOST_REQUIRE(body.has_value());
        auto const list = client::read_contact_list(*body).value();
        for (auto const& one : list.lines)
            if ((one.lists & client::contact_lists::friends) != 0)
                out.push_back(one.guid);
        return out;
    }
    static void add_friend(Player& player, std::string const& name)
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_ADD_FRIEND, client::write_add_friend({.name = name, .note = {}}));
    }
    static void join(Player& player, std::uint32_t number, std::string const& name, std::string const& password = {})
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_JOIN_CHANNEL,
            client::write_channel_join({.number = player.version() == Expansion::classic ? 0 : number, .automatic = false, .voice = false, .name = name, .password = password}));
    }
    static void leave(Player& player, std::uint32_t number, std::string const& name)
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_LEAVE_CHANNEL, client::write_channel_leave({.number = player.version() == Expansion::classic ? 0 : number, .name = name}));
    }
    static client::ChannelNotify notice(Player& player, std::chrono::milliseconds timeout = 40s)
    {
        auto const body = player.wait_for(Opcode::SMSG_CHANNEL_NOTIFY, timeout);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{player.version()};
        return client::read_channel_notify(*body).value();
    }
    static void walk_to(Player& player, std::uint32_t zone)
    {
        player.send(Opcode::CMSG_ZONEUPDATE,
            {static_cast<std::uint8_t>(zone), static_cast<std::uint8_t>(zone >> 8U), static_cast<std::uint8_t>(zone >> 16U), static_cast<std::uint8_t>(zone >> 24U)});
    }
    static std::vector<std::string> who(Player& player, std::string const& name = {}, std::vector<std::string_view> words = {})
    {
        VersionOf const scope{player.version()};
        client::WhoRequest request;
        request.name = name;
        request.words = std::move(words);
        player.send(Opcode::CMSG_WHO, client::write_who_request(request));
        auto const body = player.wait_for(Opcode::SMSG_WHO);
        BOOST_REQUIRE(body.has_value());
        std::vector<std::string> out;
        auto const list = client::read_who(*body).value();
        for (auto const& one : list.lines)
            out.push_back(one.name);
        return out;
    }

    // --- Groups ---

    static void ask(Player& player, Opcode opcode, std::vector<std::uint8_t> body = {})
    {
        VersionOf const scope{player.version()};
        player.send(opcode, std::move(body));
    }
    static std::vector<std::uint8_t> name(std::string const& text)
    {
        bytes::Writer w{32};
        w.cstring(text);
        return std::move(w).take();
    }
    static std::vector<std::uint8_t> number(std::uint64_t guid)
    {
        bytes::Writer w{8};
        w.u64(guid);
        return std::move(w).take();
    }
    // The next list of its group for which this is true.
    template <class Test>
    static client::ReadGroupList group(Player& player, Test test)
    {
        for (;;)
        {
            auto const body = player.wait_for(Opcode::SMSG_GROUP_LIST);
            BOOST_REQUIRE(body.has_value());
            VersionOf const scope{player.version()};
            if (auto read = client::read_group_list(*body).value(); test(read.list))
                return read;
        }
    }
    static client::ReadGroupList group_of(Player& player, std::size_t others)
    {
        return group(player, [others](client::GroupList const& list) { return list.members.size() == others; });
    }
    static void invite(Player& leader, Player& other, std::string const& its_name)
    {
        // Who has just come in is not known at once.
        BOOST_REQUIRE(eventually([&] {
            ask(leader, Opcode::CMSG_GROUP_INVITE, name(its_name));
            return other.wait_for(Opcode::SMSG_GROUP_INVITE, 1s).has_value();
        }));
        ask(other, Opcode::CMSG_GROUP_ACCEPT);
    }

    // --- Guilds ---

    // Its number.
    std::uint32_t make_guild(Expansion version, std::string const& name, std::string const& leader)
    {
        auto const made = command(cm::admin::Service::store, "guild.create", {{"guild", name}, {"leader", leader}, {"realm", relay::test::realm_of(version)}});
        BOOST_REQUIRE_MESSAGE(made, (made ? std::string{} : made.error().message));
        return static_cast<std::uint32_t>(made->at("id").to_number<std::int64_t>());
    }

    // The next news of this kind.
    static client::GuildEventRead news(Player& player, client::GuildNews kind)
    {
        for (;;)
        {
            auto const body = player.wait_for(Opcode::SMSG_GUILD_EVENT);
            BOOST_REQUIRE_MESSAGE(body.has_value(), "no such news: " << static_cast<int>(kind));
            VersionOf const scope{player.version()};
            if (auto read = client::read_guild_event(*body).value(); read.news == kind)
                return read;
        }
    }
    static client::GuildRoster roster(Player& player)
    {
        ask(player, Opcode::CMSG_GUILD_ROSTER);
        auto const body = player.wait_for(Opcode::SMSG_GUILD_ROSTER);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{player.version()};
        return client::read_guild_roster(*body).value();
    }
    static void join_guild(Player& officer, Player& other, std::string const& its_name)
    {
        BOOST_REQUIRE(eventually([&] {
            ask(officer, Opcode::CMSG_GUILD_INVITE, name(its_name));
            return other.wait_for(Opcode::SMSG_GUILD_INVITE, 1s).has_value();
        }));
        ask(other, Opcode::CMSG_GUILD_ACCEPT);
        news(other, client::GuildNews::joined);
    }

private:
    std::uint16_t m_port;
    std::unique_ptr<asio::io_context> m_io;
    std::unique_ptr<social::Social> m_social;
    std::thread m_thread;
};

} // namespace cm::map::test
