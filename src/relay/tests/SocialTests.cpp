// SPDX-License-Identifier: MIT
// What the players say from afar, translated: no network. The packets are read back as each client reads them.
#define BOOST_TEST_MODULE relay_social
#include <boost/test/included/unit_test.hpp>

#include "relay/Channels.h"
#include "relay/Chat.h"
#include "relay/People.h"
#include "relay/Social.h"
#include "relay/ZoneNames.h"

#include "game/client/Languages.h"
#include "game/client/Version.h"
#include "game/client/packets/Channel.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/People.h"

#include <cm/link/Codec.h>
#include <cm/link/Text.h>

using namespace cm;
using namespace cm::relay;
using namespace std::chrono_literals;
namespace msg = link::msg;
namespace lists = client::contact_lists;
using client::ChannelNotice;
using client::ChatType;
using client::FriendResult;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using Numbers = std::vector<std::uint32_t>;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::FriendResult)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::ChannelNotice)

namespace
{

constexpr std::uint32_t elwynn = 12;
constexpr std::uint32_t westfall = 40;
constexpr std::uint32_t city = 3459;

gamedata::GameChannels const& names()
{
    static auto const made = gamedata::GameChannels::of(Expansion::tbc, {{1, 0x3}, {2, 0x3B}, {22, 0x10003}, {25, 0x20032}, {26, 0x40001}},
        {{elwynn, 0, true}, {westfall, 0, true}, {city, 0x200, true}},
        {{"enUS", {{1, "General - %s"}, {2, "Trade - %s"}, {22, "LocalDefense - %s"}, {25, "GuildRecruitment - %s"}, {26, "LookingForGroup"}}, {},
             {{elwynn, "Elwynn Forest"}, {westfall, "Westfall"}, {city, "City"}}},
            {"frFR", {{1, "Général - %s"}}, {}, {{elwynn, "Forêt d'Elwynn"}, {westfall, "Marche de l'Ouest"}}}}).value();
    return made;
}

Numbers numbers(std::vector<msg::ChannelRef> const& channels)
{
    Numbers out;
    for (auto const& one : channels)
        out.push_back(one.game);
    return out;
}

msg::ChannelEvent event(msg::ChannelEventKind kind, std::uint32_t number, std::uint32_t zone, bool suspended = false)
{
    msg::ChannelEvent e;
    e.kind = kind;
    e.channel = {number, zone, {}};
    e.suspended = suspended;
    return e;
}

msg::ContactEvent result(msg::ContactResult what, std::string name = {}, std::vector<msg::Contact> contacts = {})
{
    return {{}, msg::ContactEventKind::result, what, std::move(name), std::move(contacts)};
}

constexpr std::uint8_t voiced = client::member_flags::voiced;
constexpr std::uint8_t owner = client::member_flags::owner | client::member_flags::moderator | voiced;

} // namespace

BOOST_AUTO_TEST_SUITE(chat)

BOOST_AUTO_TEST_CASE(a_text_is_made_fit_for_the_link)
{
    // 255 characters, never half of one.
    std::string const long_text(300, 'a');
    BOOST_TEST(chat_text(long_text).size() == 255U);
    std::string accents;
    for (int i = 0; i < 300; ++i)
        accents += "\xC3\xA9"; // é
    BOOST_TEST(chat_text(accents).size() == 510U);
    // Bytes that start no character, a NUL: '?' each, counted as characters; what is left is valid for the link.
    std::string broken = "a\xC3\xA9";
    broken += std::string(400, '\x80');
    broken += '\0';
    auto const fit = chat_text(broken);
    BOOST_TEST(link::is_valid_text(fit));
    BOOST_TEST(fit.size() == 255U + 1U); // a, é (2 bytes), 253 '?'
    BOOST_TEST(fit.starts_with("a\xC3\xA9?"));
    // A target: within its bound, valid.
    auto const target = chat_target(std::string(200, '\xFF'));
    BOOST_TEST(target.size() == msg::max_chat_target);
    BOOST_TEST(link::is_valid_text(target));
}

// Threat meters, maps of a guild: numbers, not texts.
BOOST_AUTO_TEST_CASE(an_add_on_is_given_the_bytes_that_another_sent)
{
    std::string every = "LGP\t";
    for (int byte = 1; byte < 256; ++byte)
        every += static_cast<char>(byte);
    auto const kept = addon_text(every);
    BOOST_REQUIRE(kept.size() == 255U);
    BOOST_TEST((std::string{kept.begin(), kept.end()} == every.substr(0, 255)));
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        auto const sent = link::encode(msg::AddonEvent{{}, msg::ChatType::party, {4211, "Ana"}, kept});
        BOOST_REQUIRE(sent.has_value());
        auto const packet = render(link::decode<msg::AddonEvent>(*sent).value()).value().value();
        auto const line = client::read_chat_line(packet.opcode, packet.body).value();
        BOOST_TEST((line.text == every.substr(0, 255)));
        BOOST_TEST(line.language == client::language_addon);
    }
    // Without a TAB: as it is too.
    BOOST_TEST((addon_text("ping") == std::vector<std::uint8_t>{'p', 'i', 'n', 'g'}));
}

BOOST_AUTO_TEST_CASE(each_type_has_its_route)
{
    for (auto const type : {ChatType::CHAT_MSG_WHISPER, ChatType::CHAT_MSG_PARTY, ChatType::CHAT_MSG_RAID,
                            ChatType::CHAT_MSG_RAID_LEADER, ChatType::CHAT_MSG_RAID_WARNING, ChatType::CHAT_MSG_GUILD,
                            ChatType::CHAT_MSG_OFFICER})
    {
        BOOST_TEST((chat_route(type) == ChatRoute::social));
        BOOST_TEST(social_type(type).has_value());
        BOOST_TEST((client_type(*social_type(type)) == type));
    }
    for (auto const type : {ChatType::CHAT_MSG_SAY, ChatType::CHAT_MSG_YELL, ChatType::CHAT_MSG_EMOTE,
                            ChatType::CHAT_MSG_AFK, ChatType::CHAT_MSG_DND, ChatType::CHAT_MSG_BATTLEGROUND,
                            ChatType::CHAT_MSG_BATTLEGROUND_LEADER})
        BOOST_TEST((chat_route(type) == ChatRoute::map));
    BOOST_TEST((chat_route(ChatType::CHAT_MSG_CHANNEL) == ChatRoute::channel));
    BOOST_TEST((chat_route(ChatType::CHAT_MSG_SYSTEM) == ChatRoute::none));
    BOOST_TEST(addon_type(ChatType::CHAT_MSG_WHISPER));
    BOOST_TEST(addon_type(ChatType::CHAT_MSG_GUILD));
    BOOST_TEST(!addon_type(ChatType::CHAT_MSG_OFFICER));
    BOOST_TEST(!addon_type(ChatType::CHAT_MSG_SAY));
}

