// SPDX-License-Identifier: MIT
// Players who talk from afar, with every service there is, in the three versions; and what they notice when one of the services falls.
#define BOOST_TEST_MODULE social_play
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "SocialBench.h"

#include "game/client/packets/Ticket.h"
#include "relay/People.h"
#include "rules/Rules.h"

using namespace cm;
using namespace cm::map::test;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::FriendResult)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::ChannelNotice)

BOOST_AUTO_TEST_SUITE(talking)

BOOST_AUTO_TEST_CASE(two_players_whisper)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            bool const last = version == versions.back();
            auto const elsewhere = last ? versions.front() : versions.at(static_cast<std::size_t>(version) + 1);
            bench.in_world(elsewhere, "Of" + std::string{link::to_string(elsewhere)});
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::whisper(anna, "bella", "Are you there?");
            auto const heard = SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER);
            BOOST_TEST(heard.text == "Are you there?");
            BOOST_TEST(heard.sender == bench.guid(version, "Anna"));
            BOOST_TEST(heard.language == client::language_universal);
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_WHISPER_INFORM).sender == bench.guid(version, "Bella"));
            SocialBench::whisper(anna, "Bella", "!Quick"); // no command: it is said
            BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER).text == "!Quick");
            // Away: said to who whispers.
            SocialBench::talk(bella, ChatType::CHAT_MSG_AFK, "Drinking tea");
            BOOST_REQUIRE(bella.heard());
            BOOST_REQUIRE(eventually([&] {
                SocialBench::whisper(anna, "Bella", "And now?");
                return SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER).text == "And now?";
            }));
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_AFK).text == "Drinking tea");
            // Nobody; and nobody of another realm.
            for (auto const& name : {std::string{"Nobody"}, std::string{"noBody"}, "Of" + std::string{link::to_string(elsewhere)}})
            {
                SocialBench::whisper(anna, name, "Hello?");
                auto const told = anna.wait_for(Opcode::SMSG_CHAT_PLAYER_NOT_FOUND);
                BOOST_REQUIRE(told.has_value());
                BOOST_TEST(client::read_chat_player_not_found(*told).value() == name);
            }
        }
    }
}

// From one to the other, byte for byte. 1.12.1's add-ons do not whisper.
BOOST_AUTO_TEST_CASE(two_add_ons_talk)
{
    SocialBench bench;
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            VersionOf const scope{version};
            std::string const text = "Threat-1.0\t\xEB\xC7\xFF\x01 end";
            anna.send(Opcode::CMSG_MESSAGECHAT,
                client::write_chat_request({.type = ChatType::CHAT_MSG_WHISPER, .language = client::language_addon, .target = "Bella", .text = text}).value());
            auto const heard = SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER);
            BOOST_TEST((heard.text == text));
            BOOST_TEST(heard.language == client::language_addon);
        }
    }
}

// Around it, by the map, and from afar: while it plays, after the map fell, and until it is let speak again.
BOOST_AUTO_TEST_CASE(who_is_silenced)
{
    SocialBench bench;
    auto const version = Expansion::wotlk;
    auto& anna = bench.in_world(version, "Anna");
    auto& bella = bench.in_world(version, "Bella");
    auto const silence = [&](std::string const& how_long) {
        bench.ok("account.set", {{"name", PlayBench::account_of(version, "Anna")}, {"mute", how_long}});
        // Said to the relay when their link is back, for all who play.
        bench.stop_login();
        bench.start_login();
        bench.wait_for_worlds();
    };
    // What it says is heard, or is refused to it: the same answer, whichever way it goes.
    auto const speaks = [&](ChatType type, std::string const& text, std::string const& to = {}) {
        VersionOf const scope{version};
        std::this_thread::sleep_for(150ms); // not so fast that it is silenced for that
        SocialBench::talk(anna, type, text, to);
        for (;;)
        {
            auto const next = anna.next(40s);
            BOOST_REQUIRE(next.has_value());
            if (next->opcode == client::wire(Opcode::SMSG_CHAT_RESTRICTED))
                return false;
            if (next->opcode == client::wire(Opcode::SMSG_MESSAGECHAT))
                if (auto const line = client::read_chat_line(Opcode::SMSG_MESSAGECHAT, next->body); line && line->text == text)
                    return true;
        }
    };
    BOOST_TEST(speaks(ChatType::CHAT_MSG_SAY, "one"));
    silence("1h");
    BOOST_REQUIRE(eventually([&] { return !speaks(ChatType::CHAT_MSG_SAY, "two"); }));
    BOOST_TEST(!speaks(ChatType::CHAT_MSG_YELL, "three"));
    BOOST_REQUIRE(eventually([&] { return !speaks(ChatType::CHAT_MSG_WHISPER, "four", "Bella"); }));

    bench.kill_map();
    BOOST_TEST(anna.comes_out());
    BOOST_TEST(bella.comes_out());
    bench.start_map();
    bench.wait_for_worlds();
    bench.enter(anna);
    bench.enter(bella);
    BOOST_TEST(!speaks(ChatType::CHAT_MSG_SAY, "five"));

    silence("off");
    BOOST_REQUIRE(eventually([&] { return speaks(ChatType::CHAT_MSG_SAY, "six"); }));
    BOOST_TEST(speaks(ChatType::CHAT_MSG_YELL, "seven"));
    BOOST_REQUIRE(eventually([&] { return speaks(ChatType::CHAT_MSG_WHISPER, "eight", "Bella"); }));
}

