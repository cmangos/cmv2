// SPDX-License-Identifier: MIT
// The calendar, on SQLite or on the server of CM_TEST_ENGINE: who may do what, who sees what, and who hears of it.
#include "Game.h"

#include "vault/db/Calendar.h"
#include "vault/db/Contacts.h"
#include "vault/db/Guilds.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;
namespace flag = cm::link::msg::calendar_flag;
using Error = msg::CalendarError;
using Kind = msg::CalendarNewsKind;
using Rank = msg::GuestRank;
using Status = msg::GuestStatus;
using Verb = msg::CalendarVerb;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::CalendarError)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::CalendarNewsKind)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::GuestStatus)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::GuestRank)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::CalendarMade)

namespace
{

// The day and the month from 1, as people say them.
constexpr std::uint32_t at(std::uint32_t year, std::uint32_t month, std::uint32_t day, std::uint32_t hour, std::uint32_t minute = 0, std::uint32_t weekday = 0)
{
    return minute | hour << 6U | weekday << 11U | (day - 1) << 14U | (month - 1) << 20U | (year - 2000) << 24U;
}
constexpr std::uint32_t today = at(2027, 1, 15, 12, 0, 5); // a Friday

struct Agenda : Game
{
    std::int64_t account = 100;
    std::map<std::uint32_t, std::int64_t> accounts;
    std::uint32_t ana = one("Ana");
    std::uint32_t bea = one("Bea");
    std::uint32_t cid = one("Cid");
    std::uint32_t orc = one("Orc", 2);
    std::map<std::uint32_t, std::vector<msg::CalendarNews>> heard; // of the last request