BOOST_AUTO_TEST_CASE(the_eleventh_message_in_a_second_silences_ten_seconds)
{
    FloodRules const rules;
    FloodGuard guard;
    auto const t0 = std::chrono::steady_clock::time_point{} + 1000s;
    // 10 messages in 900 ms: nothing.
    for (int i = 0; i < 10; ++i)
        BOOST_TEST(!guard.count(t0 + i * 100ms, rules));
    BOOST_TEST(!guard.silent(t0 + 900ms).has_value());
    // The 11th within the second: delivered, and silent for 10 s from it.
    BOOST_TEST(guard.count(t0 + 950ms, rules));
    BOOST_TEST(guard.silent(t0 + 951ms).has_value());
    BOOST_TEST(guard.silent(t0 + 951ms)->count() == 10);
    BOOST_TEST(guard.silent(t0 + 10s)->count() == 1);
    BOOST_TEST(!guard.silent(t0 + 950ms + 10s).has_value());
}

// Nobody says when a silence is over.
BOOST_AUTO_TEST_CASE(a_silence_counts_down)
{
    KnownAccount known;
    known.fact.mute_remaining_s = 60;
    BOOST_TEST(known.now(known.at + 1500ms).mute_remaining_s == 59u);
    BOOST_TEST(known.now(known.at + 60s).mute_remaining_s == 0u);
    BOOST_TEST(known.now(known.at + 1h).mute_remaining_s == 0u);
}

BOOST_AUTO_TEST_CASE(the_window_slides_across_the_clocks_seconds)
{
    FloodRules const rules;
    // 10 messages a second, steadily: never silent.
    FloodGuard steady;
    auto const t0 = std::chrono::steady_clock::time_point{} + 1000s;
    for (int i = 0; i < 100; ++i)
        BOOST_TEST(!steady.count(t0 + i * 100ms, rules));
    // 11 in 600 ms, across a second of the clock (from .7 to 1.3): silent.
    FloodGuard burst;
    for (int i = 0; i < 10; ++i)
        BOOST_TEST(!burst.count(t0 + 700ms + i * 60ms, rules));
    BOOST_TEST(burst.count(t0 + 1300ms, rules));
}

BOOST_AUTO_TEST_CASE(the_services_events_as_the_client_shows_them)
{
    VersionOf const scope{Expansion::tbc};
    msg::Speaker const ana{4211, "Ana", false, false, true}; // busy
    // A whisper: language 0, its sender's GUID, the DND tag.
    auto whisper = render(msg::ChatEvent{{}, msg::ChatEventType::whisper, 0, ana, "salut", {}});
    BOOST_TEST_REQUIRE(whisper.has_value());
    BOOST_TEST_REQUIRE(whisper->has_value());
    BOOST_TEST(((*whisper)->opcode == Opcode::SMSG_MESSAGECHAT));
    auto line = client::read_chat_line((*whisper)->opcode, (*whisper)->body);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST((line->type == ChatType::CHAT_MSG_WHISPER));
    BOOST_TEST(line->sender == 4211U);
    BOOST_TEST(line->text == "salut");
    BOOST_TEST(line->tag == client::chat_tag::dnd);
    // Its inform: no tag.
    auto inform = render(msg::ChatEvent{{}, msg::ChatEventType::whisper_inform, 0, ana, "salut", {}});
    line = client::read_chat_line((**inform).opcode, (**inform).body);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST((line->type == ChatType::CHAT_MSG_WHISPER_INFORM));
    BOOST_TEST(line->tag == 0U);
    // The away message.
    auto away = render(msg::ChatEvent{{}, msg::ChatEventType::dnd, 0, ana, "busy", {}});
    line = client::read_chat_line((**away).opcode, (**away).body);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST((line->type == ChatType::CHAT_MSG_DND));
    BOOST_TEST(line->text == "busy");
    // A game master's guild line: its own packet, with its name.
    msg::Speaker const momo{4212, "Momo", true, false, false};
    auto guild = render(msg::ChatEvent{{}, msg::ChatEventType::guild, 0, momo, "hello", {}});
    BOOST_TEST(((**guild).opcode == Opcode::SMSG_GM_MESSAGECHAT));
    line = client::read_chat_line((**guild).opcode, (**guild).body);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST(line->gm_name == "Momo");
    BOOST_TEST(line->tag == client::chat_tag::gm);
    // A channel's is not written here: each client has its own name of it.
    auto channel = render(msg::ChatEvent{{}, msg::ChatEventType::channel, 7, ana, "x", {0, 0, "rp"}});
    BOOST_TEST_REQUIRE(channel.has_value());
    BOOST_TEST(!channel->has_value());
    // An add-on's: language −1, "prefix TAB text", never the game master's packet.
    auto addon = render(msg::AddonEvent{{}, msg::ChatType::whisper, momo, addon_text("DBM\tpull 10")});
    BOOST_TEST(((**addon).opcode == Opcode::SMSG_MESSAGECHAT));
    line = client::read_chat_line((**addon).opcode, (**addon).body);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST(line->language == client::language_addon);
    BOOST_TEST(line->text == "DBM\tpull 10");
    // The notices: the client's texts where it has them.
    auto const not_found = render(msg::SystemEvent{{}, msg::SystemKind::player_not_found, "Nobody", 0});
    BOOST_TEST((not_found->opcode == Opcode::SMSG_CHAT_PLAYER_NOT_FOUND));
    BOOST_TEST(*client::read_chat_player_not_found(not_found->body) == "Nobody");
    BOOST_TEST((render(msg::SystemEvent{{}, msg::SystemKind::wrong_faction, {}, 0})->opcode ==
                Opcode::SMSG_CHAT_WRONG_FACTION));
    auto const muted = render(msg::SystemEvent{{}, msg::SystemKind::muted, {}, 60000});
    BOOST_TEST((muted->opcode == Opcode::SMSG_CHAT_RESTRICTED));
    BOOST_TEST((*client::read_chat_restricted(muted->body) == client::ChatRestriction::squelched));
    auto const unavailable = render(msg::SystemEvent{{}, msg::SystemKind::chat_unavailable, {}, 0});
    BOOST_TEST((*client::read_chat_restricted(unavailable->body) == client::ChatRestriction::throttled));
    auto const language = render(msg::SystemEvent{{}, msg::SystemKind::language_not_known, {}, 0});
    BOOST_TEST((language->opcode == Opcode::SMSG_NOTIFICATION));
}

BOOST_AUTO_TEST_CASE(who_is_in_no_group_is_told_so_in_3_3_5a)
{
    using Bytes = std::vector<std::uint8_t>;
    auto const told = [](msg::ChatType type) { return render(msg::SystemEvent{{}, msg::SystemKind::not_in_group, {}, 0, type}); };
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        VersionOf const scope{version};
        BOOST_TEST(!told(msg::ChatType::party).has_value());
    }
    VersionOf const scope{Expansion::wotlk};
    BOOST_TEST((told(msg::ChatType::party).value().opcode == Opcode::SMSG_CHAT_NOT_IN_PARTY));
    BOOST_TEST((told(msg::ChatType::party)->body == Bytes{2, 0, 0, 0})); // as the official servers
    BOOST_TEST((told(msg::ChatType::raid)->body == Bytes{3, 0, 0, 0}));
    BOOST_TEST((told(msg::ChatType::raid_leader)->body == Bytes{0x27, 0, 0, 0}));
    BOOST_TEST((client::read_chat_not_in_party(told(msg::ChatType::raid)->body).value() == ChatType::CHAT_MSG_RAID));
}