BOOST_AUTO_TEST_CASE(who_is_there)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            bench.in_world(version, "Bella");
            BOOST_REQUIRE(eventually([&, before = bench.people()] { return bench.people() >= before; }));
            BOOST_TEST((SocialBench::who(anna) == std::vector<std::string>{"Anna", "Bella"}));
            // Too soon after the last one: no answer, as on the official servers. What it says else goes on.
            VersionOf const scope{version};
            anna.send(Opcode::CMSG_WHO, client::write_who_request({}));
            BOOST_TEST(anna.heard());
        }
    }
}

// In the language of who asks, known by its channels.
BOOST_AUTO_TEST_CASE(who_is_in_a_zone_by_its_name)
{
    SocialBench bench;
    std::chrono::duration<double> const who_every{rules::Rules{}.of(rules::Rule::chat_who_time)};
    // Where Bella walked is said by her map, what is asked by the relay: the first answer may be of the moment before.
    auto const finds = [who_every](Player& asker, std::vector<std::string_view> const& words, std::string const& name) {
        return eventually([&] {
            if (SocialBench::who(asker, {}, words) == std::vector{name})
                return true;
            std::this_thread::sleep_for(who_every); // asked sooner, it is not answered
            return false;
        });
    };
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::walk_to(bella, westfall);
            SocialBench::join(anna, 1, "Général - Forêt d'Elwynn");
            BOOST_TEST(SocialBench::notice(anna).notice == ChannelNotice::you_joined);
            SocialBench::join(bella, 1, "General - Westfall");
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_joined);
            BOOST_TEST(finds(anna, {"marche"}, "Bella"));
            BOOST_TEST(finds(bella, {"elwynn", "nn"}, "Anna"));
            BOOST_REQUIRE(eventually([&] { return anna.heard(); }));
            std::this_thread::sleep_for(who_every);
            BOOST_TEST(SocialBench::who(anna, {}, {"westfall"}).empty()); // not in French
        }
    }
}

// Added, seen to go and to come back, kept for the next time; its name known even when it is away.
BOOST_AUTO_TEST_CASE(friends)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            BOOST_TEST(SocialBench::friends(anna).empty()); // given unasked
            auto& bella = bench.in_world(version, "Bella");
            auto const its = bench.guid(version, "Bella");
            SocialBench::add_friend(anna, "bella");
            auto told = SocialBench::friend_status(anna);
            BOOST_TEST(told.result == FriendResult::added_online);
            BOOST_TEST(told.guid == its);
            BOOST_TEST(told.zone == elwynn);
            SocialBench::add_friend(anna, "Nobody");
            BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::not_found);
            SocialBench::add_friend(anna, "Anna");
            BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::self);

            if (version == Expansion::wotlk)
            {
                SocialBench::walk_to(bella, westfall);
                told = SocialBench::friend_status(anna);
                BOOST_TEST(told.result == FriendResult::moved);
                BOOST_TEST(told.zone == westfall);
                SocialBench::talk(bella, ChatType::CHAT_MSG_AFK, "Tea");
                told = SocialBench::friend_status(anna);
                BOOST_TEST(told.result == FriendResult::away);
                BOOST_TEST(told.status == client::friend_presence::afk);
            }

            PlayBench::log_out(bella);
            told = SocialBench::friend_status(anna);
            BOOST_TEST(told.result == FriendResult::offline);
            BOOST_TEST(told.guid == its);
            bench.enter(bella);
            BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::online);

            // The next time, on a map that never saw her friend.
            PlayBench::log_out(bella);
            PlayBench::log_out(anna);
            bella.leave();
        }
    }
    bench.kill_map();
    bench.start_map();
    bench.wait_for_worlds();
    bench.wait_until_linked();
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto const its = bench.guid(version, "Bella");
            auto anna = bench.player(version, PlayBench::account_of(version, "Anna"));
            BOOST_REQUIRE((anna.enter().code == ResponseCode::AUTH_OK));
            bench.enter(anna);
            BOOST_TEST((SocialBench::friends(anna) == std::vector{its}));
            VersionOf const scope{version};
            anna.send(Opcode::CMSG_NAME_QUERY, client::write_player_login(its));
            BOOST_TEST(client::read_name_query_response(anna.wait_for(Opcode::SMSG_NAME_QUERY_RESPONSE).value())->name == "Bella");
            anna.send(Opcode::CMSG_NAME_QUERY, client::write_player_login(9999));
            BOOST_TEST(client::read_name_query_response(anna.wait_for(Opcode::SMSG_NAME_QUERY_RESPONSE).value())->name.empty());
            // Taken out.
            anna.send(Opcode::CMSG_DEL_FRIEND, client::write_contact_change({.guid = its, .note = {}}, false));
            BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::removed);
        }
    }
}

// Renamed at its characters, while others who saw it play.
BOOST_AUTO_TEST_CASE(a_friend_who_is_renamed)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto const its = bench.guid(version, "Bella");
            SocialBench::add_friend(anna, "Bella");
            BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::added_online);
            PlayBench::log_out(bella);
            bench.ok("char.ask_name", {{"character", "Bella"}, {"realm", relay::test::realm_of(version)}});
            BOOST_REQUIRE(bella.list().has_value());
            BOOST_REQUIRE((bella.rename(its, "Zoe").code == ResponseCode::RESPONSE_SUCCESS));
            VersionOf const scope{version};
            auto const told = anna.wait_for(Opcode::SMSG_INVALIDATE_PLAYER);
            BOOST_REQUIRE(told.has_value());
            BOOST_TEST((*told == client::write_player_login(its))); // its number, no more
            anna.send(Opcode::CMSG_NAME_QUERY, client::write_player_login(its));
            BOOST_TEST(client::read_name_query_response(anna.wait_for(Opcode::SMSG_NAME_QUERY_RESPONSE).value())->name == "Zoe");
        }
    }
}