    std::uint32_t one(std::string name, std::uint8_t race = 1)
    {
        auto wish = wanted(std::move(name), 3, ++account);
        wish.looks.race = race;
        auto const id = static_cast<std::uint32_t>(create_character(*db, wish, rules, now).value().id);
        accounts[id] = account;
        return id;
    }
    msg::CalendarNews ask(std::uint32_t who, msg::CalendarRequest request, bool two_sides = false)
    {
        if (request.now == 0)
            request.now = today;
        msg::CalendarAsk asked{.realm = 3, .account = static_cast<std::uint32_t>(accounts[who]), .character = who, .two_sides = two_sides, .request = std::move(request)};
        auto const done = ask_calendar(*db, asked);
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        BOOST_TEST(link::encode(*done).has_value()); // it can travel
        heard.clear();
        std::vector<msg::CalendarNews> answers;
        for (auto const& notice : done->notices)
            for (auto const to : notice.to)
            {
                heard[to].push_back(notice.news);
                if (notice.news.answer)
                {
                    BOOST_TEST(to == who);
                    answers.push_back(notice.news);
                }
            }
        BOOST_REQUIRE(answers.size() == 1U); // always one, and the last: its client does nothing more until then
        BOOST_TEST((heard[who].back() == answers.front()));
        return answers.front();
    }
    msg::CalendarNews ask(std::uint32_t who, Verb verb, std::uint32_t event = 0) { return ask(who, {.verb = verb, .event = event}); }
    static msg::CalendarEntry entry(std::string title = "Karazhan", std::uint32_t flags = flag::player, std::uint32_t time = at(2027, 1, 16, 20))
    {
        return {.title = std::move(title), .text = "Be there", .type = 1, .dungeon = 175, .time = time, .flags = flags};
    }
    msg::CalendarNews add(std::uint32_t who, msg::CalendarEntry it, std::vector<std::uint32_t> const& with = {})
    {
        msg::CalendarRequest request{.verb = Verb::add, .entry = std::move(it)};
        for (auto const guest : with)
            request.guests.push_back({.character = guest});
        return ask(who, std::move(request));
    }
    // Its number.
    std::uint32_t made(std::uint32_t who, msg::CalendarEntry it, std::vector<std::uint32_t> const& with = {})
    {
        auto const told = add(who, std::move(it), with);
        BOOST_REQUIRE(told.kind == Kind::opened);
        return told.entries.at(0).id;
    }
    msg::CalendarGuest guest(std::uint32_t event, std::uint32_t who)
    {
        auto const all = ask(ana, Verb::open, event).guests;
        auto const found = std::ranges::find(all, who, &msg::CalendarGuest::character);
        BOOST_REQUIRE(found != all.end());
        return *found;
    }
    msg::CalendarNews invite(std::uint32_t who, std::uint32_t event, std::string name, std::uint32_t flags = flag::player)
    {
        return ask(who, {.verb = Verb::invite, .event = event, .entry = {.flags = flags}, .name = std::move(name)});
    }
    std::uint32_t guild(std::uint32_t leader, std::vector<std::uint32_t> const& members)
    {
        auto const id = create_guild(*db, news, 3, "Them", leader, now).value().guild;
        for (auto const who : members)
            BOOST_REQUIRE(db->exec("INSERT INTO guild_member (character_id, guild_id, rank_index, joined_at) VALUES (?, ?, 4, ?)", who, id, now).has_value());
        return id;
    }
    std::vector<std::uint32_t> who_heard(Kind kind) const
    {
        std::vector<std::uint32_t> out;
        for (auto const& [who, all] : heard)
            if (std::ranges::contains(all, kind, &msg::CalendarNews::kind))
                out.push_back(who);
        return out;
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(calendar, Agenda)

BOOST_AUTO_TEST_CASE(a_moment)
{
    BOOST_TEST(calendar_time(at(2027, 1, 15, 12)).value_or(0) == today); // its weekday is put right
    BOOST_TEST(calendar_time(today | 7U << 11U).value_or(0) == today);
    BOOST_TEST(calendar_time(at(2028, 2, 29, 23, 59)).has_value());
    BOOST_TEST(!calendar_time(at(2027, 2, 29, 0)).has_value());
    BOOST_TEST(!calendar_time(at(2027, 13, 1, 0)).has_value());
    BOOST_TEST(!calendar_time(at(2027, 1, 1, 24)).has_value());
    BOOST_TEST(!calendar_time(at(2027, 1, 1, 0, 60)).has_value());
    BOOST_TEST(!calendar_time(0xFFFFFFFF).has_value());
}

BOOST_AUTO_TEST_CASE(an_event_and_those_who_are_invited)
{
    auto const told = add(ana, entry(), {bea, cid, orc, 9999, bea, ana});
    BOOST_TEST(told.kind == Kind::opened);
    BOOST_TEST(told.made == msg::CalendarMade::added);
    auto const& it = told.entries.at(0);
    BOOST_TEST(it.creator == ana);
    BOOST_TEST(it.text == "Be there");
    // Once each, and neither the other faction nor who does not exist.
    BOOST_REQUIRE(told.guests.size() == 3U);
    BOOST_TEST(told.guests[0].character == ana);
    BOOST_TEST(told.guests[0].status == Status::confirmed);
    BOOST_TEST(told.guests[0].rank == Rank::creator);
    BOOST_TEST(told.guests[0].answered_at == 0U);
    BOOST_TEST(told.guests[1].status == Status::invited);
    BOOST_TEST((who_heard(Kind::alert) == std::vector{ana, bea, cid})); // she too: it is how her client puts it in her calendar
    BOOST_TEST(heard[bea].at(0).guests.at(0).invite == told.guests[1].invite);
    BOOST_TEST(heard[bea].at(0).by == ana);

    // In a list, an event has its invitation beside it: her client drops the others.
    auto const list = ask(bea, Verb::list);
    BOOST_REQUIRE(list.entries.size() == 1U);
    BOOST_TEST(list.entries[0].text.empty());
    BOOST_REQUIRE(list.guests.size() == 1U);
    BOOST_TEST(list.guests[0].event == it.id);
    BOOST_TEST(list.guests[0].character == bea);
    BOOST_TEST(ask(bea, Verb::pending).count == 1U);
    BOOST_TEST(ask(ana, Verb::pending).count == 0U);
    BOOST_TEST(ask(orc, Verb::list).entries.empty());
    BOOST_TEST(ask(orc, Verb::open, it.id).error == Error::no_such_event); // not his to see
    BOOST_TEST(ask(bea, Verb::open, 999).error == Error::no_such_event);
}

BOOST_AUTO_TEST_CASE(what_cannot_be_added)
{
    BOOST_TEST(add(ana, entry("")).error == Error::needs_title);
    BOOST_TEST(add(ana, entry("  ")).error == Error::needs_title);
    BOOST_TEST(add(ana, entry("x", flag::player, at(2027, 1, 15, 12))).error == Error::passed); // now
    BOOST_TEST(add(ana, entry("x", flag::player, at(2027, 1, 15, 11, 59))).error == Error::passed);
    BOOST_TEST(add(ana, entry("x", flag::player, at(2027, 1, 15, 12, 1))).kind == Kind::opened);
    BOOST_TEST(add(ana, entry("x", flag::player, at(2027, 2, 30, 12))).error == Error::invalid_date);
    BOOST_TEST(add(ana, entry("x", flag::guild)).error == Error::not_in_guild);
    for (std::int64_t i = 1; i < max_events_of_a_player; ++i)
        BOOST_TEST(add(ana, entry()).kind == Kind::opened);
    BOOST_TEST(add(ana, entry()).error == Error::events_exceeded);
    // Those that are over do not count.
    BOOST_TEST(ask(ana, {.verb = Verb::add, .now = at(2027, 1, 17, 0), .entry = entry("x", flag::player, at(2027, 1, 18, 0))}).kind == Kind::opened);
}

BOOST_AUTO_TEST_CASE(they_answer)
{
    auto const id = made(ana, entry(), {bea, cid});
    auto const told = ask(bea, {.verb = Verb::answer, .event = id, .status = Status::accepted});
    BOOST_TEST(told.kind == Kind::status);
    BOOST_TEST(told.guests.at(0).status == Status::accepted);
    BOOST_TEST(told.guests.at(0).answered_at == today);
    BOOST_TEST((who_heard(Kind::status) == std::vector{ana, bea, cid}));
    BOOST_TEST(guest(id, bea).status == Status::accepted);
    BOOST_TEST(ask(bea, Verb::pending).count == 0U);
    BOOST_TEST(ask(bea, {.verb = Verb::answer, .event = id, .status = Status::confirmed}).error == Error::no_rights); // not hers to say
    BOOST_TEST(ask(ana, {.verb = Verb::answer, .event = id, .status = Status::declined}).error == Error::no_rights);
    BOOST_TEST(ask(orc, {.verb = Verb::answer, .event = id, .status = Status::accepted}).error == Error::no_such_event);
    BOOST_TEST(ask(cid, {.verb = Verb::answer, .now = at(2027, 1, 16, 20), .event = id, .status = Status::accepted}).error == Error::passed);
    BOOST_TEST(ask(cid, {.verb = Verb::pending, .now = at(2027, 1, 16, 20)}).count == 0U);

    auto closed = entry();
    closed.flags |= flag::locked;
    BOOST_TEST(ask(ana, {.verb = Verb::update, .event = id, .entry = closed}).kind == Kind::changed);
    BOOST_TEST(ask(cid, {.verb = Verb::answer, .event = id, .status = Status::accepted}).error == Error::locked);
    BOOST_TEST(ask(cid, Verb::pending).count == 0U);

    auto sure = entry();
    sure.flags |= flag::approves;
    auto const second = made(ana, sure, {bea});
    BOOST_TEST(ask(bea, {.verb = Verb::answer, .event = second, .status = Status::accepted}).guests.at(0).status == Status::confirmed);
}

BOOST_AUTO_TEST_CASE(one_more_is_invited)
{
    // While it is written: nothing is kept.
    auto const before = invite(ana, 0, "bEA");
    BOOST_TEST(before.kind == Kind::invited);
    BOOST_TEST(before.guests.at(0).character == bea);
    BOOST_TEST(before.guests.at(0).level == 12);
    BOOST_TEST(before.guests.at(0).invite == 0U);
    BOOST_TEST(heard.size() == 1U);
    BOOST_TEST(invite(ana, 0, "Nobody").error == Error::player_not_found);
    BOOST_TEST(invite(ana, 0, "Orc").error == Error::not_allied);
    BOOST_TEST(ask(ana, {.verb = Verb::invite, .name = "Orc"}, true).kind == Kind::invited); // a realm where they are together

    auto const id = made(ana, entry(), {bea});
    auto const told = invite(ana, id, "Cid");
    BOOST_TEST(told.kind == Kind::invited);
    BOOST_TEST(told.guests.at(0).invite != 0U);
    BOOST_TEST((who_heard(Kind::invited) == std::vector{ana, bea}));
    BOOST_TEST((who_heard(Kind::alert) == std::vector{cid}));
    auto const twice = invite(ana, id, "Cid");
    BOOST_TEST(twice.error == Error::already_invited);
    BOOST_TEST(twice.name == "Cid");
    BOOST_TEST(invite(bea, id, "Orc").error == Error::no_rights);
    auto const dan = one("Dan");
    BOOST_REQUIRE((write_contact(*db, {.realm = 3, .character = dan, .verb = msg::ContactWriteVerb::set_ignore, .contact = ana, .name = {}, .note = {}, .same_faction = false}).has_value()));
    BOOST_TEST(invite(ana, id, "Dan").error == Error::ignoring_you);
    BOOST_TEST(add(ana, entry(), {dan}).guests.size() == 1U);
}

BOOST_AUTO_TEST_CASE(moderators)
{
    auto const id = made(ana, entry(), {bea, cid});
    auto const its = [&](std::uint32_t who) { return guest(id, who).invite; };
    BOOST_TEST(ask(bea, {.verb = Verb::set_rank, .event = id, .invite = its(cid), .rank = Rank::moderator}).error == Error::no_rights);
    BOOST_TEST(ask(ana, {.verb = Verb::set_rank, .event = id, .invite = its(bea), .rank = Rank::creator}).error == Error::no_rights);
    BOOST_TEST(ask(ana, {.verb = Verb::set_rank, .event = id, .invite = 9999, .rank = Rank::moderator}).error == Error::no_such_invite);
    BOOST_TEST(ask(ana, {.verb = Verb::set_rank, .event = id, .invite = its(bea), .rank = Rank::moderator}).kind == Kind::rank);
    BOOST_TEST((who_heard(Kind::rank) == std::vector{ana, bea, cid}));
    BOOST_TEST(guest(id, bea).rank == Rank::moderator);
    // Now she may, but for who made it.
    BOOST_TEST(ask(bea, {.verb = Verb::set_status, .event = id, .invite = its(cid), .status = Status::standby}).kind == Kind::status);
    BOOST_TEST(guest(id, cid).status == Status::standby);
    BOOST_TEST(guest(id, cid).answered_at == 0U); // it is not his answer
    BOOST_TEST(ask(bea, {.verb = Verb::set_status, .event = id, .invite = its(cid), .status = Status::signed_up}).error == Error::no_rights);
    BOOST_TEST(ask(bea, {.verb = Verb::set_rank, .event = id, .invite = its(ana), .rank = Rank::player}).error == Error::no_rights);
    BOOST_TEST(ask(bea, {.verb = Verb::uninvite, .event = id, .invite = its(ana)}).error == Error::creator_stays);
    BOOST_TEST(ask(cid, {.verb = Verb::uninvite, .event = id, .invite = its(bea)}).error == Error::no_rights);
    auto later = entry("Later", flag::player | flag::guild, at(2027, 1, 20, 21));
    auto const changed = ask(bea, {.verb = Verb::update, .event = id, .entry = later});
    BOOST_TEST(changed.kind == Kind::changed);
    BOOST_TEST((who_heard(Kind::changed) == std::vector{ana, bea, cid}));
    BOOST_TEST(changed.old_time == calendar_time(at(2027, 1, 16, 20)).value());
    BOOST_TEST(changed.entries.at(0).title == "Later");
    BOOST_TEST(changed.entries.at(0).flags == flag::player); // it does not become a guild's
    BOOST_TEST(changed.entries.at(0).creator == ana);
    BOOST_TEST(ask(cid, {.verb = Verb::update, .event = id, .entry = later}).error == Error::no_rights);
    BOOST_TEST(ask(cid, Verb::remove, id).error == Error::no_rights);
    BOOST_TEST(ask(bea, Verb::remove, id).kind == Kind::removed);
    BOOST_TEST((who_heard(Kind::removed) == std::vector{ana, bea, cid}));
    BOOST_TEST(count("calendar_event") == 0);
    BOOST_TEST(count("calendar_invite") == 0);
}

BOOST_AUTO_TEST_CASE(who_goes_and_who_is_put_out)
{
    auto const id = made(ana, entry(), {bea, cid});
    auto const its = guest(id, cid).invite;
    auto const gone = ask(ana, {.verb = Verb::uninvite, .event = id, .invite = its});
    BOOST_TEST(gone.kind == Kind::uninvited);
    BOOST_TEST((who_heard(Kind::put_out) == std::vector{cid}));
    BOOST_TEST((who_heard(Kind::uninvited) == std::vector{ana, bea}));
    BOOST_TEST(ask(cid, Verb::list).entries.empty());
    BOOST_TEST(ask(bea, {.verb = Verb::uninvite, .event = id, .invite = guest(id, bea).invite}).kind == Kind::uninvited); // herself
    BOOST_TEST((who_heard(Kind::put_out) == std::vector{bea}));
    BOOST_TEST(count("calendar_invite") == 1);

    invite(ana, id, "Bea");
    BOOST_TEST(ask(bea, Verb::complain, id).kind == Kind::complained);
    BOOST_TEST((who_heard(Kind::uninvited) == std::vector{ana}));
    BOOST_TEST(ask(bea, Verb::list).entries.empty());
    BOOST_TEST(ask(ana, Verb::complain, id).error == Error::creator_stays);
}

BOOST_AUTO_TEST_CASE(a_copy)
{
    auto const id = made(ana, entry(), {bea, cid});
    (void)ask(ana, {.verb = Verb::set_rank, .event = id, .invite = guest(id, bea).invite, .rank = Rank::moderator});
    (void)ask(cid, {.verb = Verb::answer, .event = id, .status = Status::accepted});
    BOOST_TEST(ask(cid, {.verb = Verb::copy, .event = id, .entry = {.time = at(2027, 1, 23, 20)}}).error == Error::no_rights);
    BOOST_TEST(ask(ana, {.verb = Verb::copy, .event = id, .entry = {.time = at(2027, 1, 14, 20)}}).error == Error::passed);
    auto const told = ask(bea, {.verb = Verb::copy, .event = id, .entry = {.time = at(2027, 1, 23, 20)}});
    BOOST_TEST(told.made == msg::CalendarMade::copied);
    BOOST_TEST(told.entries.at(0).id != id);
    BOOST_TEST(told.entries.at(0).title == "Karazhan");
    BOOST_TEST(told.entries.at(0).text == "Be there");
    BOOST_TEST(told.entries.at(0).creator == bea);
    BOOST_REQUIRE(told.guests.size() == 3U);
    for (auto const& one : told.guests)
        BOOST_TEST(one.status == (one.character == bea ? Status::confirmed : Status::invited)); // they are asked again
    BOOST_TEST((who_heard(Kind::alert) == std::vector{ana, bea, cid}));
}

BOOST_AUTO_TEST_CASE(a_guild_and_its_members)
{
    auto const its = guild(ana, {bea, cid});
    auto const dan = one("Dan");
    BOOST_TEST(add(bea, entry("x", flag::guild)).error == Error::no_rights); // the last rank
    BOOST_TEST(add(ana, entry("raid", flag::guild), {bea, dan}).guests.size() == 2U); // its members sign up
    auto const id = heard[ana].back().entries.at(0).id;
    BOOST_REQUIRE(heard[bea].size() == 1U);
    auto const alert = heard[bea].front();
    BOOST_TEST(alert.kind == Kind::alert);
    BOOST_TEST(alert.guests.at(0).invite == 0U);
    BOOST_TEST(alert.guests.at(0).status == Status::not_signed_up);
    BOOST_TEST(alert.by == ana);
    BOOST_TEST(heard[dan].at(0).guests.at(0).status == Status::invited);
    BOOST_TEST(ask(bea, Verb::list).entries.at(0).guild == its);
    BOOST_TEST(ask(bea, Verb::list).guests.empty());
    BOOST_TEST(ask(bea, Verb::pending).count == 0U);
    BOOST_TEST(invite(ana, id, "Bea").error == Error::no_guild_invites);
    BOOST_TEST(invite(ana, 0, "Bea", flag::guild).error == Error::no_guild_invites);

    auto const signs = ask(bea, {.verb = Verb::sign_up, .event = id, .status = Status::signed_up});
    BOOST_TEST(signs.kind == Kind::invited);
    BOOST_TEST(signs.guests.at(0).status == Status::signed_up);
    BOOST_TEST(signs.guests.at(0).of_the_guild);
    BOOST_TEST(signs.guests.at(0).answered_at == today);
    BOOST_TEST((who_heard(Kind::invited) == std::vector{ana, bea, cid, dan}));
    BOOST_TEST(ask(bea, {.verb = Verb::sign_up, .event = id, .status = Status::signed_up}).error == Error::already_invited);
    BOOST_TEST(ask(cid, {.verb = Verb::sign_up, .event = id, .status = Status::tentative}).guests.at(0).status == Status::tentative);
    BOOST_TEST(ask(dan, {.verb = Verb::sign_up, .event = id, .status = Status::signed_up}).error == Error::invalid_sign_up);
    BOOST_TEST(ask(ana, {.verb = Verb::set_status, .event = id, .invite = guest(id, bea).invite, .status = Status::accepted}).error == Error::no_rights);
    BOOST_TEST(ask(ana, {.verb = Verb::set_status, .event = id, .invite = guest(id, bea).invite, .status = Status::confirmed}).kind == Kind::status);
    BOOST_TEST(ask(bea, Verb::list).guests.at(0).of_the_guild);

    auto const all = ask(ana, {.verb = Verb::members, .min_level = 1, .max_level = 80, .rank_index = 9});
    BOOST_TEST(all.kind == Kind::members);
    BOOST_TEST(all.guests.size() == 2U); // not herself
    BOOST_TEST(ask(ana, {.verb = Verb::members, .min_level = 13, .max_level = 80, .rank_index = 9}).guests.empty());
    BOOST_TEST(ask(bea, {.verb = Verb::members, .min_level = 1, .max_level = 80, .rank_index = 0}).guests.size() == 1U);
    BOOST_TEST(ask(dan, {.verb = Verb::members, .min_level = 1, .max_level = 80, .rank_index = 9}).error == Error::not_in_guild);

    // Who leaves the guild sees nothing more of it.
    BOOST_REQUIRE(guild_member_deleted(*db, news, cid, now).has_value());
    BOOST_TEST(ask(cid, Verb::list).entries.empty());
    BOOST_TEST(ask(cid, Verb::open, id).error == Error::no_such_event);
    BOOST_TEST(ask(dan, Verb::list).entries.size() == 1U);
    BOOST_REQUIRE(end_guild(*db, news, 3, its).has_value());
    BOOST_TEST(count("calendar_event") == 0);
    BOOST_TEST(count("calendar_invite") == 0);
}

BOOST_AUTO_TEST_CASE(an_announcement)
{
    guild(ana, {bea});
    auto const told = add(ana, entry("Meeting", flag::announcement | flag::guild), {bea});
    BOOST_TEST(told.kind == Kind::opened);
    BOOST_TEST(told.entries.at(0).flags == flag::announcement);
    BOOST_TEST(told.guests.empty());
    BOOST_TEST((who_heard(Kind::alert) == std::vector{ana, bea}));
    auto const id = told.entries.at(0).id;
    BOOST_TEST(ask(bea, Verb::open, id).kind == Kind::opened);
    BOOST_TEST(ask(bea, {.verb = Verb::sign_up, .event = id, .status = Status::signed_up}).error == Error::invalid_sign_up);
    BOOST_TEST(invite(ana, id, "Cid").error == Error::no_such_event);
    BOOST_TEST(ask(bea, Verb::remove, id).error == Error::no_rights);
    BOOST_TEST(ask(ana, Verb::remove, id).kind == Kind::removed);
    BOOST_TEST((who_heard(Kind::removed) == std::vector{ana, bea}));
}

BOOST_AUTO_TEST_CASE(what_goes_with_time_and_with_people)
{
    auto const id = made(ana, entry(), {bea});
    made(bea, entry("hers"), {ana});
    BOOST_TEST(ask(ana, {.verb = Verb::list, .now = at(2027, 4, 30, 0)}).entries.size() == 2U); // they look back
    BOOST_TEST(ask(ana, {.verb = Verb::list, .now = at(2027, 5, 1, 0)}).entries.empty());
    BOOST_REQUIRE(delete_character(*db, news, 3, ana, now).has_value());
    BOOST_TEST(ask(ana, Verb::list).error == Error::internal); // nobody
    BOOST_TEST(ask(bea, Verb::open, id).error == Error::no_such_event);
    BOOST_TEST(ask(bea, Verb::list).entries.size() == 1U);
    BOOST_TEST(count("calendar_invite") == 1);
    // One that is made clears those of long ago.
    BOOST_TEST(ask(bea, {.verb = Verb::add, .now = at(2027, 6, 1, 0), .entry = entry("new", flag::player, at(2027, 6, 2, 0))}).kind == Kind::opened);
    BOOST_TEST(count("calendar_event") == 1);
}

BOOST_AUTO_TEST_SUITE_END()
