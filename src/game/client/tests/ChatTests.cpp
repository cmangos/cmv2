// SPDX-License-Identifier: MIT
// The chat and its channels, in every version: the requests read bounded, the lines and the notices as the official servers
// wrote them (the players' names replaced).
#include "game/client/Languages.h"
#include "game/client/packets/Channel.h"
#include "game/client/packets/Chat.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;

BOOST_AUTO_TEST_SUITE(chat)

BOOST_AUTO_TEST_CASE(a_chat_line_is_read_and_written_in_every_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            // The client's line: its type by the version's number; a whisper's receiver before its text.
            auto const say = write_chat_request({ChatType::CHAT_MSG_SAY, 7, {}, "salut"});
            BOOST_TEST_REQUIRE(say.has_value());
            BOOST_TEST(say->front() == *wire(ChatType::CHAT_MSG_SAY));
            auto const read = read_chat_request(*say);
            BOOST_TEST_REQUIRE(read.has_value());
            BOOST_TEST((read->type == ChatType::CHAT_MSG_SAY));
            BOOST_TEST(read->language == 7u);
            BOOST_TEST(read->text == "salut");
            auto const whisper = write_chat_request({ChatType::CHAT_MSG_WHISPER, 7, "Bob", "psst"});
            auto const heard = read_chat_request(*whisper);
            BOOST_TEST_REQUIRE(heard.has_value());
            BOOST_TEST(heard->target == "Bob");
            BOOST_TEST(heard->text == "psst");
            // Refused: a type the version lacks, bytes after the text, a text without its end, one too long.
            std::vector<std::uint8_t> wrong = *say;
            wrong[0] = 0xEE;
            BOOST_TEST(!read_chat_request(wrong).has_value());
            wrong = *say;
            wrong.push_back(0);
            BOOST_TEST(!read_chat_request(wrong).has_value());
            wrong = *say;
            wrong.pop_back();
            BOOST_TEST(!read_chat_request(wrong).has_value());
            auto const huge = write_chat_request(
                {ChatType::CHAT_MSG_SAY, 7, {}, std::string(max_chat_read + 1, 'a')});
            BOOST_TEST(!read_chat_request(*huge).has_value());

            // The server's line, read back; a GM's with its name (2.4.3 and later).
            ChatLine line{ChatType::CHAT_MSG_YELL, 7, 42, {}, 42, "a l'aide", chat_tag::afk, {}};
            auto const written = write_chat_line(line);
            BOOST_TEST_REQUIRE(written.has_value());
            BOOST_TEST((written->opcode == Opcode::SMSG_MESSAGECHAT));
            auto const back = read_chat_line(written->opcode, written->body);
            BOOST_TEST_REQUIRE(back.has_value());
            BOOST_TEST((back->type == ChatType::CHAT_MSG_YELL));
            BOOST_TEST(back->sender == 42u);
            BOOST_TEST(back->target == 42u);
            BOOST_TEST(back->text == "a l'aide");
            BOOST_TEST(back->tag == chat_tag::afk);
            line.gm_name = "Abcde";
            auto const gm = write_chat_line(line);
            BOOST_TEST_REQUIRE(gm.has_value());
            BOOST_TEST((gm->opcode == (version == Expansion::classic ? Opcode::SMSG_MESSAGECHAT
                                                                     : Opcode::SMSG_GM_MESSAGECHAT)));
            auto const gm_back = read_chat_line(gm->opcode, gm->body);
            BOOST_TEST_REQUIRE(gm_back.has_value());
            BOOST_TEST(gm_back->text == "a l'aide");
            BOOST_TEST(gm_back->gm_name == (version == Expansion::classic ? "" : "Abcde"));
            // A channel's line: its name (1.12.1: before the sender, with its rank).
            auto const in_channel = write_chat_line({ChatType::CHAT_MSG_CHANNEL, 7, 42, "rp", 0, "x", 0, {}});
            BOOST_TEST_REQUIRE(in_channel.has_value());
            auto const channel_back = read_chat_line(in_channel->opcode, in_channel->body);
            BOOST_TEST_REQUIRE(channel_back.has_value());
            BOOST_TEST(channel_back->channel == "rp");
            BOOST_TEST(channel_back->sender == 42u);
            BOOST_TEST(channel_back->text == "x");
            // Not written yet: a monster's.
            BOOST_TEST(!write_chat_line({ChatType::CHAT_MSG_MONSTER_SAY, 0, 1, {}, 0, "x", 0, {}}).has_value());
        }
    }

    // 2.4.3, byte for byte as the official servers wrote a say (theirs had the sender's realm where ours has 0);
    // 1.12.1: the sender twice, no realm.
    std::vector<std::uint8_t> const tbc_say{0x01, 0x07, 0, 0, 0, 0xd9, 0x0a, 0xa3, 0x01, 0, 0, 0, 0, 0, 0, 0, 0,
                                            0xd9, 0x0a, 0xa3, 0x01, 0, 0, 0, 0, 0x03, 0, 0, 0, 'o', 'k', 0, 0x00};
    {
        ScopedVersion scope{Expansion::tbc};
        auto const said = write_chat_line({ChatType::CHAT_MSG_SAY, 7, 0x1a30ad9, {}, 0x1a30ad9, "ok", 0, {}});
        BOOST_TEST(said->body == tbc_say, boost::test_tools::per_element());
    }
    {
        ScopedVersion scope{Expansion::classic};
        std::vector<std::uint8_t> const classic_say{0x00, 0x07, 0, 0, 0, 0xd9, 0x0a, 0xa3, 0x01, 0, 0, 0, 0,
                                                    0xd9, 0x0a, 0xa3, 0x01, 0, 0, 0, 0, 0x03, 0, 0, 0, 'o', 'k', 0, 0x00};
        auto const said = write_chat_line({ChatType::CHAT_MSG_SAY, 7, 0x1a30ad9, {}, 0x1a30ad9, "ok", 0, {}});
        BOOST_TEST(said->body == classic_say, boost::test_tools::per_element());
    }
}