BOOST_AUTO_TEST_CASE(who_is_ignored_is_not_heard)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            VersionOf const scope{version};
            bella.send(Opcode::CMSG_ADD_IGNORE, client::write_add_ignore("Anna"));
            BOOST_TEST(SocialBench::friend_status(bella).result == FriendResult::ignore_added);
            SocialBench::whisper(anna, "Bella", "Listen!");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_WHISPER_INFORM).text == "Listen!");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_IGNORED).sender == bench.guid(version, "Bella"));
            bella.send(Opcode::CMSG_DEL_IGNORE, client::write_contact_change({.guid = bench.guid(version, "Anna"), .note = {}}, false));
            BOOST_TEST(SocialBench::friend_status(bella).result == FriendResult::ignore_removed);
            SocialBench::whisper(anna, "Bella", "And now?");
            BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER).text == "And now?");
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(channels)

// 2.4.3 and 3.3.5a are moved from a zone to the next; 1.12.1 leaves and joins by itself. Two languages, one General.
BOOST_AUTO_TEST_CASE(general_follows_the_zones)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            bool const by_itself = version == Expansion::classic;
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::join(anna, 1, "General - Elwynn Forest");
            auto told = SocialBench::notice(anna);
            BOOST_TEST(told.notice == ChannelNotice::you_joined);
            BOOST_TEST(told.channel == "General - Elwynn Forest");
            SocialBench::join(bella, 1, "Général - Forêt d'Elwynn");
            BOOST_TEST(SocialBench::notice(bella).channel == "Général - Forêt d'Elwynn");
            SocialBench::talk(anna, ChatType::CHAT_MSG_CHANNEL, "Anyone?", "General - Elwynn Forest");
            auto const line = SocialBench::line(bella, ChatType::CHAT_MSG_CHANNEL);
            BOOST_TEST(line.text == "Anyone?");
            BOOST_TEST(line.channel == "Général - Forêt d'Elwynn");
            // Trade, outside the cities: nothing is said.
            if (!by_itself)
                SocialBench::join(anna, 2, "Trade - Elwynn Forest");

            auto const move = [&](Player& player, std::uint32_t zone, std::string const& from, std::string const& to) {
                if (by_itself)
                {
                    SocialBench::leave(player, 1, from);
                    auto const left = SocialBench::notice(player);
                    BOOST_TEST(left.notice == ChannelNotice::you_left);
                    BOOST_TEST(left.channel == from);
                    SocialBench::join(player, 1, to);
                }
                SocialBench::walk_to(player, zone);
                auto const joined = SocialBench::notice(player);
                BOOST_TEST(joined.notice == ChannelNotice::you_joined);
                BOOST_TEST(joined.channel == to);
            };
            move(bella, westfall, "Général - Forêt d'Elwynn", "Général - Marche de l'Ouest");
            move(anna, stormwind, "General - Elwynn Forest", "General - Stormwind City");
            if (by_itself)
                SocialBench::join(anna, 2, "Trade - City");
            told = SocialBench::notice(anna);
            BOOST_TEST(told.notice == ChannelNotice::you_joined);
            BOOST_TEST(told.channel == "Trade - City");
            SocialBench::talk(anna, ChatType::CHAT_MSG_CHANNEL, "Alone", "General - Stormwind City");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_CHANNEL).text == "Alone");
            SocialBench::leave(anna, 1, "General - Stormwind City");
            BOOST_TEST(SocialBench::notice(anna).notice == ChannelNotice::you_left);
        }
    }
}

BOOST_AUTO_TEST_CASE(a_channel_of_their_own)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::join(anna, 0, "Tea", "milk");
            BOOST_TEST(SocialBench::notice(anna).notice == ChannelNotice::you_joined);
            SocialBench::join(bella, 0, "tea", "sugar");
            auto told = SocialBench::notice(bella);
            BOOST_TEST(told.notice == ChannelNotice::wrong_password);
            BOOST_TEST(told.channel == "tea"); // as it was typed: its client looks for this name
            SocialBench::join(bella, 0, "tea", "milk");
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_joined);
            told = SocialBench::notice(anna);
            BOOST_TEST(told.notice == ChannelNotice::joined);
            BOOST_TEST(told.player == bench.guid(version, "Bella"));
            SocialBench::talk(bella, ChatType::CHAT_MSG_CHANNEL, "Two lumps", "tea");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_CHANNEL).channel == "Tea");
            VersionOf const scope{version};
            anna.send(Opcode::CMSG_CHANNEL_KICK, client::write_channel_request({.channel = "Tea", .argument = "bella"}, true));
            BOOST_TEST(SocialBench::notice(anna).notice == ChannelNotice::player_kicked);
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::player_kicked);
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_left);
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