// As the official servers of 3.x answer who speaks to a guild and is not heard; the older clients have the same words.
BOOST_AUTO_TEST_CASE(who_is_not_heard_by_a_guild_is_told_why)
{
    using Bytes = std::vector<std::uint8_t>;
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        for (auto const type : {msg::ChatType::guild, msg::ChatType::officer})
        {
            auto const none = render(msg::SystemEvent{{}, msg::SystemKind::not_in_group, {}, 0, type}).value();
            BOOST_TEST((none.opcode == Opcode::SMSG_GUILD_COMMAND_RESULT));
            BOOST_TEST((none.body == Bytes{13, 0, 0, 0, 0, 9, 0, 0, 0}));
            auto const mute = render(msg::SystemEvent{{}, msg::SystemKind::not_in_group, "Tea", 0, type}).value();
            BOOST_TEST((mute.opcode == Opcode::SMSG_GUILD_COMMAND_RESULT));
            BOOST_TEST((mute.body == Bytes{13, 0, 0, 0, 'T', 'e', 'a', 0, 8, 0, 0, 0}));
        }
    }
}

// 1.12.1 says one thing for every refusal: what it is, it is told in words.
BOOST_AUTO_TEST_CASE(what_each_client_is_told_of_a_refusal)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        auto const muted = render(msg::SystemEvent{{}, msg::SystemKind::muted, {}, 60000}).value();
        auto const wait = chat_unavailable();
        BOOST_TEST((muted.opcode == (version == Expansion::classic ? Opcode::SMSG_NOTIFICATION : Opcode::SMSG_CHAT_RESTRICTED)));
        BOOST_TEST((muted.body != wait.body));
        // For too many lines, its own words where it has them.
        auto const flood = too_much(10s);
        if (version == Expansion::classic)
        {
            BOOST_TEST((flood.opcode == Opcode::SMSG_NOTIFICATION));
            BOOST_TEST(client::read_notification(flood.body).value() == "You must wait 10 Second(s) before speaking again.");
        }
        else
        {
            BOOST_TEST((flood.opcode == Opcode::SMSG_CHAT_RESTRICTED));
            BOOST_TEST((client::read_chat_restricted(flood.body).value() == client::ChatRestriction::throttled));
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(people)

BOOST_AUTO_TEST_CASE(a_who_is_translated)
{
    VersionOf const scope{Expansion::tbc};
    ContactSession session;
    auto const ask = [&](client::WhoRequest const& request) {
        return people_request(Opcode::CMSG_WHO, client::write_who_request(request), session, false);
    };
    // As the client writes no filter: none.
    auto const any = std::get<msg::WhoQuery>(ask({}));
    BOOST_TEST((any == msg::WhoQuery{}));
    auto const all = std::get<msg::WhoQuery>(ask({10, 20, "a", "b", 1U << 4, 1U << 9, {12}, {"x", "y"}}));
    BOOST_TEST(all.level_min == 10U);
    BOOST_TEST(all.level_max == 20U);
    BOOST_TEST(all.races == 1U << 4);
    BOOST_TEST(all.classes == 1U << 9);
    BOOST_TEST((all.zones == std::vector<std::uint32_t>{12}));
    BOOST_TEST((all.words == std::vector<msg::WhoWord>{{"x", {}}, {"y", {}}}));
    // A race the client does not know (mask 0), a level 0, a level past every one: nobody, never "any".
    for (auto const& nobody : {client::WhoRequest{0, 100, {}, {}, 0, 0xFFFFFFFF, {}, {}},
                               client::WhoRequest{0, 100, {}, {}, 0xFFFFFFFF, 0, {}, {}},
                               client::WhoRequest{0, 0, {}, {}, 0xFFFFFFFF, 0xFFFFFFFF, {}, {}},
                               client::WhoRequest{300, 300, {}, {}, 0xFFFFFFFF, 0xFFFFFFFF, {}, {}}})
    {
        auto const answer = std::get<ChatPacket>(ask(nobody));
        BOOST_TEST((answer.opcode == Opcode::SMSG_WHO));
        BOOST_TEST(client::read_who(answer.body)->lines.empty());
    }
    // A GUID that is no character's never reaches the link.
    for (std::uint64_t const guid : {std::uint64_t{0}, std::uint64_t{0x80000000}, std::uint64_t{0x100000001}})
        BOOST_TEST(people_request(Opcode::CMSG_DEL_FRIEND, client::write_contact_change({guid, {}}, false),
                                         session, false)
                       .index() == 0U);
}

// The zones, as this client names them.
BOOST_AUTO_TEST_CASE(a_word_of_a_who_may_be_a_zone_s)
{
    ZoneNames const zones{{{{14, "Durotar"}, {210, "Icecrown"}, {4812, "Icecrown Citadel"}}, {{14, "Durotar"}, {210, "La Couronne de glace"}}}};
    BOOST_TEST((zones.with("ICECROWN", 0) == Numbers{210, 4812}));
    BOOST_TEST(zones.with("icecrown", 1).empty());
    BOOST_TEST((zones.with("couronne", 1) == Numbers{210}));
    BOOST_TEST((zones.with("rot", 1) == Numbers{14}));
    BOOST_TEST((zones.with("couronne", {}) == Numbers{210})); // not known: any
    BOOST_TEST((zones.with("durotar", {}) == Numbers{14}));
    VersionOf const scope{Expansion::wotlk};
    ContactSession session;
    client::WhoRequest request;
    request.words = {"glace", "bob"};
    auto const query = std::get<msg::WhoQuery>(
        people_request(Opcode::CMSG_WHO, client::write_who_request(request), session, false, [&](std::string_view word) { return zones.with(word, 1); }));
    BOOST_TEST((query.words == std::vector<msg::WhoWord>{{"glace", {210}}, {"bob", {}}}));
}

BOOST_AUTO_TEST_CASE(a_friend_s_news_as_3_3_5a_shows_them)
{
    using Bytes = std::vector<std::uint8_t>;
    using K = msg::ContactEventKind;
    msg::Contact bob;
    bob.guid = 42;
    bob.online = true;
    bob.zone = 4613;
    auto const told = [&](K kind) {
        ContactSession session;
        return render(msg::ContactEvent{{}, kind, {}, {}, {bob}}, session);
    };
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        VersionOf const scope{version};
        BOOST_TEST(told(K::moved).empty());
        BOOST_TEST(told(K::away).empty());
    }
    VersionOf const scope{Expansion::wotlk};
    BOOST_TEST((told(K::moved).at(0).body == Bytes{27, 42, 0, 0, 0, 0, 0, 0, 0, 0x05, 0x12, 0, 0}));
    BOOST_TEST((told(K::away).at(0).body == Bytes{26, 42, 0, 0, 0, 0, 0, 0, 0, 1}));
    bob.afk = true;
    BOOST_TEST((told(K::away).at(0).body == Bytes{26, 42, 0, 0, 0, 0, 0, 0, 0, 3}));
    bob.afk = false;
    bob.dnd = true;
    BOOST_TEST((told(K::away).at(0).body == Bytes{26, 42, 0, 0, 0, 0, 0, 0, 0, 5}));
    BOOST_TEST(client::read_friend_status(told(K::moved).at(0).body)->zone == 4613U);
}

