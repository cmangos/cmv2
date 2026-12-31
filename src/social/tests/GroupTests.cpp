// SPDX-License-Identifier: MIT
// The groups of a realm, without network: what is asked is looked at here, then asked of the store (answered here by hand); what comes back
// from it becomes what the members are told. Invitations, stats, ready checks, rolls, pings, icons, a leader that is gone.
#include "CoreSupport.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <tuple>
#include <functional>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
using msg::GroupCode;
using msg::GroupEventKind;
using msg::GroupOp;
using msg::GroupVerb;

namespace
{

constexpr std::array versions{link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk};

// Lea leads raid 21: Ana (assistant), Bob, and Cid (offline). Eva in no group, Zed of the Horde. Lea, Ana, Eva and Zed
// on relay A and map 1; Bob on relay B and map 2 (another map id).
struct Raid : World
{
    msg::GroupMirror group;
    struct Asked
    {
        msg::GroupEdit edit;
        std::function<void(std::optional<msg::GroupEditResult>)> done;
    };
    std::vector<Asked> asked;
    bool there = true; // the store

    static constexpr Guid lea = 5001, ana = 5002, bob = 5003, cid = 5004, eva = 5005, zed = 5006;

    Raid()
    {
        group.group = 21;
        group.version = 5;
        group.raid = true;
        group.leader = lea;
        group.members = {{lea, 0, 0, "Lea"}, {ana, 0, msg::group_member::assistant, "Ana"}, {bob, 1, 0, "Bob"},
                         {cid, 1, 0, "Cid"}};
        setup();
    }

    void setup()
    {
        realm->groups.set_store([this](msg::GroupEdit const& edit, auto done) {
            if (there)
                asked.push_back({edit, std::move(done)});
            return there;
        });
        realm->mirrors.connected({});
        come(lea, "Lea", relay_a, 1, map_1);
        come(ana, "Ana", relay_a, 2, map_1);
        come(bob, "Bob", relay_b, 3, map_2);
        come(eva, "Eva", relay_a, 5, map_1);
        auto horde = player(zed, 100 + zed, "Zed", {relay_a, 6});
        horde.facts.faction = link::Faction::horde;
        enter(map_1, horde);
        serve();
        a->sent.clear();
        b->sent.clear();
    }

    void serve()
    {
        std::vector<Guid> ready;
        while (auto load = realm->mirrors.next_load(now))
        {
            msg::MirrorLoaded out;
            for (auto const guid : load->characters)
            {
                msg::SocialProfile p{guid, true, 0, 0, 0, 0};
                if (std::ranges::find(group.members, guid, &msg::GroupMember::character) != group.members.end())
                {
                    p.group = group.group;
                    p.group_version = group.version;
                }
                out.profiles.push_back(p);
            }
            for (auto const& g : load->groups)
                if (g.version != group.version)
                    out.groups.push_back(group);
            realm->mirrors.loaded(*load, out, ready);
        }
        realm->mirrors_came(ready, now);
    }

    // All of it from the start, in this version; or as a party.
    void again(link::Expansion version, bool raid)
    {
        asked.clear();
        group = {.group = 21, .version = group.version + 5, .raid = raid, .leader = lea, .members = {{lea, 0, 0, "Lea"},
            {ana, 0, 0, "Ana"}, {bob, 0, raid ? msg::group_member::assistant : std::uint8_t{0}, "Bob"}, {cid, 0, 0, "Cid"}}};
        start();
        setup();
        realm->rules.expansion = version;
    }
    void cut(Guid guid) { leave(realm->presence.find(guid)->map, guid, realm->presence.find(guid)->epoch, msg::LeaveReason::linkdead); }

    void come(Guid guid, std::string name, std::uint64_t relay, std::uint64_t session, std::uint64_t map, std::uint64_t epoch = 1)
    {
        auto p = player(guid, 100 + guid, std::move(name), {relay, session}, epoch);
        if (map == map_2)
            p.facts.map = 1;
        enter(map, p);
    }
    // `receiver` ignores these, and nobody else.
    void ignore(Guid receiver, std::vector<Guid> const& who)
    {
        auto& contacts = realm->people.contacts();
        contacts.connected();
        while (auto const load = contacts.next_load(now))
        {
            msg::ContactsLoaded out;
            for (auto const guid : load->characters)
            {
                msg::ContactList list{.character = guid, .found = true, .contacts = {}};
                if (guid == receiver)
                    for (auto const one : who)
                        list.contacts.push_back({.guid = one, .name = {}, .faction = {}, .flags = msg::contact_flag::ignored, .note = {}});
                out.lists.push_back(std::move(list));
            }
            std::vector<Guid> ready;
            contacts.loaded(*load, out, ready);
        }
    }