namespace
{

// Its client was cut, and comes again.
void back(SocialBench& bench, Player& player, Expansion version, std::string const& name)
{
    player = bench.player(version, PlayBench::account_of(version, name));
    BOOST_REQUIRE((player.enter().code == ResponseCode::AUTH_OK));
    bench.enter(player);
}

// The first of those that say that it has no group any more.
Opcode what_ended_it(Player& player)
{
    std::array const all{Opcode::SMSG_GROUP_DESTROYED, Opcode::SMSG_GROUP_UNINVITE, Opcode::SMSG_PARTY_COMMAND_RESULT};
    VersionOf const scope{player.version()};
    for (;;)
    {
        auto const packet = player.next(40s);
        BOOST_REQUIRE(packet.has_value());
        for (auto const one : all)
            if (packet->opcode == client::wire(one) && (one != Opcode::SMSG_PARTY_COMMAND_RESULT || packet->body.at(0) == 2)) // "you left"
                return one;
    }
}

// It asks to leave it, and is told that it has none.
bool has_a_group(Player& player)
{
    BOOST_REQUIRE(eventually([&] { return SocialBench::who(player).size() > 0; })); // the social service knows it
    SocialBench::ask(player, Opcode::CMSG_GROUP_DISBAND);
    auto const answer = player.wait_for(Opcode::SMSG_PARTY_COMMAND_RESULT);
    BOOST_REQUIRE(answer.has_value());
    return answer->at(0) == 2;
}

// Until it sees this character marked as one that leads its group, or as one that does not.
void sees_leading(Player& player, std::uint64_t guid, bool leads)
{
    VersionOf const scope{player.version()};
    auto const at = client::slot(client::Field::PLAYER_FLAGS).value().position;
    for (;;)
    {
        auto const body = player.wait_for(Opcode::SMSG_UPDATE_OBJECT);
        BOOST_REQUIRE_MESSAGE(body.has_value(), "never told whether " << guid << " leads");
        if (auto const changes = client::read_values_update(*body);
            changes && changes->guid == guid && at < changes->set.size() && changes->set[at] && ((changes->values[at] & 1U) != 0) == leads)
            return;
    }
}

} // namespace

BOOST_AUTO_TEST_SUITE(groups)

// The crown over the head is on the character itself: all who see it know, in its group or not.
BOOST_AUTO_TEST_CASE(who_leads_is_marked)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto& cora = bench.in_world(version, "Cora"); // of no group
            auto const guid = bench.guid(version, "Anna");
            SocialBench::invite(anna, bella, "Bella");
            sees_leading(cora, guid, true);
            SocialBench::ask(anna, Opcode::CMSG_GROUP_SET_LEADER, SocialBench::number(bench.guid(version, "Bella")));
            sees_leading(cora, guid, false);
            sees_leading(cora, bench.guid(version, "Bella"), true);
        }
    }
}

BOOST_AUTO_TEST_CASE(three_players_and_their_group)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto& cora = bench.in_world(version, "Cora");
            auto const its = [&](std::string const& name) { return bench.guid(version, name); };
            // Refused, then accepted.
            SocialBench::ask(anna, Opcode::CMSG_GROUP_INVITE, SocialBench::name("Nobody"));
            BOOST_TEST(anna.wait_for(Opcode::SMSG_PARTY_COMMAND_RESULT).has_value());
            SocialBench::ask(anna, Opcode::CMSG_GROUP_INVITE, SocialBench::name("Bella"));
            BOOST_REQUIRE(bella.wait_for(Opcode::SMSG_GROUP_INVITE).has_value());
            SocialBench::ask(bella, Opcode::CMSG_GROUP_DECLINE);
            BOOST_TEST(anna.wait_for(Opcode::SMSG_GROUP_DECLINE).has_value());
            SocialBench::invite(anna, bella, "Bella");
            BOOST_TEST(SocialBench::group_of(anna, 1).list.members[0].guid == its("Bella"));
            BOOST_TEST(SocialBench::group_of(bella, 1).list.leader == its("Anna"));
            SocialBench::invite(anna, cora, "Cora");
            BOOST_TEST(SocialBench::group_of(cora, 2).list.members[0].online);
            SocialBench::group_of(bella, 2);

            SocialBench::talk(cora, ChatType::CHAT_MSG_PARTY, "Hello all");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_PARTY).text == "Hello all");
            BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_PARTY).text == "Hello all");
            // How one of them is, from afar.
            SocialBench::ask(anna, Opcode::CMSG_REQUEST_PARTY_MEMBER_STATS, SocialBench::number(its("Cora")));
            BOOST_TEST(anna.wait_for(Opcode::SMSG_PARTY_MEMBER_STATS_FULL).has_value());

            // Another leads, and puts one out.
            SocialBench::ask(anna, Opcode::CMSG_GROUP_SET_LEADER, SocialBench::number(its("Bella")));
            SocialBench::group(cora, [&](client::GroupList const& list) { return list.leader == its("Bella"); });
            VersionOf const scope{version};
            SocialBench::ask(bella, Opcode::CMSG_GROUP_UNINVITE_GUID, SocialBench::number(its("Anna")));
            BOOST_TEST(anna.wait_for(Opcode::SMSG_GROUP_UNINVITE).has_value());
            SocialBench::group_of(anna, 0);
            // One of the two who are left is cut and comes back; it is in its group still. (Quitting: below.)
            cora.leave();
            SocialBench::group(bella, [](client::GroupList const& list) { return list.members.size() == 1 && !list.members[0].online; });
            back(bench, cora, version, "Cora");
            BOOST_TEST(SocialBench::group_of(cora, 1).list.leader == its("Bella"));
            SocialBench::group(bella, [](client::GroupList const& list) { return list.members.size() == 1 && list.members[0].online; });
            // One of two leaves: there is no group any more.
            // One of two leaves: it left, and the other has no group any more.
            SocialBench::ask(cora, Opcode::CMSG_GROUP_DISBAND);
            BOOST_TEST(bella.wait_for(Opcode::SMSG_GROUP_DESTROYED).has_value());
            SocialBench::group_of(bella, 0);
            BOOST_TEST((what_ended_it(cora) == Opcode::SMSG_PARTY_COMMAND_RESULT));
            // Put out, it is told so.
            SocialBench::invite(bella, cora, "Cora");
            SocialBench::group_of(cora, 1);
            SocialBench::ask(bella, Opcode::CMSG_GROUP_UNINVITE_GUID, SocialBench::number(its("Cora")));
            BOOST_TEST((what_ended_it(bella) == Opcode::SMSG_GROUP_DESTROYED));
            BOOST_TEST((what_ended_it(cora) == Opcode::SMSG_GROUP_UNINVITE));
        }
    }
}