BOOST_AUTO_TEST_CASE(a_session_asks_so_often_and_no_more)
{
    PeopleLimits limits;
    auto const start = PeopleLimits::Clock::time_point{} + 1h;
    auto const who = [&](std::chrono::milliseconds at) { return limits.take(Opcode::CMSG_WHO, start + at, 5s); };
    BOOST_TEST(who(0ms));
    BOOST_TEST(!who(3000ms));
    BOOST_TEST(!who(4999ms));
    BOOST_TEST(who(5000ms)); // from the last served, not from those ignored
    BOOST_TEST(!who(9999ms));
    BOOST_TEST(limits.take(Opcode::CMSG_WHOIS, start + 9999ms, 5s)); // its own delay
    BOOST_TEST(!limits.take(Opcode::CMSG_WHOIS, start + 10s, 5s));

    // Its own rule: none is refused, or only after a minute.
    BOOST_TEST((limits.take(Opcode::CMSG_WHO, start + 9999ms, 0s) && limits.take(Opcode::CMSG_WHO, start + 9999ms, 0s)));
    BOOST_TEST((!limits.take(Opcode::CMSG_WHO, start + 69s, 1min) && limits.take(Opcode::CMSG_WHO, start + 70s, 1min)));

    // Changes and lists together, 10 in any second; the notes apart, 50.
    auto const change = [&](std::size_t i, std::chrono::milliseconds at) {
        constexpr std::array kinds{Opcode::CMSG_ADD_FRIEND, Opcode::CMSG_DEL_FRIEND, Opcode::CMSG_ADD_IGNORE,
                                   Opcode::CMSG_DEL_IGNORE, Opcode::CMSG_CONTACT_LIST};
        return limits.take(kinds[i % kinds.size()], start + at, 5s);
    };
    for (std::size_t i = 0; i < 10; ++i)
        BOOST_TEST(change(i, 100ms * i));
    BOOST_TEST(!change(0, 999ms));
    BOOST_TEST(change(0, 1000ms));
    BOOST_TEST(!change(0, 1099ms));
    int notes = 0;
    for (int i = 0; i < 60; ++i)
        notes += limits.take(Opcode::CMSG_SET_CONTACT_NOTES, start + 1ms * i, 5s) ? 1 : 0;
    BOOST_TEST(notes == 50);
}