    msg::GroupCommand make(Guid guid, GroupVerb verb)
    {
        auto const* p = realm->presence.find(guid);
        BOOST_REQUIRE(p != nullptr);
        msg::GroupCommand c;
        c.session = p->route.session;
        c.account = p->account;
        c.character = guid;
        c.verb = verb;
        return c;
    }
    void command(msg::GroupCommand const& c)
    {
        realm->chat.on_group(realm->presence.find(c.character)->route.relay, c, now);
    }
    void command(Guid guid, GroupVerb verb, Guid target = 0, std::string name = {})
    {
        auto c = make(guid, verb);
        c.guid = target;
        c.target = std::move(name);
        command(c);
    }

    // the store's change after its commit, as the social service receives it.
    void change(msg::GroupChanged c)
    {
        c.realm = 1;
        c.group = group.group;
        c.version = ++group.version;
        std::vector<Guid> ready;
        realm->mirrors.apply(c, ready);
        realm->mirrors_came(ready, now);
    }

    std::vector<msg::GroupEvent> events(RecordingPort const& port, std::uint64_t session)
    {
        distributor.pump();
        std::vector<msg::GroupEvent> out;
        for (auto const& e : port.all<msg::GroupEvent>())
            if (std::ranges::contains(e.to, session, &msg::Recipient::session))
                out.push_back(e);
        return out;
    }
    std::optional<msg::GroupEvent> last(RecordingPort const& port, std::uint64_t session, GroupEventKind kind)
    {
        auto const all = events(port, session);
        for (auto it = all.rbegin(); it != all.rend(); ++it)
            if (it->kind == kind)
                return *it;
        return std::nullopt;
    }
    std::size_t count(RecordingPort const& port, std::uint64_t session, GroupEventKind kind)
    {
        auto const all = events(port, session);
        return static_cast<std::size_t>(std::ranges::count(all, kind, &msg::GroupEvent::kind));
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(groups, Raid)

// An invitation: checked (in the world, the faction, ignores, a group already), kept, accepted as the inviter's
// command (join, version 0); declined: the inviter told.
BOOST_AUTO_TEST_CASE(an_invitation_is_checked_kept_and_accepted)
{
    command(lea, GroupVerb::invite, 0, "nobody");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::player_not_found));
    command(lea, GroupVerb::invite, 0, "zed");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::not_allied));
    command(lea, GroupVerb::invite, 0, "bob");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::already_in_group));
    command(bob, GroupVerb::invite, 0, "eva"); // not the leader, nor an assistant
    BOOST_TEST((last(*b, 3, GroupEventKind::result)->code == GroupCode::not_leader));
    ignore(eva, {lea});
    command(lea, GroupVerb::invite, 0, "eva");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::ignoring_you));
    ignore(eva, {});
    command(ana, GroupVerb::invite, 0, "EVA"); // an assistant of a raid may
    BOOST_TEST((last(*a, 2, GroupEventKind::result)->code == GroupCode::ok));
    auto const invited = last(*a, 5, GroupEventKind::invited);
    BOOST_REQUIRE(invited.has_value());
    BOOST_TEST(invited->actor.name == "Ana");
    BOOST_TEST(invited->group.group == 21u);
    command(lea, GroupVerb::invite, 0, "eva");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::already_invited));

    command(eva, GroupVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST((asked[0].edit.op == GroupOp::join));
    BOOST_TEST(asked[0].edit.group == 21u);
    BOOST_TEST(asked[0].edit.version == 0u);
    BOOST_TEST(asked[0].edit.actor == 0u); // looked at when she was invited
    BOOST_TEST(asked[0].edit.target == eva);
    asked[0].done(msg::GroupEditResult{msg::GroupResult::ok, 21, 6});
    BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::ok));
    command(eva, GroupVerb::accept);
    BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::no_invitation));

    // Eva has no group yet in the mirror: her invitation of Zed... the other faction; of a new player: a new group.
    command(eva, GroupVerb::decline);
    BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::no_invitation));
}

// A party made by an invitation from someone without a group: `create`.
BOOST_AUTO_TEST_CASE(an_invitation_from_no_group_creates_one)
{
    realm->rules.set_shared(Together::group);
    command(eva, GroupVerb::invite, 0, "zed");
    BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::ok));
    command(zed, GroupVerb::decline);
    BOOST_TEST(last(*a, 5, GroupEventKind::declined)->target.name == "Zed");
    command(eva, GroupVerb::invite, 0, "zed");
    command(zed, GroupVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST((asked[0].edit.op == GroupOp::create));
    BOOST_TEST(asked[0].edit.group == 0u);
    BOOST_TEST(asked[0].edit.actor == eva);
}