// Out of the world because its player quit: until 2.4.3 it is out of its party, and a party of two is no more; not of a raid, and in 3.3.5a
// of nothing. Whoever is cut stays.
BOOST_AUTO_TEST_CASE(who_quits_and_who_is_cut)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto& cora = bench.in_world(version, "Cora");
            auto const its = [&](std::string const& name) { return bench.guid(version, name); };
            auto const offline = [&](std::string const& name) {
                return [guid = its(name)](client::GroupList const& list) {
                    auto const at = std::ranges::find(list.members, guid, &client::GroupLine::guid);
                    return at != list.members.end() && !at->online;
                };
            };
            // Of two, cut; the same while it was about to quit.
            for (bool const asked : {false, true})
            {
                SocialBench::invite(bella, anna, "Anna");
                SocialBench::group_of(bella, 1);
                if (asked)
                    anna.send(Opcode::CMSG_LOGOUT_REQUEST);
                anna.leave();
                SocialBench::group(bella, offline("Anna"));
                back(bench, anna, version, "Anna");
                SocialBench::group_of(anna, 1);
                SocialBench::ask(anna, Opcode::CMSG_GROUP_DISBAND);
                SocialBench::group_of(bella, 0);
            }
            // Of two, quits.
            SocialBench::invite(anna, bella, "Bella");
            SocialBench::group_of(bella, 1);
            PlayBench::log_out(anna);
            if (version != Expansion::wotlk)
            {
                BOOST_TEST((what_ended_it(bella) == Opcode::SMSG_GROUP_DESTROYED));
                bench.enter(anna);
                BOOST_TEST(!has_a_group(anna));
                SocialBench::invite(anna, bella, "Bella");
            }
            else
            {
                SocialBench::group(bella, offline("Anna"));
                bench.enter(anna);
            }
            BOOST_TEST(SocialBench::group_of(anna, 1).list.leader == its("Anna"));
            // Of three, the leader quits: one of the others leads.
            SocialBench::invite(anna, cora, "Cora");
            SocialBench::group_of(cora, 2);
            PlayBench::log_out(anna);
            if (version != Expansion::wotlk)
            {
                BOOST_TEST(SocialBench::group_of(cora, 1).list.leader == its("Bella"));
                bench.enter(anna);
                BOOST_TEST(!has_a_group(anna));
                SocialBench::invite(bella, anna, "Anna");
            }
            else
            {
                SocialBench::group(cora, offline("Anna"));
                bench.enter(anna);
            }
            SocialBench::group_of(anna, 2);
            // A raid.
            SocialBench::ask(version != Expansion::wotlk ? bella : anna, Opcode::CMSG_GROUP_RAID_CONVERT);
            SocialBench::group(cora, [](client::GroupList const& list) { return list.raid; });
            PlayBench::log_out(anna);
            SocialBench::group(cora, offline("Anna"));
            bench.enter(anna);
            BOOST_TEST(SocialBench::group_of(anna, 2).list.raid);
        }
    }
}

// Put out by an administrator, or by its own account that comes from elsewhere: it did not quit.
BOOST_AUTO_TEST_CASE(who_is_banned_or_comes_again_stays_in_its_group)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto const alone = [](client::GroupList const& list) { return list.members.size() == 1 && !list.members[0].online; };
            SocialBench::invite(anna, bella, "Bella");
            SocialBench::group_of(anna, 1);
            auto const account = PlayBench::account_of(version, "Bella");
            bench.ok("ban.account", {{"name", account}, {"duration", "permanent"}, {"reason", "test"}});
            SocialBench::group(anna, alone);
            bench.ok("ban.lift", {{"kind", "account"}, {"target", account}});
            back(bench, bella, version, "Bella");
            SocialBench::group_of(bella, 1);

            auto again = bench.player(version, account);
            BOOST_REQUIRE((again.enter().code == ResponseCode::AUTH_OK));
            BOOST_TEST(bella.is_closed());
            bench.enter(again);
            SocialBench::group_of(again, 1);
            again.leave();
        }
    }
}