BOOST_AUTO_TEST_CASE(the_services_results_as_the_client_shows_them)
{
    using R = msg::ContactResult;
    VersionOf const scope{Expansion::tbc};
    ContactSession session;
    auto const status = [&](msg::ContactEvent const& event) {
        auto const packets = render(event, session);
        BOOST_TEST_REQUIRE(packets.size() == 1U);
        BOOST_TEST_REQUIRE((packets[0].opcode == Opcode::SMSG_FRIEND_STATUS));
        return client::read_friend_status(packets[0].body).value();
    };
    msg::Contact bob;
    bob.guid = 42;
    bob.name = "Bob";
    bob.flags = msg::contact_flag::friend_;
    bob.note = "mage";
    BOOST_TEST(status(result(R::friend_added, "Bob", {bob})).result == FriendResult::added_offline);
    bob.online = true;
    bob.dnd = true;
    bob.zone = 12;
    bob.level = 5;
    auto const added = status(result(R::friend_added, "Bob", {bob}));
    BOOST_TEST(added.result == FriendResult::added_online);
    BOOST_TEST(added.guid == 42U);
    BOOST_TEST(added.note == "mage");
    BOOST_TEST(added.status == client::friend_presence::dnd);
    BOOST_TEST(added.level == 5U);
    BOOST_TEST(status(result(R::friends_full)).result == FriendResult::list_full);
    BOOST_TEST(status(result(R::ignores_full)).result == FriendResult::ignore_full);
    BOOST_TEST(status(result(R::wrong_faction)).result == FriendResult::enemy);
    BOOST_TEST(render(result(R::note_set, "Bob", {bob}), session).empty());

    // `self` and `not_found`: a friend's or an ignore's, by the request they answer.
    session.asked({msg::ContactVerb::add_ignore, 0, 0, {}});
    session.asked({msg::ContactVerb::add_friend, 0, 0, {}});
    BOOST_TEST(status(result(R::self)).result == FriendResult::ignore_self);
    BOOST_TEST(status(result(R::self)).result == FriendResult::self);
    session.asked({msg::ContactVerb::add_ignore, 0, 0, {}});
    BOOST_TEST(status(result(R::not_found)).result == FriendResult::ignore_not_found);
    BOOST_TEST(status(result(R::not_found)).result == FriendResult::not_found);
    // No friend any more, but its client still shows it: removed there.
    session.asked({msg::ContactVerb::remove_friend, 77, 0, {}});
    auto const removed = status(result(R::not_friend));
    BOOST_TEST(removed.result == FriendResult::removed);
    BOOST_TEST(removed.guid == 77U);
    // Unavailable: said, but for a list.
    session.asked({msg::ContactVerb::list, 0, lists::friends, {}});
    BOOST_TEST(render(result(R::unavailable), session).empty());
    // Its client's request crosses the relay's at the entry: every list, then the friends alone.
    session.asked({msg::ContactVerb::list, 0, lists::all, {}});
    session.asked({msg::ContactVerb::list, 0, lists::friends, {}});
    for (auto const expected : {lists::all, lists::friends})
    {
        auto const packets = render(msg::ContactEvent{{}, msg::ContactEventKind::list, {}, {}, {bob}}, session);
        BOOST_TEST_REQUIRE(packets.size() == 1U);
        BOOST_TEST(client::read_contact_list(packets[0].body)->lists == expected);
    }
    BOOST_TEST(status(result(R::unavailable)).result == FriendResult::error);
    BOOST_TEST(static_cast<int>(FriendResult::error) > 27); // 3.3.5a gives a meaning to 26 and 27

    // the social service names the character only: the relay's own line; with its GUID, the client's.
    auto const line = [&](msg::ContactEvent const& event) {
        auto const packets = render(event, session);
        BOOST_TEST_REQUIRE(packets.size() == 1U);
        return client::read_chat_line(packets[0].opcode, packets[0].body).value();
    };
    BOOST_TEST(line(result(R::already_friend, "Bob")).text == "Bob is already your friend.");
    BOOST_TEST(status(result(R::already_friend, "Bob", {bob})).result == FriendResult::already);
    BOOST_TEST(line(result(R::ignoring_you, "Bob")).text == "Bob is ignoring you.");
    auto const ignoring = line(result(R::ignoring_you, "Bob", {bob}));
    BOOST_TEST((ignoring.type == ChatType::CHAT_MSG_IGNORED));
    BOOST_TEST(ignoring.sender == 42U);

    // The notices: a free text only.
    msg::AnnounceEvent notice;
    BOOST_TEST(!render(notice).has_value());
    notice.text = "Hello";
    BOOST_TEST((render(notice)->opcode == Opcode::SMSG_MESSAGECHAT));
    notice.kind = msg::AnnounceKind::server;
    auto const server = render(notice);
    BOOST_TEST((server->opcode == Opcode::SMSG_SERVER_MESSAGE));
    BOOST_TEST(client::read_server_text(server->body).value() == "Hello");
    notice.text_id = 7;
    BOOST_TEST(!render(notice).has_value());

    // 1.12.1: a list is two packets.
    VersionOf const classic{Expansion::classic};
    ContactSession old;
    auto const both = render(msg::ContactEvent{{}, msg::ContactEventKind::list, {}, {}, {bob}}, old);
    BOOST_TEST_REQUIRE(both.size() == 2U);
    BOOST_TEST((both[0].opcode == Opcode::SMSG_FRIEND_LIST));
    BOOST_TEST((both[1].opcode == Opcode::SMSG_IGNORE_LIST));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(channels)

BOOST_AUTO_TEST_CASE(a_session_keeps_the_names_its_client_gave)
{
    VersionOf const scope{Expansion::tbc};
    ChannelTable table;
    // A custom channel by the client's spelling, whatever the social service's; unknown, by the name given.
    BOOST_TEST(table.joining(0, "RolePlay"));
    BOOST_TEST(table.channel("roleplay").name == "RolePlay");
    BOOST_TEST(table.channel("roleplay").game == 0u);
    BOOST_TEST(table.channel("other").name == "other");
    BOOST_TEST(*table.name(msg::ChannelRef{0, 0, "ROLEPLAY"}) == "RolePlay");
    BOOST_TEST(*table.name(msg::ChannelRef{0, 0, "nothere"}) == "nothere");
    // A channel of the game by its number, the client's name both ways.
    BOOST_TEST(table.joining(1, "Général - Forêt d'Elwynn"));
    BOOST_TEST(table.channel("général - forêt d'elwynn").game == 1u);
    BOOST_TEST(*table.name(msg::ChannelRef{1, 12, {}}) == "Général - Forêt d'Elwynn");
    BOOST_TEST(!table.name(msg::ChannelRef{2, 0, {}}).has_value());
    // Answered: held; refused, or left: dropped (the client frees its slot); suspended: kept.
    msg::ChannelEvent event;
    event.kind = msg::ChannelEventKind::you_joined;
    event.channel = {0, 0, "roleplay"};
    table.apply(event);
    BOOST_TEST((table.entries().front().state == ChannelTable::State::joined));
    event.kind = msg::ChannelEventKind::you_left;
    event.channel = {1, 12, {}};
    event.suspended = true;
    table.apply(event);
    BOOST_TEST(table.entries().size() == 2u);
    event.suspended = false;
    table.apply(event);
    BOOST_TEST(table.entries().size() == 1u);
    event.kind = msg::ChannelEventKind::wrong_password;
    event.channel = {0, 0, "ROLEPLAY"};
    table.apply(event);
    BOOST_TEST(table.entries().empty());
    // Joined without a join of its own: held under the social service's name. Bounded.
    event.kind = msg::ChannelEventKind::you_joined;
    event.channel = {0, 0, "Kept"};
    table.apply(event);
    BOOST_TEST(*table.name(msg::ChannelRef{0, 0, "kept"}) == "Kept");
    for (std::size_t i = 1; i < max_session_channels; ++i)
        BOOST_TEST(table.joining(0, "c" + std::to_string(i)));
    BOOST_TEST(!table.joining(0, "one too many"));
    BOOST_TEST(table.joining(0, "C1")); // held already
}

BOOST_AUTO_TEST_CASE(names_differ_by_case)
{
    BOOST_TEST(same_channel_name("Café", "CAFÉ"));
    BOOST_TEST(same_channel_name("Мир", "МИР"));
    BOOST_TEST(same_channel_name("Ёлка", "ёлка"));
    BOOST_TEST(!same_channel_name("Łódź", "łódź")); // Ł (U+0141): past what the social service folds, as it
    BOOST_TEST(!same_channel_name("Cafe", "Café"));
    BOOST_TEST(same_channel_name("A\xFF", "A\xFF"));
    BOOST_TEST(!same_channel_name("A\xFF", "a\xFF")); // no UTF-8: its bytes, as the social service keys it
    ChannelTable table;
    BOOST_TEST(table.joining(0, "café"));
    msg::ChannelEvent joined;
    joined.kind = msg::ChannelEventKind::you_joined;
    joined.channel = {0, 0, "CAFÉ"};
    table.apply(joined);
    BOOST_TEST_REQUIRE(table.entries().size() == 1u);
    BOOST_TEST((table.entries().front().state == ChannelTable::State::joined));
    BOOST_TEST(*table.name(joined.channel) == "café");
    // A join not answered: taken once old enough.
    auto const now = std::chrono::steady_clock::now();
    BOOST_TEST(table.joining(0, "late", now));
    BOOST_TEST(table.pending(msg::ChannelRef{0, 0, "LATE"}));
    BOOST_TEST(table.take_pending(now - join_answer_timeout).empty());
    auto const taken = table.take_pending(now);
    BOOST_TEST_REQUIRE(taken.size() == 1u);
    BOOST_TEST(taken.front().name == "late");
    BOOST_TEST(table.entries().size() == 1u);
}

BOOST_AUTO_TEST_CASE(events_are_rendered_as_the_client_reads_them)
{
    VersionOf const scope{Expansion::tbc};
    // The rights: owner and moderator as they are, 0x04 the right to chat (cleared when muted).
    BOOST_TEST(client_member_flags(0) == voiced);
    BOOST_TEST(client_member_flags(msg::channel_flag::owner | msg::channel_flag::moderator) == owner);
    BOOST_TEST(client_member_flags(msg::channel_flag::muted) == 0u);
    BOOST_TEST(client_member_flags(msg::channel_flag::moderator | msg::channel_flag::muted) ==
               client::member_flags::moderator);

    msg::ChannelEvent event;
    event.channel = {0, 0, "rp"};
    event.kind = msg::ChannelEventKind::you_joined;
    auto packet = render(event, "RP");
    BOOST_TEST_REQUIRE(packet.has_value());
    BOOST_TEST(packet->opcode == Opcode::SMSG_CHANNEL_NOTIFY);
    auto notify = client::read_channel_notify(packet->body);
    BOOST_TEST_REQUIRE(notify.has_value());
    BOOST_TEST(notify->notice == ChannelNotice::you_joined);
    BOOST_TEST(notify->channel == "RP");
    BOOST_TEST(notify->flags == client::channel_flags::custom);
    BOOST_TEST(notify->number == 0u);

    event.kind = msg::ChannelEventKind::mode_change;
    event.player = {42, "Bobby", msg::channel_flag::muted};
    event.old_flags = 0;
    notify = client::read_channel_notify(render(event, "rp")->body);
    BOOST_TEST(notify->notice == ChannelNotice::mode_change);
    BOOST_TEST(notify->player == 42u);
    BOOST_TEST(notify->before == voiced);
    BOOST_TEST(notify->after == 0u); // "Bobby lost chat permission."

    event.kind = msg::ChannelEventKind::player_kicked;
    event.other = {41, "Maria", msg::channel_flag::owner};
    notify = client::read_channel_notify(render(event, "rp")->body);
    BOOST_TEST(notify->player == 42u);
    BOOST_TEST(notify->other == 41u);

    event.kind = msg::ChannelEventKind::channel_owner;
    event.name.clear();
    BOOST_TEST(client::read_channel_notify(render(event, "rp")->body)->name == "Nobody");

    event.kind = msg::ChannelEventKind::list;
    event.members = {{41, "Maria", msg::channel_flag::owner | msg::channel_flag::moderator}, {42, "Bobby", 0}};
    packet = render(event, "rp");
    BOOST_TEST(packet->opcode == Opcode::SMSG_CHANNEL_LIST);
    auto const list = client::read_channel_list(packet->body);
    BOOST_TEST_REQUIRE(list.has_value());
    BOOST_TEST(!list->display);
    BOOST_TEST(list->flags == client::channel_flags::custom);
    BOOST_TEST_REQUIRE(list->members.size() == 2u);
    BOOST_TEST(list->members[0].flags == owner);
    BOOST_TEST(list->members[1].flags == voiced);

    event.kind = msg::ChannelEventKind::member_count;
    event.count = 7;
    packet = render(event, "rp");
    BOOST_TEST(packet->opcode == Opcode::SMSG_CHANNEL_MEMBER_COUNT);
    BOOST_TEST(client::read_channel_member_count(packet->body)->count == 7u);

    // A channel's line: the client's name of the channel, the sender as its target.
    msg::ChatEvent said;
    said.type = msg::ChatEventType::channel;
    said.language = 7;
    said.sender = {41, "Maria", false, true, false};
    said.text = "salut";
    said.channel = {0, 0, "rp"};
    auto const line = render_channel_line(said, "RP");
    BOOST_TEST_REQUIRE(line.has_value());
    auto const read = client::read_chat_line((*line)->opcode, (*line)->body);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->channel == "RP");
    BOOST_TEST(read->sender == 41u);
    BOOST_TEST(read->target == 41u);
    BOOST_TEST(read->tag == client::chat_tag::afk);

    // 18 requests with join and leave in 2.4.3; 16 in 1.12.1 (no count, no pane).
    BOOST_TEST(channel_opcodes().size() + 2 == 18u);
}