// The writes: the asker's place checked on the mirror, then asked at the mirror's version; the store's answer is the
// asker's result (a version that moved: busy).
BOOST_AUTO_TEST_CASE(writes_are_checked_then_asked_at_the_version_held)
{
    command(bob, GroupVerb::set_leader, ana);
    BOOST_TEST((last(*b, 3, GroupEventKind::result)->code == GroupCode::not_leader));
    command(ana, GroupVerb::set_assistant, bob); // an assistant may not make assistants
    BOOST_TEST((last(*a, 2, GroupEventKind::result)->code == GroupCode::not_leader));
    command(lea, GroupVerb::uninvite, eva);
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::target_not_in_group));
    auto move = make(ana, GroupVerb::change_subgroup);
    move.guid = bob;
    move.subgroup = 9;
    command(move);
    BOOST_TEST((last(*a, 2, GroupEventKind::result)->code == GroupCode::invalid));
    auto difficulty = make(lea, GroupVerb::difficulty);
    difficulty.raid_difficulty = 1; // 2.4.3 has none
    command(difficulty);
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::invalid));
    BOOST_TEST(asked.empty());

    command(lea, GroupVerb::set_leader, ana);
    command(ana, GroupVerb::uninvite, 0, "bob");
    BOOST_REQUIRE(asked.size() == 2u);
    BOOST_TEST((asked[0].edit.op == GroupOp::set_leader));
    BOOST_TEST(asked[0].edit.version == 5u);
    BOOST_TEST((asked[1].edit.op == GroupOp::remove));
    BOOST_TEST(asked[1].edit.target == bob);
    asked[0].done(msg::GroupEditResult{msg::GroupResult::ok, 21, 6});
    asked[1].done(msg::GroupEditResult{msg::GroupResult::version_conflict, 21, 6});
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::ok));
    BOOST_TEST((last(*a, 2, GroupEventKind::result)->code == GroupCode::busy));
    BOOST_TEST(realm->groups.counters().busy == 1u);
    // The leader who leaves proposes a successor in the world (an assistant first).
    command(lea, GroupVerb::leave);
    BOOST_TEST((asked.back().edit.op == GroupOp::leave));
    BOOST_TEST(asked.back().edit.target == ana);
}

// the store's changes become the members' events: the list to everyone in the world, `left` to who leaves,
// leader_changed, disbanded.
BOOST_AUTO_TEST_CASE(changes_become_the_members_events)
{
    msg::GroupChanged joined;
    joined.change = msg::GroupChange::joined;
    joined.character = eva;
    joined.subgroup = 1;
    joined.name = "Eva";
    change(joined);
    auto const list = last(*b, 3, GroupEventKind::list);
    BOOST_REQUIRE(list.has_value());
    BOOST_TEST(last(*a, 5, GroupEventKind::list).has_value()); // Eva too, on relay A
    BOOST_TEST(list->group.members.size() == 5u);
    BOOST_TEST(std::ranges::count(list->to, 3u, &msg::Recipient::session) == 1); // Bob, on relay B
    auto const offline = std::ranges::find(list->group.members, cid, &msg::GroupViewMember::character);
    BOOST_TEST(!offline->online);
    BOOST_TEST(offline->name == "Cid"); // offline: its name from the store's mirror
    auto const newcomer = std::ranges::find(list->group.members, eva, &msg::GroupViewMember::character);
    BOOST_TEST(newcomer->name == "Eva");

    msg::GroupChanged removed;
    removed.change = msg::GroupChange::left;
    removed.character = eva;
    removed.actor = lea;
    change(removed);
    auto const left = last(*a, 5, GroupEventKind::left);
    BOOST_REQUIRE(left.has_value());
    BOOST_TEST(left->actor.name == "Lea");

    msg::GroupChanged led;
    led.change = msg::GroupChange::leader;
    led.character = bob;
    change(led);
    BOOST_TEST(last(*a, 2, GroupEventKind::leader_changed)->target.name == "Bob");

    msg::GroupChanged loot;
    loot.change = msg::GroupChange::loot;
    loot.loot_method = msg::LootMethod::master;
    loot.loot_threshold = 4;
    loot.character = ana;
    change(loot);
    auto const after = last(*b, 3, GroupEventKind::list);
    BOOST_TEST((after->group.loot_method == msg::LootMethod::master));
    BOOST_TEST(after->group.looter == ana);

    msg::GroupChanged gone;
    gone.change = msg::GroupChange::disbanded;
    change(gone);
    BOOST_TEST(last(*b, 3, GroupEventKind::disbanded).has_value());
    BOOST_TEST(last(*a, 1, GroupEventKind::disbanded).has_value());
    BOOST_TEST(realm->mirrors.group(21) == nullptr);
}