BOOST_AUTO_TEST_CASE(a_raid)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::invite(anna, bella, "Bella");
            SocialBench::group_of(anna, 1);
            SocialBench::ask(anna, Opcode::CMSG_GROUP_RAID_CONVERT);
            SocialBench::group(bella, [](client::GroupList const& list) { return list.raid; });
            auto promote = SocialBench::number(bench.guid(version, "Bella"));
            promote.push_back(1);
            SocialBench::ask(anna, Opcode::CMSG_GROUP_ASSISTANT_LEADER, promote);
            SocialBench::group(anna, [](client::GroupList const& list) {
                return list.members.size() == 1 && (list.members[0].flags & client::member_role::assistant) != 0;
            });
            SocialBench::talk(bella, ChatType::CHAT_MSG_RAID, "Ready");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_RAID).text == "Ready");
            SocialBench::ask(bella, Opcode::MSG_RAID_READY_CHECK);
            BOOST_TEST(anna.wait_for(Opcode::MSG_RAID_READY_CHECK).has_value());
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(guilds)

// Made by an administrator; joined, talked in, changed, left, and there after the social service fell.
BOOST_AUTO_TEST_CASE(a_guild_and_its_life)
{
    using client::GuildNews;
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            auto& cora = bench.in_world(version, "Cora");
            auto const id = bench.make_guild(version, "Tea Drinkers", "Anna");
            VersionOf const scope{version};
            SocialBench::join_guild(anna, bella, "Bella");
            BOOST_TEST(SocialBench::news(anna, GuildNews::joined).strings.at(0) == "Bella");
            SocialBench::talk(bella, ChatType::CHAT_MSG_OFFICER, "Me too"); // an initiate
            auto const refused = bella.wait_for(Opcode::SMSG_GUILD_COMMAND_RESULT);
            BOOST_REQUIRE(refused.has_value());
            BOOST_TEST((*refused == std::vector<std::uint8_t>{13, 0, 0, 0, 'T', 'e', 'a', ' ', 'D', 'r', 'i', 'n', 'k', 'e', 'r', 's', 0, 8, 0, 0, 0}));
            // What it is, to one who only sees them.
            bytes::Writer number{4};
            number.u32(id);
            SocialBench::ask(cora, Opcode::CMSG_GUILD_QUERY, std::move(number).take());
            auto const known = cora.wait_for(Opcode::SMSG_GUILD_QUERY_RESPONSE);
            BOOST_REQUIRE(known.has_value());
            BOOST_TEST((std::string{known->begin() + 4, known->begin() + 16} == "Tea Drinkers"));

            SocialBench::talk(bella, ChatType::CHAT_MSG_GUILD, "Hello guild");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_GUILD).text == "Hello guild");
            SocialBench::ask(bella, Opcode::CMSG_GUILD_MOTD, SocialBench::name("Mine")); // it may not
            BOOST_TEST(bella.wait_for(Opcode::SMSG_GUILD_COMMAND_RESULT).has_value());
            SocialBench::ask(anna, Opcode::CMSG_GUILD_MOTD, SocialBench::name("Tea at five"));
            BOOST_TEST(SocialBench::news(bella, GuildNews::motd).strings.at(0) == "Tea at five");
            // Up to the officers, who talk among themselves.
            for (int i = 0; i < 3; ++i)
            {
                SocialBench::ask(anna, Opcode::CMSG_GUILD_PROMOTE, SocialBench::name("Bella"));
                SocialBench::news(anna, GuildNews::promoted);
            }
            SocialBench::talk(bella, ChatType::CHAT_MSG_OFFICER, "Between us");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_OFFICER).text == "Between us");
            auto const roster = SocialBench::roster(anna);
            BOOST_TEST(roster.motd == "Tea at five");
            BOOST_REQUIRE(roster.members.size() == 2u);
            auto const its = std::ranges::find(roster.members, bench.guid(version, "Bella"), &client::GuildMemberLine::guid);
            BOOST_TEST(its->rank == 1u);
            BOOST_TEST(its->status == client::member_status::online);

            PlayBench::log_out(bella);
            BOOST_TEST(SocialBench::news(anna, GuildNews::signed_off).who == bench.guid(version, "Bella"));
            bench.enter(bella);
            BOOST_TEST(SocialBench::news(bella, GuildNews::motd).strings.at(0) == "Tea at five");
            SocialBench::news(anna, GuildNews::signed_on);

            bench.kill_social();
            SocialBench::ask(anna, Opcode::CMSG_GUILD_INVITE, SocialBench::name("Cora"));
            BOOST_TEST(anna.wait_for(Opcode::SMSG_NOTIFICATION).has_value());
            bench.start_social();
            BOOST_REQUIRE(eventually([&] {
                SocialBench::ask(bella, Opcode::CMSG_GUILD_INVITE, SocialBench::name("Cora"));
                return cora.wait_for(Opcode::SMSG_GUILD_INVITE, 1s).has_value();
            }));
            SocialBench::ask(cora, Opcode::CMSG_GUILD_ACCEPT);
            BOOST_TEST(SocialBench::news(cora, GuildNews::motd).strings.at(0) == "Tea at five");
            SocialBench::news(cora, GuildNews::joined);
            SocialBench::ask(bella, Opcode::CMSG_GUILD_REMOVE, SocialBench::name("Cora"));
            BOOST_TEST(SocialBench::news(cora, GuildNews::removed).strings.at(1) == "Bella");
            SocialBench::ask(bella, Opcode::CMSG_GUILD_LEAVE);
            BOOST_TEST(SocialBench::news(anna, GuildNews::left).strings.at(0) == "Bella");
            SocialBench::ask(anna, Opcode::CMSG_GUILD_DISBAND);
            SocialBench::news(anna, GuildNews::disbanded);
        }
    }
}