BOOST_AUTO_TEST_CASE(the_table_follows_the_zones_as_the_client_does)
{
    using K = msg::ChannelEventKind;
    VersionOf const scope{Expansion::tbc};
    auto const* const data = &names();
    ChannelTable table;
    // The answer to a join: the client's own name. Answered twice: nothing new (never the node's language).
    BOOST_TEST(table.joining(1, "Général - Forêt d'Elwynn"));
    BOOST_TEST((table.apply(event(K::you_joined, 1, elwynn), data) == "Général - Forêt d'Elwynn"));
    BOOST_TEST(!table.apply(event(K::you_joined, 1, elwynn), data).has_value());
    // Another zone: a renaming, held from now on both ways; the old name still understood, for a line sent meanwhile.
    BOOST_TEST((table.apply(event(K::you_joined, 1, westfall), data) == "General - Westfall"));
    BOOST_TEST(table.channel("general - westfall").game == 1U);
    BOOST_TEST((table.name({1, westfall, {}}) == "General - Westfall"));
    BOOST_TEST(table.channel("Général - Forêt d'Elwynn").game == 1U);
    BOOST_TEST(table.channel("General - Ironforge").game == 0U);
    // An area the files do not have, or no file: the slot keeps its name, nothing shown.
    BOOST_TEST(!table.apply(event(K::you_joined, 1, 9999), data).has_value());
    BOOST_TEST(!table.apply(event(K::you_joined, 1, elwynn)).has_value());
    BOOST_TEST((table.name({1, elwynn, {}}) == "General - Westfall"));
    // Trade asked outside the cities: nothing said, and no longer waited for; then a city.
    BOOST_TEST(table.joining(2, "Trade - Westfall"));
    BOOST_TEST(!table.apply(event(K::you_left, 2, 0, true), data).has_value());
    BOOST_TEST(!table.pending({2, 0, {}}));
    BOOST_TEST((table.apply(event(K::you_joined, 2, city), data) == "Trade - City"));
    // Out of it: told under the name held, once; back: told again, though its name is the same.
    BOOST_TEST((table.apply(event(K::you_left, 2, city, true), data) == "Trade - City"));
    BOOST_TEST(!table.apply(event(K::you_left, 2, city, true), data).has_value());
    BOOST_TEST((table.apply(event(K::you_joined, 2, city), data) == "Trade - City"));
    // Without the files, a slot that comes back is told under the name it had.
    BOOST_TEST((table.apply(event(K::you_left, 2, city, true)) == "Trade - City"));
    BOOST_TEST((table.apply(event(K::you_joined, 2, city)) == "Trade - City"));
    // Taken from it, or refused: the slot freed. A channel its client does not hold: nothing.
    BOOST_TEST((table.apply(event(K::you_left, 2, city), data) == "Trade - City"));
    BOOST_TEST(!table.apply(event(K::you_joined, 2, city), data).has_value());
    BOOST_TEST(table.joining(26, "LookingForGroup"));
    BOOST_TEST((table.apply(event(K::invalid_name, 26, 0), data) == "LookingForGroup"));
    BOOST_TEST(table.entries().size() == 1U);
}

BOOST_AUTO_TEST_CASE(a_join_that_waits_keeps_its_slot)
{
    using K = msg::ChannelEventKind;
    auto const* const data = &names();
    auto now = std::chrono::steady_clock::now();
    ChannelTable table;
    BOOST_TEST(!table.asks_due(now + 1h));
    BOOST_TEST(!table.requested_lately(now));
    // Whatever the social service cannot place for now: nothing said, the slot kept, never closed by the relay.
    for (auto const& [number, name] : {std::pair{1U, "Général - Forêt d'Elwynn"}, {2U, "Trade - Elwynn Forest"},
                                       {22U, "LocalDefense - Elwynn Forest"}, {26U, "LookingForGroup"}, {0U, "rp"}})
        BOOST_TEST(table.joining(number, name, now));
    BOOST_TEST(table.requested_lately(now + 2s));
    BOOST_TEST(!table.apply(event(K::not_in_lfg, 26, 0)).has_value());
    BOOST_TEST(!table.apply(event(K::not_in_area, 1, 0)).has_value());
    BOOST_TEST(!table.apply(event(K::throttled, 1, 0)).has_value());
    BOOST_TEST(!table.apply(event(K::you_left, 2, 0, true)).has_value());
    auto const closed = table.take_pending(ChannelTable::Time::max());
    BOOST_TEST_REQUIRE(closed.size() == 1U);
    BOOST_TEST(closed.front().name == "rp");
    // Asked again, less and less often; not what was refused, nor what is suspended.
    for (auto const delay : {5s, 10s, 20s, 40s, 60s, 60s})
    {
        BOOST_TEST(!table.asks_due(now + delay - 1ms));
        now += delay;
        BOOST_TEST_REQUIRE(table.asks_due(now));
        BOOST_TEST((numbers(table.take_asks(now)) == Numbers{1, 22}));
    }
    // Placed long after, by an ask of the relay's: under the name of where it is, not of where its client asked.
    BOOST_TEST((table.apply(event(K::you_joined, 1, westfall), data) == "General - Westfall"));
    now += 5s;
    BOOST_TEST(table.asks_due(now)); // 5 s again for the other
    BOOST_TEST((numbers(table.take_asks(now)) == Numbers{22}));
    BOOST_TEST(table.apply(event(K::you_joined, 22, elwynn), data).has_value());
    BOOST_TEST(table.take_asks(now + 1h).empty());
    BOOST_TEST(!table.asks_due(now + 2h));
    // A later you_joined fills the refused one, under its name.
    BOOST_TEST((table.apply(event(K::you_joined, 26, 0), data) == "LookingForGroup"));
}