// A member's stats: from the map that holds it, to the other members in the world but those its map served, once;
// from another map, ignored; the last state merged, given on request; "offline" for a member not in the world.
BOOST_AUTO_TEST_CASE(stats_go_to_the_members_the_map_did_not_serve)
{
    msg::GroupMemberStats stats;
    stats.character = lea;
    stats.epoch = 1;
    stats.stats.mask = msg::member_stat::health | msg::member_stat::max_health;
    stats.stats.health = 900;
    stats.stats.max_health = 1000;
    stats.served = {ana}; // same map
    realm->groups.stats(map_1, stats);
    BOOST_TEST(count(*a, 2, GroupEventKind::stats) == 0u);
    BOOST_TEST(count(*b, 3, GroupEventKind::stats) == 1u);
    BOOST_TEST(count(*a, 1, GroupEventKind::stats) == 0u);
    BOOST_TEST(count(*a, 5, GroupEventKind::stats) == 0u); // not a member
    realm->groups.stats(map_2, stats); // not Lea's map
    BOOST_TEST(realm->groups.counters().stats_ignored == 1u);
    BOOST_TEST(count(*b, 3, GroupEventKind::stats) == 1u);

    stats.stats.mask = msg::member_stat::power | msg::member_stat::status;
    stats.stats.power = 50;
    stats.stats.status = msg::member_status::online | msg::member_status::afk;
    realm->groups.stats(map_1, stats);
    command(bob, GroupVerb::member_stats, lea);
    auto const asked_lea = last(*b, 3, GroupEventKind::stats);
    BOOST_TEST(asked_lea->stats.health == 900u);
    BOOST_TEST(asked_lea->stats.power == 50u);
    BOOST_TEST(asked_lea->stats.status == (msg::member_status::online | msg::member_status::afk));
    BOOST_TEST(asked_lea->full);
    command(bob, GroupVerb::member_stats, cid);
    auto const asked_cid = last(*b, 3, GroupEventKind::stats);
    BOOST_TEST(asked_cid->stats.status == 0u);
    BOOST_TEST(asked_cid->stats.mask == msg::member_stat::status);
}

// The life of the group: a ready check (an offline member not ready at once, the end when all answered), rolls drawn
// here and sent to the group, a ping to the members on the same map, raid icons one per target.
BOOST_AUTO_TEST_CASE(ready_checks_rolls_pings_and_icons)
{
    command(bob, GroupVerb::ready_check);
    BOOST_TEST((last(*b, 3, GroupEventKind::result)->code == GroupCode::not_leader));
    command(ana, GroupVerb::ready_check);
    BOOST_TEST(last(*b, 3, GroupEventKind::ready_check)->seconds == 30u);
    auto const cid_answer = last(*a, 1, GroupEventKind::ready_check_answer); // Cid, offline: to the leader
    BOOST_REQUIRE(cid_answer.has_value());
    BOOST_TEST(!cid_answer->ready);
    BOOST_TEST(cid_answer->target.name == "Cid");
    auto yes = make(lea, GroupVerb::ready_check_answer);
    yes.on = true;
    command(yes);
    yes = make(bob, GroupVerb::ready_check_answer);
    command(yes);
    BOOST_TEST(last(*a, 1, GroupEventKind::ready_check_finished).has_value());
    BOOST_TEST(realm->groups.ready_checks() == 0u);

    auto roll = make(bob, GroupVerb::roll);
    roll.min = 1;
    roll.max = 100;
    command(roll);
    auto const rolled = last(*a, 1, GroupEventKind::roll);
    BOOST_REQUIRE(rolled.has_value());
    BOOST_TEST(rolled->roll >= 1u);
    BOOST_TEST(rolled->roll <= 100u);
    roll.max = 20'000;
    command(roll);
    BOOST_TEST((last(*b, 3, GroupEventKind::result)->code == GroupCode::invalid));

    auto ping = make(lea, GroupVerb::ping);
    ping.x = 0.5F;
    command(ping);
    BOOST_TEST(count(*a, 2, GroupEventKind::ping) == 1u);
    BOOST_TEST(count(*b, 3, GroupEventKind::ping) == 0u); // another map
    BOOST_TEST(count(*a, 1, GroupEventKind::ping) == 0u);

    auto icon = make(bob, GroupVerb::raid_icon);
    icon.icon = 2;
    icon.icon_target = 0xF130001234ULL;
    command(icon);
    BOOST_TEST((last(*b, 3, GroupEventKind::result)->code == GroupCode::not_leader));
    icon = make(ana, GroupVerb::raid_icon);
    icon.icon = 2;
    icon.icon_target = 0xF130001234ULL;
    command(icon);
    icon.icon = 5; // the same target: icon 2 goes
    command(icon);
    BOOST_TEST(last(*b, 3, GroupEventKind::raid_icon)->icon == 5u);
    icon = make(bob, GroupVerb::raid_icon);
    icon.icon = msg::raid_icon_list;
    command(icon);
    auto const icons = last(*b, 3, GroupEventKind::raid_icons);
    BOOST_REQUIRE(icons->icons.size() == 1u);
    BOOST_TEST(icons->icons[0].icon == 5u);
}