// For the colours of a tabard. A client asks once: without an answer, the guild has no name in the world either.
BOOST_AUTO_TEST_CASE(a_guild_asked_at_the_character_screen)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto const id = bench.make_guild(version, "Tea Drinkers", "Anna");
            VersionOf const scope{version};
            PlayBench::log_out(anna);
            auto const list = anna.list();
            BOOST_REQUIRE((list && list->size() == 1U));
            BOOST_TEST(list->front().guild == id);
            bytes::Writer number{4};
            number.u32(id);
            SocialBench::ask(anna, Opcode::CMSG_GUILD_QUERY, std::move(number).take());
            bench.enter(anna);
            auto const known = anna.wait_for(Opcode::SMSG_GUILD_QUERY_RESPONSE);
            BOOST_REQUIRE(known.has_value());
            BOOST_TEST((std::string{known->begin() + 4, known->begin() + 16} == "Tea Drinkers"));
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(falling)

// The group is there when the social service is back; the one it lost meanwhile too.
BOOST_AUTO_TEST_CASE(the_social_service_and_a_group)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::invite(anna, bella, "Bella");
            SocialBench::group_of(anna, 1);
            SocialBench::group_of(bella, 1);
            bench.kill_social();
            VersionOf const scope{version};
            SocialBench::ask(anna, Opcode::CMSG_GROUP_DISBAND);
            BOOST_TEST(anna.wait_for(Opcode::SMSG_NOTIFICATION).has_value()); // not now
            bench.start_social();
            SocialBench::group_of(anna, 1);
            SocialBench::group_of(bella, 1);
            SocialBench::talk(anna, ChatType::CHAT_MSG_PARTY, "Still here");
            BOOST_TEST(SocialBench::line(bella, version == Expansion::wotlk ? ChatType::CHAT_MSG_PARTY_LEADER : ChatType::CHAT_MSG_PARTY).text ==
                       "Still here");
            SocialBench::ask(anna, Opcode::CMSG_GROUP_DISBAND);
            SocialBench::group_of(bella, 0);
        }
    }
}

// It does not have to be there: who quit meanwhile is out of its party when it is back, and one that was cut is not.
BOOST_AUTO_TEST_CASE(the_social_service_and_one_who_quits)
{
    SocialBench bench;
    for (auto const version : versions)
        for (bool const quits : {true, false})
        {
            BOOST_TEST_CONTEXT(link::to_string(version) << (quits ? ", quits" : ", is cut"))
            {
                auto const name = [&](std::string const& one) { return one + (quits ? "q" : "c"); };
                auto& anna = bench.in_world(version, name("Anna"));
                auto& bella = bench.in_world(version, name("Bella"));
                SocialBench::invite(anna, bella, name("Bella"));
                SocialBench::group_of(anna, 1);
                SocialBench::group_of(bella, 1);
                bench.kill_social();
                if (quits)
                    PlayBench::log_out(anna);
                else
                    anna.leave();
                bench.start_social();
                bool const out = quits && version != Expansion::wotlk;
                BOOST_TEST(SocialBench::group(bella, [](client::GroupList const&) { return true; }).list.members.size() == (out ? 0u : 1u));
                if (quits)
                    bench.enter(anna);
                else
                    back(bench, anna, version, name("Anna"));
                BOOST_TEST(has_a_group(anna) == !out);
            }
        }
}

// The map falls while one of them is about to quit: nobody did. Nor does another take the lead because it is back first.
BOOST_AUTO_TEST_CASE(the_map_and_one_who_quits)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::invite(anna, bella, "Bella");
            SocialBench::group_of(bella, 1);
            anna.send(Opcode::CMSG_LOGOUT_REQUEST);
            BOOST_REQUIRE(anna.wait_for(Opcode::SMSG_LOGOUT_RESPONSE).has_value());
            bench.kill_map();
            BOOST_TEST(anna.comes_out());
            BOOST_TEST(bella.comes_out());
            BOOST_TEST(eventually([&] { return bench.people() == 0; }, 5s));
            bench.start_map();
            bench.wait_for_worlds();
            bench.enter(bella);
            BOOST_TEST(!SocialBench::group_of(bella, 1).list.members[0].online);
            std::this_thread::sleep_for(1500ms); // longer than a party waits for a leader that is cut
            bench.enter(anna);
            BOOST_TEST(SocialBench::group_of(anna, 1).list.leader == bench.guid(version, "Anna"));
        }
    }
}