BOOST_AUTO_TEST_CASE(a_new_link_asks_every_slot_and_shows_what_changed)
{
    using K = msg::ChannelEventKind;
    auto const* const data = &names();
    auto const now = std::chrono::steady_clock::now();
    ChannelTable table;
    for (auto const& [number, name] : {std::pair{1U, "Général - Forêt d'Elwynn"}, {2U, "Commerce - Forêt d'Elwynn"},
                                       {22U, "DéfenseLocale - Forêt d'Elwynn"}, {26U, "RechercheDeGroupe"}})
        BOOST_TEST(table.joining(number, name, now));
    BOOST_TEST(table.apply(event(K::you_joined, 1, elwynn), data).has_value());
    BOOST_TEST(!table.apply(event(K::you_left, 2, 0, true), data).has_value());
    BOOST_TEST(table.apply(event(K::you_joined, 22, elwynn), data).has_value());
    BOOST_TEST(!table.apply(event(K::not_in_lfg, 26, 0), data).has_value());

    auto const later = now + 1h;
    BOOST_TEST(table.take_asks(later).empty());
    table.new_link();
    BOOST_TEST(table.asks_due(later));
    BOOST_TEST((numbers(table.take_asks(later)) == Numbers{1, 2, 22, 26}));
    BOOST_TEST(table.requested_lately(later + 2s)); // their `chat_unavailable` is not the player's
    // Nothing changed for General: silent, its French name kept. the social service not ready: silent too, asked again.
    BOOST_TEST(!table.apply(event(K::you_joined, 1, elwynn), data).has_value());
    BOOST_TEST((table.name({1, elwynn, {}}) == "Général - Forêt d'Elwynn"));
    BOOST_TEST(!table.apply(event(K::not_in_area, 22, 0), data).has_value());
    BOOST_TEST(!table.apply(event(K::not_in_lfg, 26, 0), data).has_value());
    // What changed meanwhile: shown.
    BOOST_TEST((table.apply(event(K::you_joined, 2, city), data) == "Trade - City"));
    BOOST_TEST(table.asks_due(later + 5s));
    BOOST_TEST((numbers(table.take_asks(later + 5s)) == Numbers{22}));
    BOOST_TEST((table.apply(event(K::you_joined, 22, westfall), data) == "LocalDefense - Westfall"));
    table.new_link();
    BOOST_TEST(table.take_asks(later + 6s).size() == 4U);
    BOOST_TEST((table.apply(event(K::you_left, 2, 0, true), data) == "Trade - City"));
}

BOOST_AUTO_TEST_CASE(a_join_after_a_leave_always_wins)
{
    using K = msg::ChannelEventKind;
    auto const now = std::chrono::steady_clock::now();
    ChannelTable table;
    BOOST_TEST(table.joining(1, "General - Westfall", now));
    BOOST_TEST((table.leave(1, true, now) == "General - Westfall"));
    BOOST_TEST(!table.leave(1, true, now).has_value());
    BOOST_TEST(!table.pending({1, 0, {}}));
    BOOST_TEST(table.channel("General - Westfall").game == 0U);
    // Its join was on its way: not shown, nor the leave's own answer.
    BOOST_TEST(!table.apply(event(K::you_joined, 1, elwynn), nullptr, now).has_value());
    BOOST_TEST(!table.apply(event(K::you_left, 1, elwynn), nullptr, now).has_value());
    BOOST_TEST(table.entries().empty());
    // Join, leave, join, leave, join, all on their way: each leave's answer passed over, the last join held.
    for (int i = 0; i < 2; ++i)
    {
        BOOST_TEST(table.joining(1, "General - Westfall", now));
        BOOST_TEST(table.leave(1, true, now).has_value());
    }
    BOOST_TEST(table.joining(1, "General - Westfall", now));
    BOOST_TEST((table.apply(event(K::you_joined, 1, westfall), nullptr, now) == "General - Westfall"));
    for (int i = 0; i < 2; ++i)
    {
        BOOST_TEST(!table.apply(event(K::you_left, 1, westfall), nullptr, now).has_value());
        BOOST_TEST(!table.apply(event(K::you_joined, 1, westfall), nullptr, now).has_value());
    }
    BOOST_TEST((table.name({1, westfall, {}}) == "General - Westfall"));
    // The leave never answered (`chat_unavailable`, or its time over): the next you_left is the social service's own.
    BOOST_TEST(table.leave(1, true, now).has_value());
    BOOST_TEST(table.joining(1, "General - Westfall", now));
    BOOST_TEST(table.apply(event(K::you_joined, 1, westfall), nullptr, now).has_value());
    table.unavailable(now + 1s); // too soon to be about it
    BOOST_TEST(!table.apply(event(K::not_member, 1, westfall), nullptr, now + 1s).has_value());
    BOOST_TEST(table.leave(1, true, now).has_value());
    BOOST_TEST(table.joining(1, "General - Westfall", now));
    table.unavailable(now + 2s);
    BOOST_TEST(table.apply(event(K::you_left, 1, westfall), nullptr, now + 2s).has_value());
    BOOST_TEST(table.joining(1, "General - Westfall", now));
    BOOST_TEST(table.leave(1, true, now).has_value());
    BOOST_TEST(table.joining(1, "General - Westfall", now + 6s));
    BOOST_TEST(table.apply(event(K::you_left, 1, westfall), nullptr, now + 6s).has_value());
    BOOST_TEST(table.entries().empty());
}

BOOST_AUTO_TEST_CASE(a_join_just_asked_by_the_client_is_not_asked_again)
{
    using K = msg::ChannelEventKind;
    auto const* const data = &names();
    auto const now = std::chrono::steady_clock::now();
    ChannelTable table;
    BOOST_TEST(table.joining(22, "DéfenseLocale - Forêt d'Elwynn", now)); // on the last link: lost
    table.new_link();
    BOOST_TEST(table.joining(1, "Général - Forêt d'Elwynn", now + 1s));
    BOOST_TEST((numbers(table.take_asks(now + 2s)) == Numbers{22}));
    BOOST_TEST((table.apply(event(K::you_joined, 1, elwynn), data) == "Général - Forêt d'Elwynn"));
    // Never answered: asked again in its time.
    BOOST_TEST(table.joining(1, "Général - Forêt d'Elwynn", now + 3s));
    BOOST_TEST(!table.asks_due(now + 7s));
    BOOST_TEST(table.asks_due(now + 8s));
    BOOST_TEST((numbers(table.take_asks(now + 8s)) == Numbers{22, 1}));
}