// Who hears a ready check, by the realm's version (the cores): the start the whole group; the answers the leader
// alone in 1.12.1, the leader and the assistants in 2.4.3 and 3.3.5a; the end the whole group.
BOOST_AUTO_TEST_CASE(ready_check_answers_by_version)
{
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        BOOST_TEST_CONTEXT("expansion " << static_cast<int>(version))
        {
            realm->rules.expansion = version;
            a->sent.clear();
            b->sent.clear();
            command(lea, GroupVerb::ready_check);
            BOOST_TEST(count(*a, 2, GroupEventKind::ready_check) == 1u); // the start: everyone
            BOOST_TEST(count(*b, 3, GroupEventKind::ready_check) == 1u);
            auto answer = make(bob, GroupVerb::ready_check_answer);
            answer.on = true;
            command(answer);
            auto const assistants = version != link::Expansion::classic;
            // Cid (offline) and Bob: to Lea; to Ana from 2.4.3; never to Bob.
            BOOST_TEST(count(*a, 1, GroupEventKind::ready_check_answer) == 2u);
            BOOST_TEST(count(*a, 2, GroupEventKind::ready_check_answer) == (assistants ? 2u : 0u));
            BOOST_TEST(count(*b, 3, GroupEventKind::ready_check_answer) == 0u);
            answer = make(ana, GroupVerb::ready_check_answer);
            command(answer); // the last answer: the end, to everyone
            BOOST_TEST(count(*b, 3, GroupEventKind::ready_check_finished) == 1u);
            BOOST_TEST(realm->groups.ready_checks() == 0u);
        }
    }
}

// A leader that is cut. In a party it loses the lead at once, until 2.4.3; in a raid, and in 3.3.5a, two minutes later. An assistant first.
BOOST_AUTO_TEST_CASE(a_leader_that_is_gone_is_replaced)
{
    for (auto const version : versions)
        for (bool const raid : {true, false})
            BOOST_TEST_CONTEXT(link::to_string(version) << (raid ? ", a raid" : ", a party"))
            {
                again(version, raid);
                cut(lea);
                BOOST_TEST(last(*a, 2, GroupEventKind::list).has_value()); // the others see Lea offline
                bool const at_once = !raid && version != link::Expansion::wotlk;
                now += 500ms; // others may go with it: a map that falls
                realm->tick(now);
                BOOST_TEST(asked.empty());
                now += at_once ? 600ms : 118s;
                realm->tick(now);
                BOOST_TEST(asked.size() == (at_once ? 1u : 0u));
                now += at_once ? 0s : 2s;
                realm->tick(now);
                BOOST_REQUIRE(asked.size() == 1u);
                BOOST_TEST((asked[0].edit.op == GroupOp::set_leader));
                BOOST_TEST(asked[0].edit.actor == 0u);
                BOOST_TEST(asked[0].edit.target == (raid ? bob : ana)); // Bob assists
                BOOST_TEST(realm->groups.counters().leader_handovers == 1u);
                now += 1s;
                realm->tick(now);
                BOOST_TEST(asked.size() == 1u); // the store is at it
            }
}

// Back in time, it leads still; and when all of them went, nobody takes the lead because it came back first.
BOOST_AUTO_TEST_CASE(a_leader_that_comes_back_leads_still)
{
    again(link::Expansion::wotlk, false);
    cut(lea);
    now += 60s;
    realm->tick(now);
    come(lea, "Lea", relay_a, 11, map_1, 2);
    serve();
    now += 100s;
    realm->tick(now);
    BOOST_TEST(asked.empty());

    again(link::Expansion::tbc, false);
    for (auto const guid : {lea, ana, bob}) // the map fell
        cut(guid);
    come(ana, "Ana", relay_a, 12, map_1, 2);
    serve();
    now += 30s;
    realm->tick(now);
    BOOST_TEST(asked.empty());
    come(lea, "Lea", relay_a, 11, map_1, 2);
    serve();
    now += 200s;
    realm->tick(now);
    BOOST_TEST(asked.empty());
}

// The lead given by the store to one who does not play, its own lost: another takes it in its turn.
BOOST_AUTO_TEST_CASE(a_new_leader_who_is_away_is_replaced_too)
{
    for (auto const version : versions)
    {
        again(version, false);
        realm->tick(now);
        change({.change = msg::GroupChange::leader, .character = cid});
        now += version == link::Expansion::wotlk ? 118s : 500ms;
        realm->tick(now);
        BOOST_TEST(asked.empty());
        now += 3s;
        realm->tick(now);
        BOOST_REQUIRE(asked.size() == 1u);
        BOOST_TEST((asked[0].edit.op == GroupOp::set_leader));
        BOOST_TEST(asked[0].edit.target == lea);
    }
}