// Nobody is put out; who speaks is told to wait. Back, everything is as it was: the friends, the channel, its owner, its password.
BOOST_AUTO_TEST_CASE(the_social_service)
{
    SocialBench bench;
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            auto& anna = bench.in_world(version, "Anna");
            auto& bella = bench.in_world(version, "Bella");
            SocialBench::friends(anna);
            SocialBench::join(anna, 0, "Tea", "milk");
            SocialBench::join(anna, 1, "General - Elwynn Forest");
            BOOST_TEST(SocialBench::notice(anna).channel == "Tea");
            BOOST_TEST(SocialBench::notice(anna).channel == "General - Elwynn Forest");
            SocialBench::join(bella, 0, "Tea", "milk");
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_joined);
            BOOST_TEST(SocialBench::notice(anna).notice == ChannelNotice::joined);

            bench.kill_social();
            SocialBench::talk(anna, ChatType::CHAT_MSG_SAY, "Hello around");
            BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_SAY).text == "Hello around");
            SocialBench::whisper(anna, "Bella", "lost");
            VersionOf const scope{version};
            BOOST_TEST(anna.wait_for(client::write_chat_refusal(client::ChatRestriction::throttled).opcode).has_value());
            SocialBench::join(bella, 0, "Other");
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::throttled);
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_left); // its client gives the place back
            BOOST_TEST(SocialBench::who(anna).empty());

            bench.start_social();
            SocialBench::friends(anna); // given again
            BOOST_REQUIRE(eventually([&] { return bench.people() >= 2; }));
            SocialBench::whisper(anna, "Bella", "Back?");
            BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER).text == "Back?");
            SocialBench::talk(bella, ChatType::CHAT_MSG_CHANNEL, "Still here", "Tea");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_CHANNEL).text == "Still here");
            SocialBench::talk(anna, ChatType::CHAT_MSG_CHANNEL, "Here too", "General - Elwynn Forest");
            BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_CHANNEL).text == "Here too");
            // Its owner, and its password.
            anna.send(Opcode::CMSG_CHANNEL_KICK, client::write_channel_request({.channel = "Tea", .argument = "Bella"}, true));
            auto const first = SocialBench::notice(bella); // nothing was said of all that came back
            BOOST_TEST(first.notice == ChannelNotice::player_kicked);
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::you_left);
            SocialBench::join(bella, 0, "Tea");
            BOOST_TEST(SocialBench::notice(bella).notice == ChannelNotice::wrong_password);
        }
    }
}

// Its players are at their characters, and nobody believes them there; back in, they are heard again.
BOOST_AUTO_TEST_CASE(the_map)
{
    SocialBench bench;
    auto& anna = bench.in_world(Expansion::wotlk, "Anna");
    auto& bella = bench.in_world(Expansion::wotlk, "Bella");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 2; }));
    bench.kill_map();
    BOOST_TEST(anna.comes_out());
    BOOST_TEST(bella.comes_out());
    BOOST_TEST(eventually([&] { return bench.people() == 0; }, 5s));
    bench.start_map();
    bench.wait_for_worlds();
    bench.enter(anna);
    bench.enter(bella);
    SocialBench::whisper(anna, "Bella", "Again");
    BOOST_TEST(SocialBench::line(bella, ChatType::CHAT_MSG_WHISPER).text == "Again");
}

BOOST_AUTO_TEST_CASE(the_relay)
{
    SocialBench bench;
    bench.in_world(Expansion::tbc, "Anna");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 1; }));
    bench.kill_relay();
    BOOST_TEST(eventually([&] { return bench.people() == 0; })); // its map lets it go
    bench.start_relay();
    bench.wait_for_worlds(); // until then its realm is offline for the players
    bench.wait_until_linked();
    auto again = bench.player(Expansion::tbc, PlayBench::account_of(Expansion::tbc, "Anna"));
    BOOST_REQUIRE((again.enter().code == ResponseCode::AUTH_OK));
    bench.enter(again);
    BOOST_TEST((SocialBench::who(again) == std::vector<std::string>{"Anna"}));
}

// What a player writes to the game masters is said to those who play, and to nobody else.
BOOST_AUTO_TEST_CASE(a_ticket_is_said_to_the_game_masters)
{
    SocialBench bench;
    auto& gina = bench.master_in_world(Expansion::tbc, "Gina");
    auto& anna = bench.in_world(Expansion::tbc, "Anna");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 2; }));
    {
        VersionOf const scope{Expansion::tbc};
        anna.send(Opcode::CMSG_GMTICKET_CREATE, client::write_ticket_create({.map = 0, .x = 1, .y = 2, .z = 3, .text = "help"}));
    }
    BOOST_TEST(anna.wait_for(Opcode::SMSG_GMTICKET_CREATE).has_value());
    BOOST_TEST(SocialBench::line(gina, ChatType::CHAT_MSG_SYSTEM).text == "Ticket 1 of Anna is new.");
    SocialBench::whisper(gina, "Anna", "coming");
    for (;;)
    {
        auto const body = anna.wait_for(Opcode::SMSG_MESSAGECHAT);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{Expansion::tbc};
        auto const line = client::read_chat_line(Opcode::SMSG_MESSAGECHAT, *body).value();
        BOOST_TEST(!line.text.contains("Ticket"));
        if (line.type == ChatType::CHAT_MSG_WHISPER)
            break;
    }
}

// No friend is added while nobody can write it; the players, whom the fall of the store puts out, find theirs again.
BOOST_AUTO_TEST_CASE(the_store)
{
    SocialBench bench;
    auto& anna = bench.in_world(Expansion::wotlk, "Anna");
    bench.in_world(Expansion::wotlk, "Bella");
    SocialBench::add_friend(anna, "Bella");
    BOOST_TEST(SocialBench::friend_status(anna).result == FriendResult::added_online);
    bench.stop_store();
    BOOST_REQUIRE(eventually([&] { return bench.social_status().at("store").as_string() != "connected"; }));
    bench.start_store();
    bench.wait_for_worlds();
    bench.wait_until_linked();
    BOOST_TEST(anna.comes_out());
    BOOST_REQUIRE(eventually([&] {
        auto const list = anna.list();
        return list && !list->empty();
    }));
    bench.enter(anna);
    BOOST_TEST((SocialBench::friends(anna) == std::vector{bench.guid(Expansion::wotlk, "Bella")}));
}

BOOST_AUTO_TEST_SUITE_END()