BOOST_AUTO_TEST_CASE(a_line_is_cut_at_255_characters_never_inside_one)
{
    BOOST_TEST(cut_chat_text(std::string(255, 'a')).size() == 255u);
    BOOST_TEST(cut_chat_text(std::string(300, 'a')).size() == 255u);
    std::string accents;
    for (int i = 0; i < 256; ++i)
        accents += "\xE2\x82\xAC"; // the euro sign: 3 bytes
    BOOST_TEST(cut_chat_text(accents).size() == 765u);
    BOOST_TEST(cut_chat_text("").empty());
}

BOOST_AUTO_TEST_CASE(a_command_is_a_sign_then_another_character)
{
    // `.` or `!`, then another character; never `..`, `!!`, nor the sign alone.
    for (auto const text : {".help", "!help", ".!", "!.", ".x"})
        BOOST_TEST(is_chat_command(text), text);
    for (auto const text : {".", "!", "..", "!!", "...", "..help", "!!help", "ok.", "", " .help"})
        BOOST_TEST(!is_chat_command(text), text);
    // Read in nine types (ten with 3.3.5a's party leader); never in a channel, a raid warning, a battleground, AFK.
    for (auto const type : {ChatType::CHAT_MSG_SAY, ChatType::CHAT_MSG_YELL, ChatType::CHAT_MSG_EMOTE,
                            ChatType::CHAT_MSG_WHISPER, ChatType::CHAT_MSG_PARTY, ChatType::CHAT_MSG_PARTY_LEADER,
                            ChatType::CHAT_MSG_RAID, ChatType::CHAT_MSG_RAID_LEADER, ChatType::CHAT_MSG_GUILD,
                            ChatType::CHAT_MSG_OFFICER})
        BOOST_TEST(reads_commands(type));
    for (auto const type : {ChatType::CHAT_MSG_CHANNEL, ChatType::CHAT_MSG_RAID_WARNING,
                            ChatType::CHAT_MSG_BATTLEGROUND, ChatType::CHAT_MSG_BATTLEGROUND_LEADER,
                            ChatType::CHAT_MSG_AFK, ChatType::CHAT_MSG_DND})
        BOOST_TEST(!reads_commands(type));
}