// Who quits the game leaves its party until 2.4.3: the store says so in a moment, and it is not shown offline before. One that is cut
// is; so is one that quits in 3.3.5a, or a raid. When the store does not say it, it is shown as it is.
BOOST_AUTO_TEST_CASE(who_quits_is_not_shown_offline_before_it_is_out)
{
    for (auto const version : versions)
        for (bool const raid : {false, true})
            for (bool const quits : {true, false})
                BOOST_TEST_CONTEXT(link::to_string(version) << (raid ? ", a raid" : ", a party") << (quits ? ", quits" : ", is cut"))
                {
                    again(version, raid);
                    bool const goes = quits && !raid && version != link::Expansion::wotlk;
                    leave(map_1, ana, 1, quits ? msg::LeaveReason::logout : msg::LeaveReason::linkdead);
                    BOOST_TEST(count(*b, 3, GroupEventKind::list) == (goes ? 0u : 1u));
                    if (!goes)
                        continue;
                    now += 1s;
                    realm->tick(now);
                    change({.change = msg::GroupChange::left, .character = ana});
                    BOOST_TEST(count(*b, 3, GroupEventKind::list) == 1u);
                    BOOST_TEST(last(*b, 3, GroupEventKind::list)->group.members.size() == 3u);
                    now += 5s;
                    realm->tick(now);
                    BOOST_TEST(count(*b, 3, GroupEventKind::list) == 1u);

                    again(version, raid); // the store is away
                    leave(map_1, ana, 1);
                    now += 3s;
                    realm->tick(now);
                    auto const list = last(*b, 3, GroupEventKind::list);
                    BOOST_REQUIRE(list.has_value());
                    BOOST_TEST(!std::ranges::find(list->group.members, ana, &msg::GroupViewMember::character)->online);
                }
}

// One of two leaves, or is put out: it is told what happened to it, and the other that there is no group any more.
BOOST_AUTO_TEST_CASE(one_of_the_last_two_goes)
{
    for (Guid const by : {Guid{0}, lea})
    {
        again(link::Expansion::tbc, false);
        change({.change = msg::GroupChange::disbanded, .character = ana, .actor = by});
        auto const left = last(*a, 2, GroupEventKind::left);
        BOOST_REQUIRE(left.has_value());
        BOOST_TEST(left->actor.character == by);
        BOOST_TEST(left->actor.name == (by != 0 ? "Lea" : ""));
        BOOST_TEST(count(*a, 2, GroupEventKind::disbanded) == 0u);
        BOOST_TEST(count(*a, 1, GroupEventKind::disbanded) == 1u);
        BOOST_TEST(count(*a, 1, GroupEventKind::left) == 0u);
    }
}

// Its map knows the group of each, its subgroup there, and who leads: told when that changes, and again when the map comes back.
BOOST_AUTO_TEST_CASE(the_map_knows_the_group_and_who_leads)
{
    using Told = std::vector<std::tuple<Guid, std::uint32_t, int, bool>>;
    Told told;
    realm->groups.set_map([&](Player const& player, Groups::OnMap const& its) { told.emplace_back(player.guid, its.group, its.subgroup, its.leads); });
    realm->groups.tell_map(std::array{lea, ana, bob, eva});
    BOOST_TEST((told == Told{{lea, 21, 0, true}, {ana, 21, 0, false}, {bob, 21, 1, false}})); // Eva has none
    told.clear();
    change({.change = msg::GroupChange::loot, .loot_threshold = 3});
    BOOST_TEST(told.empty());
    change({.change = msg::GroupChange::leader, .character = ana});
    std::ranges::sort(told);
    BOOST_TEST((told == Told{{lea, 21, 0, false}, {ana, 21, 0, true}}));
    told.clear();
    come(ana, "Ana", relay_a, 22, map_1, 2); // anew: her map made her again
    BOOST_TEST((told == Told{{ana, 21, 0, true}}));
    told.clear();
    change({.change = msg::GroupChange::member, .character = ana, .subgroup = 7, .flags = msg::group_member::assistant}); // moved
    BOOST_TEST((told == Told{{ana, 21, 7, true}}));
    told.clear();
    change({.change = msg::GroupChange::member, .character = ana, .subgroup = 7}); // assistant no more: nothing for the map
    BOOST_TEST(told.empty());
    change({.change = msg::GroupChange::left, .character = bob});
    BOOST_TEST((told == Told{{bob, 0, 0, false}}));
    told.clear();
    change({.change = msg::GroupChange::joined, .character = eva, .subgroup = 3, .name = "Eva"});
    BOOST_TEST((told == Told{{eva, 21, 3, false}}));
    told.clear();
    cut(eva); // its map has it no more
    BOOST_TEST(told.empty());
    group.leader = ana;
    group.members = {{lea, 0, 0, "Lea"}, {ana, 7, 0, "Ana"}, {cid, 1, 0, "Cid"}, {eva, 3, 0, "Eva"}}; // as the store has it by now
    come(eva, "Eva", relay_a, 25, map_1, 2);
    serve();
    BOOST_TEST((told == Told{{eva, 21, 3, false}}));
    told.clear();
    change({.change = msg::GroupChange::disbanded});
    std::ranges::sort(told);
    BOOST_TEST((told == Told{{lea, 0, 0, false}, {ana, 0, 0, false}, {eva, 0, 0, false}}));
}