BOOST_AUTO_TEST_CASE(a_leave_without_an_answer_is_sent_again)
{
    using K = msg::ChannelEventKind;
    auto const now = std::chrono::steady_clock::now();
    ChannelTable table;
    for (auto const number : {1U, 2U, 22U})
    {
        BOOST_TEST(table.joining(number, "channel " + std::to_string(number), now));
        BOOST_TEST(table.apply(event(K::you_joined, number, elwynn), nullptr, now).has_value());
        BOOST_TEST(table.leave(number, number != 22, now).has_value());
    }
    BOOST_TEST(table.take_leaves(now + 1s).empty()); // awaited
    // The link falls; 2 joined again meanwhile.
    BOOST_TEST(table.joining(2, "Trade", now + 1s));
    table.new_link();
    BOOST_TEST(table.asks_due(now + 2s));
    BOOST_TEST((table.take_leaves(now + 2s) == Numbers{1, 22}));
    BOOST_TEST((numbers(table.take_asks(now + 2s)) == Numbers{2}));
    BOOST_TEST(table.requested_lately(now + 3s));
    // Answered: forgotten. The other's presence is not known: sent again, then answered late.
    BOOST_TEST(!table.apply(event(K::not_member, 1, 0), nullptr, now + 3s).has_value());
    table.unavailable(now + 4s);
    BOOST_TEST(!table.asks_due(now + 6s));
    BOOST_TEST(table.asks_due(now + 7s));
    BOOST_TEST((table.take_leaves(now + 7s) == Numbers{22}));
    BOOST_TEST(!table.apply(event(K::you_left, 22, elwynn), nullptr, now + 20s).has_value());
    BOOST_TEST(table.entries().size() == 1U);
    table.new_link();
    BOOST_TEST(table.take_leaves(now + 30s).empty());
}

BOOST_AUTO_TEST_CASE(the_notices_of_the_official_servers)
{
    using K = msg::ChannelEventKind;
    VersionOf const scope{Expansion::tbc};
    auto const* const data = &names();
    auto const tail = [&](msg::ChannelEvent const& e, std::string const& name) {
        auto const packet = render(e, name, data);
        BOOST_TEST_REQUIRE(packet.has_value());
        return std::vector<std::uint8_t>{packet->body.begin() + static_cast<std::ptrdiff_t>(name.size() + 2),
                                         packet->body.end()};
    };
    using Bytes = std::vector<std::uint8_t>;
    BOOST_TEST((tail(event(K::you_joined, 1, elwynn), "General - Elwynn Forest") ==
                Bytes{0x18, 1, 0, 0, 0, 0, 0, 0, 0}));
    BOOST_TEST((tail(event(K::you_joined, 2, city), "Trade - City") == Bytes{0x3C, 2, 0, 0, 0, 0, 0, 0, 0}));
    BOOST_TEST((tail(event(K::you_joined, 22, elwynn), "LocalDefense - Elwynn Forest") ==
                Bytes{0x18, 22, 0, 0, 0, 0, 0, 0, 0}));
    BOOST_TEST((tail(event(K::you_left, 2, city, true), "Trade - City") == Bytes{2, 0, 0, 0, 1}));
    BOOST_TEST((tail(event(K::not_in_lfg, 26, 0), "LookingForGroup") == Bytes{}));
    // LookingForGroup's are 0x50. Unknown, or no file: 0x18.
    BOOST_TEST(client_channel_flags({26, 0, {}}, data) == 0x50U);
    BOOST_TEST(client_channel_flags({2, city, {}}) == 0x18U);
    // In 3.3.5a, one of the cities.
    auto const later = gamedata::GameChannels::of(Expansion::wotlk, {{26, 0x40039}}, {}, {{"enUS", {{26, "LookingForGroup"}}, {}, {}}}).value();
    BOOST_TEST(client_channel_flags({26, 0, {}}, &later) == 0x74U);
}

// Each client in its own language, all in the same General.
BOOST_AUTO_TEST_CASE(a_new_zone_is_named_as_its_client_speaks)
{
    using K = msg::ChannelEventKind;
    ChannelTable table;
    std::string const french = "Général - Forêt d'Elwynn";
    auto const said = names().find(french).value();
    BOOST_TEST(table.joining(said.number, french, {}, {}, {.zone = 0, .language = said.language}));
    BOOST_TEST((table.apply(event(K::you_joined, 1, elwynn), &names()) == french));
    BOOST_TEST((table.apply(event(K::you_joined, 1, westfall), &names()) == "Général - Marche de l'Ouest"));
}

// 1.12.1's client says where it is: so it is asked again for it.
BOOST_AUTO_TEST_CASE(the_zone_a_client_said_goes_with_what_is_asked_again)
{
    ChannelTable table;
    BOOST_TEST(table.joining(1, "General - Westfall", {}, {}, {.zone = westfall, .language = 0}));
    table.new_link();
    auto const asked = table.take_asks(ChannelTable::Time{} + 1h);
    BOOST_REQUIRE(asked.size() == 1U);
    BOOST_TEST(asked[0].zone == westfall);
}

// What a social service that starts again must be told of a player's own channel.
BOOST_AUTO_TEST_CASE(what_is_kept_of_ones_own_channel)
{
    using K = msg::ChannelEventKind;
    ChannelTable table{42};
    BOOST_TEST(table.joining(0, "Guildies", {}, "secret"));
    BOOST_TEST(table.own().empty()); // not in it yet
    auto told = [&](K kind, std::uint32_t who, std::uint8_t flags) {
        auto e = event(kind, 0, 0);
        e.channel.name = "guildies";
        e.player = {who, "Someone", flags};
        table.apply(e);
    };
    told(K::you_joined, 42, 0);
    BOOST_REQUIRE(table.own().size() == 1U);
    BOOST_TEST(table.own()[0].password == "secret");
    BOOST_TEST(table.own()[0].rights == 0);
    told(K::mode_change, 7, msg::channel_flag::owner); // another's
    BOOST_TEST(table.own()[0].rights == 0);
    told(K::mode_change, 42, msg::channel_flag::owner | msg::channel_flag::moderator);
    BOOST_TEST(table.own()[0].rights == (msg::channel_flag::owner | msg::channel_flag::moderator));
    // A new password, once it is done.
    table.new_password({0, 0, "GUILDIES"}, "other");
    BOOST_TEST(table.own()[0].password == "secret");
    told(K::password_changed, 7, 0);
    BOOST_TEST(table.own()[0].password == "secret");
    told(K::password_changed, 42, 0);
    BOOST_TEST(table.own()[0].password == "other");
    table.new_link(); // it stays in it
    BOOST_TEST(table.own().size() == 1U);
    BOOST_TEST(table.take_asks(ChannelTable::Time{} + 1h).empty());
    told(K::you_left, 42, 0);
    BOOST_TEST(table.own().empty());
}

BOOST_AUTO_TEST_SUITE_END()