BOOST_AUTO_TEST_CASE(an_emote_is_written_as_the_official_servers_did)
{
    ScopedVersion scope{Expansion::tbc};
    // 2.4.1: Abcdef's text emote 8 at "Abcdef" (no sound), a creature's animation 273.
    std::vector<std::uint8_t> const text_emote{0xe4, 0xcd, 0x2d, 0, 0, 0, 0, 0, 0x08, 0, 0, 0, 0xff, 0xff, 0xff, 0xff,
                                               0x07, 0, 0, 0, 'A', 'b', 'c', 'd', 'e', 'f', 0};
    BOOST_TEST(write_text_emote({0x2dcde4, 8, 0xFFFFFFFF, "Abcdef"}) == text_emote, boost::test_tools::per_element());
    auto const line = read_text_emote_line(text_emote);
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST(line->target_name == "Abcdef");
    std::vector<std::uint8_t> const nobody{0x12, 0x2e, 0xcc, 0x01, 0, 0, 0, 0, 0x56, 0, 0, 0, 0xff, 0xff, 0xff, 0xff,
                                           0x01, 0, 0, 0, 0};
    BOOST_TEST(write_text_emote({0x1cc2e12, 0x56, 0xFFFFFFFF, ""}) == nobody, boost::test_tools::per_element());
    std::vector<std::uint8_t> const emote{0x11, 0x01, 0, 0, 0x28, 0x12, 0x00, 0x36, 0x62, 0x00, 0x30, 0xf1};
    BOOST_TEST(write_emote({0x111, 0xF130006236001228}) == emote, boost::test_tools::per_element());
    BOOST_TEST(read_emote_played(emote)->unit == 0xF130006236001228u);
    // The client's requests, read bounded.
    auto const asked = read_text_emote(write_text_emote_request({101, 3, 42}));
    BOOST_TEST_REQUIRE(asked.has_value());
    BOOST_TEST(asked->text_emote == 101u);
    BOOST_TEST(asked->sound == 3u);
    BOOST_TEST(asked->target == 42u);
    BOOST_TEST(!read_text_emote(std::vector<std::uint8_t>(15, 0)).has_value());
    BOOST_TEST(read_emote(write_emote_request(3)).value() == 3u);
    BOOST_TEST(!read_emote(std::vector<std::uint8_t>(5, 0)).has_value());
    BOOST_TEST(read_stand_state(write_stand_state_request(8)).value() == 8u);
    BOOST_TEST(!read_stand_state(std::vector<std::uint8_t>(1, 1)).has_value());
    BOOST_TEST(read_notification(write_notification("Unknown language")).value() == "Unknown language");
}