// Who ignores one of its group does not hear it, and no invitation of it either; the others do.
BOOST_AUTO_TEST_CASE(who_ignores_a_member_does_not_hear_it)
{
    ignore(ana, {lea});
    msg::ChatSend said;
    said.session = 1;
    said.account = 100 + lea;
    said.character = lea;
    said.type = msg::ChatType::raid;
    said.language = 7;
    said.text = "All here?";
    realm->chat.on_chat(relay_a, said, now);
    distributor.pump();
    auto const heard = a->all<msg::ChatEvent>();
    BOOST_REQUIRE(heard.size() == 1u);
    BOOST_TEST((sessions_of(heard[0]) == std::vector<std::uint64_t>{1})); // Lea alone, of those on relay A
    BOOST_TEST(b->all<msg::ChatEvent>().size() == 1u);
}

// A login while the last one is still thought to be here: its client knows nothing, and is given its group again.
BOOST_AUTO_TEST_CASE(a_login_over_another_is_given_its_group)
{
    auto again = player(ana, 100 + ana, "Ana", {relay_a, 22}, 2);
    enter(map_1, again);
    BOOST_TEST(last(*a, 22, GroupEventKind::list).has_value());
}

BOOST_AUTO_TEST_CASE(a_full_group_invites_nobody)
{
    for (Guid i = 1; group.members.size() < msg::raid_size; ++i)
    {
        msg::GroupChanged joined;
        joined.change = msg::GroupChange::joined;
        joined.character = 9000 + i;
        joined.name = "M" + std::to_string(i);
        change(joined);
        group.members.push_back({joined.character, 0, 0, joined.name});
    }
    command(lea, GroupVerb::invite, 0, "Eva");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::full));
    BOOST_TEST(realm->groups.invitations() == 0u);
}

// The client shows it for a minute, then declines by itself: that comes a little later, and who invited hears of it.
BOOST_AUTO_TEST_CASE(an_invitation_outlives_the_minute_of_the_client)
{
    for (auto const version : versions)
    {
        again(version, true);
        command(lea, GroupVerb::invite, 0, "Eva");
        now += 61s;
        realm->tick(now);
        command(eva, GroupVerb::decline);
        auto const declined = last(*a, 1, GroupEventKind::declined);
        BOOST_REQUIRE(declined.has_value());
        BOOST_TEST(declined->target.name == "Eva");
        command(lea, GroupVerb::invite, 0, "Eva"); // at once again
        BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::ok));
        now += 71s;
        command(eva, GroupVerb::accept); // before it was swept away
        BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::no_invitation));
        BOOST_TEST(asked.empty());
    }
}

// The invitation is one to the group: it stands although who made it left the group, or the game; and it is not one to its next group.
BOOST_AUTO_TEST_CASE(an_invitation_is_to_the_group)
{
    command(ana, GroupVerb::invite, 0, "Eva");
    change({.change = msg::GroupChange::left, .character = ana});
    cut(ana);
    command(eva, GroupVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST((asked[0].edit.op == GroupOp::join));
    BOOST_TEST(asked[0].edit.group == 21u);
    asked.clear();

    // Without a group when she invited; since then in that of somebody else.
    realm->rules.set_shared(Together::group);
    command(eva, GroupVerb::invite, 0, "Zed");
    change({.change = msg::GroupChange::joined, .character = eva, .name = "Eva"});
    command(zed, GroupVerb::accept);
    BOOST_TEST((last(*a, 6, GroupEventKind::result)->code == GroupCode::no_invitation));
    BOOST_TEST(asked.empty());

    // No group any more.
    command(lea, GroupVerb::invite, 0, "Zed");
    change({.change = msg::GroupChange::disbanded});
    command(zed, GroupVerb::accept);
    BOOST_TEST((last(*a, 6, GroupEventKind::result)->code == GroupCode::no_invitation));
}

// Two are invited by one who has no group: the first makes it, the second comes into it, even if another leads by then.
BOOST_AUTO_TEST_CASE(two_invited_come_into_one_group)
{
    come(5007, "Fay", relay_a, 7, map_1);
    serve();
    realm->rules.set_shared(Together::group);
    command(eva, GroupVerb::invite, 0, "Zed");
    command(eva, GroupVerb::invite, 0, "Fay");
    command(zed, GroupVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    asked[0].done(msg::GroupEditResult{msg::GroupResult::ok, 33, 2});
    std::vector<Guid> ready;
    realm->mirrors.apply(msg::GroupChanged{.realm = 1, .group = 33, .version = 1, .change = msg::GroupChange::joined, .character = eva, .name = "Eva"}, ready);
    auto const load = realm->mirrors.next_load(now);
    BOOST_REQUIRE(load.has_value());
    msg::MirrorLoaded out;
    out.groups.push_back({.group = 33, .version = 3, .leader = zed, .members = {{eva, 0, 0, "Eva"}, {zed, 0, 0, "Zed"}}});
    realm->mirrors.loaded(*load, out, ready);
    command(5007, GroupVerb::accept);
    BOOST_REQUIRE(asked.size() == 2u);
    BOOST_TEST((asked[1].edit.op == GroupOp::join));
    BOOST_TEST(asked[1].edit.group == 33u);
    BOOST_TEST(asked[1].edit.actor == 0u);
}

// One who has a group is told that somebody tried to invite it: 3.3.5a.
BOOST_AUTO_TEST_CASE(who_has_a_group_hears_of_an_invitation_in_3_3_5a)
{
    for (auto const version : versions)
    {
        again(version, false);
        command(eva, GroupVerb::invite, 0, "Bob");
        BOOST_TEST((last(*a, 5, GroupEventKind::result)->code == GroupCode::already_in_group));
        auto const told = last(*b, 3, GroupEventKind::invited);
        BOOST_TEST(told.has_value() == (version == link::Expansion::wotlk));
        if (told)
        {
            BOOST_TEST((told->code == GroupCode::already_in_group));
            BOOST_TEST(told->actor.name == "Eva");
        }
        BOOST_TEST(realm->groups.invitations() == 0u);
    }
}

BOOST_AUTO_TEST_CASE(a_game_master_invites_the_other_faction)
{
    command(lea, GroupVerb::invite, 0, "Zed");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::not_allied));
    set_account(100 + zed, 2); // the one who is invited does not count
    command(lea, GroupVerb::invite, 0, "Zed");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::not_allied));
    set_account(100 + lea, 2);
    command(lea, GroupVerb::invite, 0, "Zed");
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::ok));
    BOOST_TEST(last(*a, 6, GroupEventKind::invited).has_value());
}