BOOST_AUTO_TEST_CASE(a_channel_is_asked_and_told_in_every_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            bool const tbc = version != Expansion::classic;
            // The client's join (1.12.1: no number, no flags) and leave, read back; refused: bytes after them, a name
            // of 128 bytes.
            // (The requests are read as views into their bodies: each body kept while it is read.)
            auto const join_body = write_channel_join({0, false, true, "rp", "secret"});
            auto const join = read_channel_join(join_body);
            BOOST_TEST_REQUIRE(join.has_value());
            BOOST_TEST(join->name == "rp");
            BOOST_TEST(join->password == "secret");
            BOOST_TEST(join->voice == tbc);
            auto too_much = write_channel_join({0, false, false, "rp", ""});
            too_much.push_back(0);
            BOOST_TEST(!read_channel_join(too_much).has_value());
            auto const long_name = write_channel_join({0, false, false, std::string(128, 'a'), ""});
            BOOST_TEST(!read_channel_join(long_name).has_value());
            auto const leave_body = write_channel_leave({0, "rp"});
            auto const leave = read_channel_leave(leave_body);
            BOOST_TEST_REQUIRE(leave.has_value());
            BOOST_TEST(leave->name == "rp");
            // A request names the channel, and a player (or a password) when it is one of those.
            auto const kick_body = write_channel_request({"rp", "Bobby"}, true);
            auto const kick = read_channel_request(kick_body, true);
            BOOST_TEST_REQUIRE(kick.has_value());
            BOOST_TEST(kick->channel == "rp");
            BOOST_TEST(kick->argument == "Bobby");
            BOOST_TEST(!read_channel_request(kick_body, false).has_value());
            auto const list_body = write_channel_request({"rp", {}}, false);
            BOOST_TEST(read_channel_request(list_body, false)->channel == "rp");

            // Every notice reads back with what it carries.
            for (std::uint8_t n = 0; n <= static_cast<std::uint8_t>(ChannelNotice::not_in_lfg); ++n)
            {
                ChannelNotify notify;
                notify.notice = static_cast<ChannelNotice>(n);
                notify.channel = "rp";
                auto const body = notice_body(notify.notice);
                if (body == NoticeBody::player || body == NoticeBody::two_players || body == NoticeBody::mode)
                    notify.player = 42;
                if (body == NoticeBody::two_players)
                    notify.other = 43;
                if (body == NoticeBody::name)
                    notify.name = "Bobby";
                if (body == NoticeBody::mode)
                {
                    notify.before = member_flags::owner | member_flags::voiced;
                    notify.after = member_flags::owner;
                }
                if (body == NoticeBody::you_joined)
                    notify.flags = channel_flags::custom;
                if (body == NoticeBody::you_left && tbc)
                    notify.suspended = true;
                auto const written = write_channel_notify(notify);
                if (!notice_present(notify.notice))
                {
                    BOOST_TEST(!written.has_value());
                    continue;
                }
                BOOST_TEST_REQUIRE(written.has_value());
                auto const back = read_channel_notify(*written);
                BOOST_TEST_REQUIRE(back.has_value(), int{n});
                BOOST_TEST(back->channel == "rp");
                BOOST_TEST(back->player == notify.player);
                BOOST_TEST(back->other == notify.other);
                BOOST_TEST(back->name == notify.name);
                BOOST_TEST(back->before == notify.before);
                BOOST_TEST(back->after == notify.after);
                BOOST_TEST(back->flags == notify.flags);
                BOOST_TEST(back->suspended == notify.suspended);
            }
            BOOST_TEST(notice_present(ChannelNotice::not_in_area) == tbc);

            // The list: the pane's byte since TBC.
            auto const list = read_channel_list(write_channel_list(
                {true, "rp", channel_flags::custom, {{42, member_flags::owner}, {43, member_flags::voiced}}}));
            BOOST_TEST_REQUIRE(list.has_value());
            BOOST_TEST(list->display == tbc);
            BOOST_TEST(list->members.size() == 2u);
            BOOST_TEST(list->members[1].guid == 43u);
            BOOST_TEST(list->members[1].flags == member_flags::voiced);
        }
    }

    ScopedVersion scope{Expansion::tbc};
    // 2.4.1, byte for byte: the client's join of General (automatic, no voice, no password), the server's
    // YOU_JOINED (flags 0x18, number 1, 0), Trade suspended outside a city, the count of General, a line of Trade.
    auto const general_join = from_hex("01000000010047656E6572616C202D2053746F726D77696E6420436974790000");
    auto const join = read_channel_join(general_join);
    BOOST_TEST_REQUIRE(join.has_value());
    BOOST_TEST(join->number == 1u);
    BOOST_TEST(join->automatic);
    BOOST_TEST(!join->voice);
    BOOST_TEST(join->name == "General - Stormwind City");
    BOOST_TEST(join->password.empty());
    BOOST_TEST(write_channel_join(*join) == general_join, boost::test_tools::per_element());

    auto const you_joined = from_hex("0247656E6572616C202D2053746F726D77696E64204369747900180100000000000000");
    ChannelNotify joined;
    joined.notice = ChannelNotice::you_joined;
    joined.channel = "General - Stormwind City";
    joined.flags = channel_flags::general | channel_flags::not_lfg;
    joined.number = 1;
    BOOST_TEST(write_channel_notify(joined).value() == you_joined, boost::test_tools::per_element());

    auto const suspended = from_hex("035472616465202D2043697479000200000001");
    ChannelNotify left;
    left.notice = ChannelNotice::you_left;
    left.channel = "Trade - City";
    left.number = 2;
    left.suspended = true;
    BOOST_TEST(write_channel_notify(left).value() == suspended, boost::test_tools::per_element());

    auto const count_asked = from_hex("47656E6572616C202D2053746F726D77696E64204369747900");
    BOOST_TEST(read_channel_request(count_asked, false)->channel == "General - Stormwind City");
    auto const count = from_hex("47656E6572616C202D2053746F726D77696E642043697479001865000000");
    BOOST_TEST(write_channel_member_count({"General - Stormwind City", 0x18, 0x65}) == count,
               boost::test_tools::per_element());

    // A channel's line: the sender named again as its target.
    auto const trade = from_hex("110000000020E72C0000000000000000005472616465202D20436974790020E72C000000000009000000"
                             "6C6F6C2050574E440000");
    auto const line = write_chat_line({ChatType::CHAT_MSG_CHANNEL, 0, 0x2ce720, "Trade - City", 0x2ce720, "lol PWND",
                                       0, {}});
    BOOST_TEST_REQUIRE(line.has_value());
    BOOST_TEST(line->body == trade, boost::test_tools::per_element());
}

// The tag: bits, but one value in 1.12.1, where a game master is 3.
BOOST_AUTO_TEST_CASE(a_tag_is_a_value_in_1_12_1)
{
    using namespace chat_tag;
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const classic = version == Expansion::classic;
            auto const told = [](std::uint8_t tag) {
                return int{write_chat_line({ChatType::CHAT_MSG_SAY, 7, 42, {}, 42, "x", tag, {}}).value().body.back()};
            };
            BOOST_TEST(told(0) == 0);
            BOOST_TEST(told(afk) == 1);
            BOOST_TEST(told(dnd) == 2);
            BOOST_TEST(told(gm) == (classic ? 3 : 4));
            BOOST_TEST(told(afk | dnd) == (classic ? 1 : 3));
            BOOST_TEST(told(afk | gm) == (classic ? 3 : 5));
            for (std::uint8_t const tag : {afk, dnd, gm})
            {
                auto const line = write_chat_line({ChatType::CHAT_MSG_SAY, 7, 42, {}, 42, "x", tag, {}}).value();
                BOOST_TEST(int{read_chat_line(line.opcode, line.body).value().tag} == int{tag});
            }
        }
}

// 3.3.5a's leader of a party says 0x33 where the others say 0x02.
BOOST_AUTO_TEST_CASE(the_leader_of_a_party_speaks_as_such_in_3_3_5a)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const wotlk = version == Expansion::wotlk;
            auto const asked = read_chat_request(from_hex("3300000007000000686900"));
            BOOST_TEST((asked && asked->type == ChatType::CHAT_MSG_PARTY_LEADER) == wotlk);
            auto const line = write_chat_line({ChatType::CHAT_MSG_PARTY_LEADER, 7, 42, {}, 0, "hi", 0, {}});
            BOOST_TEST_REQUIRE(line.has_value() == wotlk);
            if (!line)
                continue;
            BOOST_TEST(line->body.front() == 0x33U);
            BOOST_TEST(read_chat_line(line->opcode, line->body).value().text == "hi");
        }
}

// An add-on's message goes whole, as long as its client can send one; past what 1.12.1's can hold, never.
BOOST_AUTO_TEST_CASE(an_addons_message_is_whole_or_refused)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            std::size_t const most = version == Expansion::classic ? 2047 : 2999;
            auto const told = [](std::string const& text, std::uint32_t language) {
                return write_chat_line({ChatType::CHAT_MSG_PARTY, language, 42, {}, 0, text, 0, {}});
            };
            std::string const longest = "Prefix\t" + std::string(most - 7, 'a');
            auto const line = told(longest, language_addon);
            BOOST_TEST_REQUIRE(line.has_value());
            BOOST_TEST(read_chat_line(line->opcode, line->body).value().text == longest);
            BOOST_TEST(!told(longest + 'a', language_addon).has_value());
            auto const request = write_chat_request({ChatType::CHAT_MSG_PARTY, language_addon, {}, longest}).value();
            BOOST_TEST(read_chat_request(request).value().text.size() == most);
        }
}

// Why a line was refused: 1.12.1's own packet says nothing of it.
BOOST_AUTO_TEST_CASE(a_line_refused_says_why_in_every_version)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const classic = version == Expansion::classic;
            for (auto const kind : {ChatRestriction::throttled, ChatRestriction::squelched})
            {
                auto const refusal = write_chat_refusal(kind);
                BOOST_TEST((refusal.opcode == (classic ? Opcode::SMSG_NOTIFICATION : Opcode::SMSG_CHAT_RESTRICTED)));
                if (classic)
                    BOOST_TEST(!read_notification(refusal.body).value().empty());
                else
                    BOOST_TEST((read_chat_restricted(refusal.body).value() == kind));
            }
            auto const plain = write_chat_refusal(ChatRestriction::restricted);
            BOOST_TEST((plain.opcode == Opcode::SMSG_CHAT_RESTRICTED));
            BOOST_TEST(plain.body.size() == (classic ? 0U : 1U));
            BOOST_TEST((read_chat_restricted(plain.body).value() == ChatRestriction::restricted));
            BOOST_TEST(write_chat_restricted(ChatRestriction::squelched).size() == (classic ? 0U : 1U));
        }
}

BOOST_AUTO_TEST_SUITE_END()