// To a raid of 3.3.5a, below level 10, only who lets himself be invited.
BOOST_AUTO_TEST_CASE(a_raid_invites_nobody_below_its_level)
{
    for (auto const version : versions)
        for (bool const raid : {true, false})
            for (auto const& [level, allows] : {std::pair{9, false}, {9, true}, {10, false}})
            {
                again(version, raid);
                auto facts = realm->presence.find(eva)->facts;
                facts.level = static_cast<std::uint8_t>(level);
                facts.low_level_raids = allows;
                realm->facts(map_1, eva, 1, facts);
                command(lea, GroupVerb::invite, 0, "Eva");
                bool const refused = version == link::Expansion::wotlk && raid && level < 10 && !allows;
                BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == (refused ? GroupCode::raid_level : GroupCode::ok)));
            }
}

// One leaves the raid while the others answer: they are heard, and it is not waited for.
BOOST_AUTO_TEST_CASE(a_ready_check_goes_on_without_who_left)
{
    for (auto const version : versions)
    {
        again(version, true);
        command(lea, GroupVerb::ready_check);
        change({.change = msg::GroupChange::left, .character = cid});
        BOOST_TEST(realm->groups.ready_checks() == 1u);
        a->sent.clear();
        command(ana, GroupVerb::ready_check_answer);
        BOOST_TEST(last(*a, 1, GroupEventKind::ready_check_answer)->target.name == "Ana");
        BOOST_TEST(count(*a, 1, GroupEventKind::ready_check_finished) == 0u);
        change({.change = msg::GroupChange::left, .character = bob}); // the last one who had not answered
        BOOST_TEST(count(*a, 1, GroupEventKind::ready_check_finished) == 1u);
        BOOST_TEST(realm->groups.ready_checks() == 0u);
    }
}

// Not to itself, although it is still there when it asks.
BOOST_AUTO_TEST_CASE(who_leaves_a_party_leaves_the_lead_to_another)
{
    group.raid = false;
    group.version += 5;
    realm->mirrors.disconnected();
    realm->mirrors.connected(realm->presence.guids());
    serve();
    command(lea, GroupVerb::leave);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST(asked[0].edit.target == ana);
}

// Of its last stay on that map.
BOOST_AUTO_TEST_CASE(old_stats_are_dropped)
{
    enter(map_1, player(ana, 100 + ana, "Ana", {relay_a, 2}, 5));
    msg::GroupMemberStats stats;
    stats.character = ana;
    stats.epoch = 4;
    stats.stats.mask = msg::member_stat::health;
    realm->groups.stats(map_1, stats);
    BOOST_TEST(realm->groups.counters().stats_ignored == 1u);
}

// Without a link to the store, nothing is changed, and it is said.
BOOST_AUTO_TEST_CASE(without_the_store_it_is_said)
{
    there = false;
    command(lea, GroupVerb::set_leader, ana);
    BOOST_TEST((last(*a, 1, GroupEventKind::result)->code == GroupCode::unavailable));
}

BOOST_AUTO_TEST_SUITE_END()
