// SPDX-License-Identifier: MIT
// The dungeon finder of a realm, from what the players ask to the party that is made: without network, the time told by the test, and a store
// that does as the real one what it is asked of the groups.
#include "social/tests/CoreSupport.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <set>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
using gamedata::Dungeons;
using msg::DungeonCheck;
using msg::DungeonEventKind;
using msg::DungeonJoin;
using msg::DungeonNotice;
using msg::DungeonProposalState;
using msg::DungeonStatus;
using msg::DungeonVerb;
using msg::GroupOp;
namespace role = cm::social::dungeon_role;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::DungeonStatus)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::DungeonJoin)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::DungeonCheck)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::DungeonNotice)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::DungeonEventKind)

namespace
{

constexpr std::uint8_t T = role::tank;
constexpr std::uint8_t H = role::healer;
constexpr std::uint8_t D = role::damage;
constexpr std::uint8_t L = role::leader;

constexpr std::uint32_t random_80 = 0x06000105; // 69 to 80
constexpr std::uint32_t keep = 0x010000CA;      // 68 to 80
constexpr std::uint32_t nerub = 0x010000CC;     // 70 to 80
constexpr std::uint32_t old_one = 0x01000004;   // 15 to 21
constexpr std::uint32_t raid = 0x0200009F;

std::shared_ptr<Dungeons const> some_dungeons()
{
    using Type = Dungeons::Type;
    return std::make_shared<Dungeons const>(std::vector<Dungeons::Dungeon>{
        {.id = 261, .type = Type::random, .min_level = 69, .max_level = 80, .group = 4},
        {.id = 202, .type = Type::dungeon, .map = 574, .min_level = 68, .max_level = 80, .group = 4},
        {.id = 204, .type = Type::dungeon, .map = 601, .min_level = 70, .max_level = 80, .group = 4},
        {.id = 4, .type = Type::dungeon, .map = 389, .min_level = 15, .max_level = 21, .group = 1},
        {.id = 159, .type = Type::raid, .map = 533, .min_level = 80, .max_level = 83, .group = 8},
    });
}

// The groups, as the store has them.
struct Store
{
    World& world;
    std::map<std::uint32_t, msg::GroupMirror> groups;
    std::uint32_t last = 100;
    bool there = true;
    int answers_left = -1; // then it is away; -1: never
    // What it is asked waits for flush(): it never answers at once.
    struct Asked
    {
        msg::GroupEdit edit;
        std::function<void(std::optional<msg::GroupEditResult>)> done;
    };
    std::deque<Asked> asked;

    void flush()
    {
        while (!asked.empty())
        {
            auto const one = std::move(asked.front());
            asked.pop_front();
            one.done(answers_left == 0 ? std::nullopt : std::optional{edit(one.edit)});
            if (answers_left > 0)
                --answers_left;
        }
    }
    std::uint32_t group_of(Guid guid) const
    {
        for (auto const& [id, group] : groups)
            if (std::ranges::contains(group.members, guid, &msg::GroupMember::character))
                return id;
        return 0;
    }
    void change(msg::GroupMirror& group, msg::GroupChange what, Guid who, Guid actor = 0) const
    {
        msg::GroupChanged out;
        out.realm = 1;
        out.group = group.group;
        out.version = ++group.version;
        out.change = what;
        out.character = who;
        out.actor = actor;
        out.raid = group.raid;
        out.loot_method = group.loot_method;
        if (what == msg::GroupChange::joined)
            out.name = "N" + std::to_string(who);
        std::vector<Guid> ready;
        world.realm->mirrors.apply(out, ready);
        world.realm->mirrors_came(ready, world.now);
    }
    // What the mirrors ask.
    void serve() const
    {
        std::vector<Guid> ready;
        while (auto load = world.realm->mirrors.next_load(world.now))
        {
            msg::MirrorLoaded out;
            for (auto const guid : load->characters)
            {
                auto const id = group_of(guid);
                out.profiles.push_back({guid, true, id, id != 0 ? groups.at(id).version : 0, 0, 0});
            }
            for (auto const& asks : load->groups)
                if (auto const it = groups.find(asks.id); it != groups.end())
                    out.groups.push_back(it->second);
                else
                    out.gone_groups.push_back(asks.id);
            world.realm->mirrors.loaded(*load, out, ready);
        }
        world.realm->mirrors_came(ready, world.now);
    }
    void leave(std::uint32_t id, Guid who, Guid actor)
    {
        auto& group = groups.at(id);
        if (group.members.size() <= 2)
        {
            change(group, msg::GroupChange::disbanded, who, actor);
            groups.erase(id);
            return;
        }
        std::erase_if(group.members, [who](msg::GroupMember const& one) { return one.character == who; });
        change(group, msg::GroupChange::left, who, actor);
        if (group.leader == who)
        {
            group.leader = group.members.front().character;
            change(group, msg::GroupChange::leader, group.leader);
        }
    }
    msg::GroupEditResult edit(msg::GroupEdit const& e)
    {
        using R = msg::GroupResult;
        if (e.op == GroupOp::create)
        {
            if (group_of(e.actor) != 0)
                return {R::not_in_group, 0, 0};
            if (group_of(e.target) != 0)
                return {R::already_in_group, 0, 0};
            auto& group = groups[++last];
            group.group = last;
            group.leader = e.actor;
            group.members = {{e.actor, 0, 0, "N" + std::to_string(e.actor)}};
            change(group, msg::GroupChange::joined, e.actor);
            group.members.push_back({e.target, 0, 0, "N" + std::to_string(e.target)});
            change(group, msg::GroupChange::joined, e.target);
            return {R::ok, last, group.version};
        }
        auto const it = groups.find(e.group);
        if (it == groups.end())
            return {R::not_found, 0, 0};
        auto& group = it->second;
        auto const id = it->first;
        auto const is_in = [&](Guid who) { return std::ranges::contains(group.members, who, &msg::GroupMember::character); };
        if (e.op != GroupOp::join && e.op != GroupOp::leave && e.version != group.version)
            return {R::version_conflict, id, group.version};
        switch (e.op)
        {
        case GroupOp::join:
            if (group_of(e.target) != 0)
                return {R::already_in_group, id, group.version};
            if (group.members.size() >= 5)
                return {R::full, id, group.version};
            group.members.push_back({e.target, 0, 0, "N" + std::to_string(e.target)});
            change(group, msg::GroupChange::joined, e.target);
            break;
        case GroupOp::leave:
        case GroupOp::remove:
        {
            auto const who = e.op == GroupOp::leave ? e.actor : e.target;
            if (!is_in(who))
                return {R::not_in_group, id, group.version};
            if (e.op == GroupOp::remove && (who == group.leader || e.actor != group.leader))
                return {R::not_leader, id, group.version};
            leave(id, who, e.op == GroupOp::remove ? e.actor : 0);
            return {R::ok, id, 0};
        }
        case GroupOp::set_leader:
            group.leader = e.target;
            change(group, msg::GroupChange::leader, e.target);
            break;
        case GroupOp::loot:
            group.loot_method = e.loot_method;
            change(group, msg::GroupChange::loot, 0);
            break;
        case GroupOp::raid:
            group.raid = true;
            change(group, msg::GroupChange::raid, 0);
            break;
        default: return {R::invalid, id, group.version};
        }
        return {R::ok, id, group.version};
    }
};

// Players 1, 2, 3...: a warrior, a priest, then mages, of level 75; each has its number as its session.
struct Realm335 : World
{
    Store store{.world = *this, .groups = {}, .asked = {}};
    std::map<Guid, std::size_t> read; // how much of what it was sent

    explicit Realm335(int players = 5)
    {
        again();
        for (Guid guid = 1; guid <= static_cast<Guid>(players); ++guid)
            come(guid);
    }
    void again()
    {
        start();
        realm->rules.expansion = link::Expansion::wotlk;
        realm->finder.set_dungeons(some_dungeons());
        realm->groups.set_store([this](msg::GroupEdit const& e, auto done) {
            if (store.there)
                store.asked.push_back({e, std::move(done)});
            return store.there;
        });
        realm->mirrors.connected({});
    }
    static std::uint8_t class_of(Guid guid) { return guid == 1 ? 1 : guid == 2 ? 5 : 8; }
    void come(Guid guid, std::uint8_t class_id = 0, std::uint8_t level = 75, link::Faction side = link::Faction::alliance, std::uint64_t epoch = 1)
    {
        auto its = player(guid, 100 + guid, "N" + std::to_string(guid), {relay_a, guid}, epoch);
        its.facts.class_id = class_id != 0 ? class_id : class_of(guid);
        its.facts.level = level;
        its.facts.faction = side;
        enter(map_1, its);
        store.serve();
    }
    void go(Guid guid) { leave(map_1, guid, realm->presence.find(guid)->epoch); }
    void group(std::vector<Guid> const& members)
    {
        auto& its = store.groups[++store.last];
        its.group = store.last;
        its.leader = members.front();
        for (auto const guid : members)
        {
            its.members.push_back({guid, 0, 0, "N" + std::to_string(guid)});
            store.change(its, msg::GroupChange::joined, guid);
        }
        store.serve();
        realm->tick(now);
        forget();
    }
    void forget()
    {
        distributor.pump();
        a->sent.clear();
        read.clear();
    }

    void command(Guid guid, DungeonVerb verb, std::function<void(msg::DungeonCommand&)> const& change = {})
    {
        msg::DungeonCommand out;
        out.session = guid;
        out.account = 100 + guid;
        out.character = guid;
        out.verb = verb;
        if (change)
            change(out);
        realm->chat.on_dungeon(relay_a, out, now);
        store.flush();
    }
    void join(Guid guid, std::uint8_t roles, std::vector<std::uint32_t> slots = {random_80})
    {
        command(guid, DungeonVerb::join, [&](auto& out) {
            out.roles = roles;
            out.slots = std::move(slots);
        });
    }
    void roles(Guid guid, std::uint8_t its) { command(guid, DungeonVerb::roles, [&](auto& out) { out.roles = its; }); }
    void vote(Guid guid, bool agrees) { command(guid, DungeonVerb::vote, [&](auto& out) { out.accept = agrees; }); }
    void uninvite(Guid guid, Guid victim, std::string why = {})
    {
        msg::GroupCommand out;
        out.session = guid;
        out.account = 100 + guid;
        out.character = guid;
        out.verb = msg::GroupVerb::uninvite;
        out.guid = victim;
        out.target = std::move(why);
        realm->chat.on_group(relay_a, out, now);
        store.flush();
    }
    void pass(std::chrono::milliseconds time)
    {
        now += time;
        realm->tick(now);
        store.flush();
        store.serve();
        realm->tick(now);
        store.flush();
    }

    // What this one was told since the last time it was asked.
    std::vector<msg::DungeonEvent> told(Guid guid)
    {
        distributor.pump();
        std::vector<msg::DungeonEvent> out;
        for (auto& at = read[guid]; at < a->sent.size(); ++at)
            if (auto const* const event = std::get_if<msg::DungeonEvent>(&a->sent[at]); event != nullptr && std::ranges::contains(event->to, guid, &msg::Recipient::session))
                out.push_back(*event);
        return out;
    }
    std::optional<msg::DungeonEvent> last(Guid guid, DungeonEventKind kind)
    {
        distributor.pump();
        std::optional<msg::DungeonEvent> out;
        for (auto const& one : a->sent)
            if (auto const* const event = std::get_if<msg::DungeonEvent>(&one); event != nullptr && event->kind == kind && std::ranges::contains(event->to, guid, &msg::Recipient::session))
                out = *event;
        return out;
    }
    std::optional<msg::GroupView> list(Guid guid)
    {
        distributor.pump();
        std::optional<msg::GroupView> out;
        for (auto const& one : a->sent)
            if (auto const* const event = std::get_if<msg::GroupEvent>(&one);
                event != nullptr && event->kind == msg::GroupEventKind::list && std::ranges::contains(event->to, guid, &msg::Recipient::session))
                out = event->group;
        return out;
    }
    // Five that are proposed a party.
    std::uint32_t proposed()
    {
        join(1, T | L);
        join(2, H);
        for (Guid guid = 3; guid <= 5; ++guid)
            join(guid, D);
        pass(5s);
        auto const it = last(1, DungeonEventKind::proposal);
        BOOST_TEST_REQUIRE(it.has_value());
        return it->proposal.id;
    }
    void answer(Guid guid, std::uint32_t id, bool accept = true)
    {
        command(guid, DungeonVerb::answer, [&](auto& out) {
            out.proposal = id;
            out.accept = accept;
        });
    }
    // Five that have become a party.
    std::uint32_t party()
    {
        auto const id = proposed();
        for (Guid guid = 1; guid <= 5; ++guid)
            answer(guid, id);
        pass(100ms);
        pass(100ms);
        auto const group = store.group_of(1);
        BOOST_TEST_REQUIRE(group != 0U);
        BOOST_TEST_REQUIRE(store.groups.at(group).members.size() == 5U);
        forget();
        return group;
    }
};

// Read at a glance: "asked 6.261 queued", "check 2 [1+ 3 2]"...
std::string text(msg::DungeonEvent const& event)
{
    static constexpr std::array statuses{"now", "asked", "waits", "proposed", "found", "left", "join_failed", "check_aborted", "declined", "no_answer", "member_offline"};
    auto out = std::string{};
    auto const slots = [&] {
        for (auto const slot : event.slots)
            out += " " + std::to_string(slot >> 24U) + "." + std::to_string(slot & 0xFFFFFF);
    };
    switch (event.kind)
    {
    case DungeonEventKind::join: return "join " + std::to_string(static_cast<int>(event.join)) + (event.check != DungeonCheck::none ? "/" + std::to_string(static_cast<int>(event.check)) : "");
    case DungeonEventKind::status:
        out = statuses.at(static_cast<std::size_t>(event.status));
        slots();
        return out + (event.queued ? " queued" : "") + (event.proposed ? " proposed" : "") + (event.both ? " both" : "");
    case DungeonEventKind::check:
        out = "check " + std::to_string(static_cast<int>(event.check)) + (event.begins ? " begins" : "");
        for (auto const& one : event.members)
            out += " " + std::to_string(one.character) + (one.answered ? "+" : "-") + std::to_string(one.roles);
        return out;
    case DungeonEventKind::chosen: return "chosen " + std::to_string(event.members.at(0).character) + " " + std::to_string(event.members.at(0).roles);
    case DungeonEventKind::proposal:
        out = "proposal " + std::to_string(static_cast<int>(event.proposal.state)) + (event.proposal.silent ? " silent" : "");
        for (auto const& one : event.proposal.players)
            out += " " + std::to_string(one.roles) + (one.self ? "S" : "") + (one.in_dungeon ? "D" : "") + (one.same_group ? "G" : "") + (one.answered ? one.accepted ? "+" : "-" : "?");
        return out;
    case DungeonEventKind::vote:
        return std::string{"vote "} + (event.vote.going_on ? "on " : "over ") + std::to_string(event.vote.agree) + "/" + std::to_string(event.vote.votes) + " of " +
               std::to_string(event.vote.needed) + (event.vote.voted ? event.vote.agrees ? " yes" : " no" : "");
    case DungeonEventKind::waits: return "waits";
    case DungeonEventKind::look_again: out = "look again"; slots(); return out;
    case DungeonEventKind::notice: return "notice " + std::to_string(static_cast<int>(event.notice));
    default: return "info";
    }
}
using Lines = std::vector<std::string>;
Lines lines(std::vector<msg::DungeonEvent> const& events)
{
    Lines out;
    for (auto const& one : events)
        out.push_back(text(one));
    return out;
}

auto const each = boost::test_tools::per_element();

} // namespace

BOOST_AUTO_TEST_SUITE(dungeon_finder)

// Alone, in the order of the official servers.
BOOST_AUTO_TEST_CASE(alone_from_the_queue_to_the_party)
{
    Realm335 w;
    w.join(1, T | L);
    BOOST_TEST(lines(w.told(1)) == (Lines{"join 0", "asked 6.261 queued"}), each);
    w.command(1, DungeonVerb::status);
    BOOST_TEST(lines(w.told(1)) == (Lines{"now 6.261 queued both"}), each);
    BOOST_TEST(w.realm->finder.waiting() == 1U);

    w.forget();
    auto const id = w.proposed();
    BOOST_TEST(id != 0U);
    auto told = lines(w.told(2));
    std::erase(told, "waits");
    BOOST_TEST(told == (Lines{"join 0", "asked 6.261 queued", "proposed 6.261 proposed", "proposal 0 3? 4S? 8? 8? 8?"}), each);
    auto const proposal = w.last(1, DungeonEventKind::proposal)->proposal;
    BOOST_TEST(proposal.slot == random_80); // not yet which
    BOOST_TEST(!proposal.silent);

    for (Guid guid = 1; guid <= 4; ++guid)
        w.answer(guid, id);
    BOOST_TEST(lines(w.told(2)).back() == "proposal 0 3+ 4S+ 8+ 8+ 8?");
    w.answer(5, id);
    told = lines(w.told(2));
    // As a success first: any other word closes the window as a failure.
    BOOST_TEST(told == (Lines{"proposal 0 3+ 4S+ 8+ 8+ 8+", "proposal 2 3+ 4S+ 8+ 8+ 8+", "found", "left both"}), each);

    w.pass(100ms);
    BOOST_TEST(lines(w.told(2)) == (Lines{"notice 0"}), each);
    auto const list = w.list(5);
    BOOST_TEST_REQUIRE(list.has_value());
    BOOST_TEST(list->leader == 1U);
    BOOST_TEST_REQUIRE(list->members.size() == 5U);
    BOOST_TEST((list->dungeon == keep || list->dungeon == nerub));
    BOOST_TEST(list->members[0].dungeon_roles == (T | L));
    BOOST_TEST(list->members[1].dungeon_roles == H);
    BOOST_TEST(list->members[4].dungeon_roles == D);
    BOOST_TEST((w.store.groups.at(list->group).loot_method == msg::LootMethod::need_before_greed));
    BOOST_TEST(w.realm->finder.entries() == 0U);
    BOOST_TEST(w.realm->finder.counters().parties == 1U);
    w.command(3, DungeonVerb::enter);
    BOOST_TEST(lines(w.told(3)).back() == "notice 0");
}

// What the first proposal of a service is called, a client may have just seen from the one before it.
BOOST_AUTO_TEST_CASE(a_proposal_has_a_number_of_its_own)
{
    Realm335 w;
    auto const first = w.proposed();
    w.answer(5, first, false);
    w.join(5, D);
    w.pass(5s);
    auto const second = w.last(1, DungeonEventKind::proposal)->proposal.id;
    BOOST_TEST(second != first);
    // The old one is no more, whatever is said of it.
    w.answer(1, first, false);
    BOOST_TEST(w.realm->finder.proposals() == 1U);
    w.answer(1, second);
    w.answer(1, second, false); // it has said yes
    BOOST_TEST(w.realm->finder.proposals() == 1U);
    auto const since_1970 = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    BOOST_TEST(first >= since_1970 - 60);
}

BOOST_AUTO_TEST_CASE(one_says_no)
{
    Realm335 w;
    auto const id = w.proposed();
    w.answer(1, id);
    w.pass(1s);
    for (Guid const later : {6U, 7U}) // while the others answer
    {
        w.come(later);
        w.join(later, D);
    }
    w.pass(1s);
    (void)w.told(1);
    (void)w.told(3);
    w.answer(3, id, false);
    BOOST_TEST(lines(w.told(3)) == (Lines{"proposal 1 3+ 4? 8S- 8? 8?", "declined"}), each);
    BOOST_TEST(lines(w.told(1)) == (Lines{"proposal 1 3S+ 4? 8- 8? 8?", "waits 6.261 queued"}), each);
    BOOST_TEST(w.realm->finder.waiting() == 6U);
    // The others are where they were: before those who came later.
    w.pass(5s);
    BOOST_TEST(text(*w.last(6, DungeonEventKind::proposal)) == "proposal 0 3? 4? 8? 8? 8S?");
    BOOST_TEST(!w.last(7, DungeonEventKind::proposal));
    BOOST_TEST(w.realm->finder.waiting() == 1U);
}

BOOST_AUTO_TEST_CASE(one_says_nothing)
{
    Realm335 w;
    auto const id = w.proposed();
    for (Guid guid = 1; guid <= 4; ++guid)
        w.answer(guid, id);
    w.pass(39'900ms);
    BOOST_TEST(w.realm->finder.proposals() == 1U);
    w.realm->tick(w.now += 100ms);
    BOOST_TEST(w.realm->finder.proposals() == 0U);
    auto told = lines(w.told(5));
    std::erase(told, "waits");
    BOOST_TEST(told.at(told.size() - 2) == "proposal 1 3+ 4+ 8+ 8+ 8S-");
    BOOST_TEST(told.back() == "no_answer");
    BOOST_TEST(w.realm->finder.waiting() == 4U);
}

BOOST_AUTO_TEST_CASE(who_leaves_the_queue)
{
    Realm335 w;
    w.join(1, T);
    (void)w.told(1);
    w.command(1, DungeonVerb::leave);
    BOOST_TEST(lines(w.told(1)) == (Lines{"left"}), each);
    w.command(1, DungeonVerb::leave); // it waited for nothing
    BOOST_TEST(lines(w.told(1)) == (Lines{"now both"}), each);

    // During a proposal: it is over for all of them.
    auto const id = w.proposed();
    (void)w.told(2);
    w.command(5, DungeonVerb::leave);
    BOOST_TEST(lines(w.told(5)).back() == "left");
    BOOST_TEST(lines(w.told(2)).back() == "waits 6.261 queued");
    w.answer(2, id);
    BOOST_TEST(w.realm->finder.waiting() == 4U);

    w.go(4);
    BOOST_TEST(w.realm->finder.waiting() == 3U);
    w.come(4, 0, 75, link::Faction::alliance, 2);
    w.command(4, DungeonVerb::status);
    BOOST_TEST(lines(w.told(4)).back() == "now both");
}

BOOST_AUTO_TEST_CASE(who_leaves_the_game_during_a_proposal)
{
    Realm335 w;
    auto const id = w.proposed();
    w.answer(1, id);
    w.go(3);
    BOOST_TEST(lines(w.told(1)).back() == "waits 6.261 queued");
    BOOST_TEST(w.realm->finder.entries() == 4U);
}

BOOST_AUTO_TEST_CASE(what_is_refused)
{
    Realm335 w(3);
    auto const why = [&](Guid guid, std::uint8_t roles, std::vector<std::uint32_t> slots) {
        w.join(guid, roles, std::move(slots));
        auto const told = w.told(guid);
        BOOST_TEST_REQUIRE(told.size() == 2U);
        BOOST_TEST((told[1].status == DungeonStatus::join_failed)); // its client believes that it waits
        BOOST_TEST(told[1].slots.empty());
        return told[0].join;
    };
    BOOST_TEST(why(1, T, {}) == DungeonJoin::no_such_dungeon);
    BOOST_TEST(why(1, T, {0x01000105}) == DungeonJoin::no_such_dungeon); // that number, but not of that type
    BOOST_TEST(why(1, T, {keep, keep}) == DungeonJoin::no_such_dungeon);
    BOOST_TEST(why(1, T, {random_80, keep}) == DungeonJoin::mixed);
    BOOST_TEST(why(1, T, {raid, keep}) == DungeonJoin::mixed);
    BOOST_TEST(why(1, T, {raid}) == DungeonJoin::raids);
    BOOST_TEST(why(1, T, {old_one}) == DungeonJoin::player_closed);
    BOOST_TEST(why(3, T, {keep}) == DungeonJoin::no_role); // a mage
    BOOST_TEST(why(1, L, {keep}) == DungeonJoin::no_role);
    auto in_battle = player(9, 109, "N9", {relay_a, 9});
    in_battle.facts.class_id = 1;
    in_battle.facts.map_type = msg::MapType::battleground;
    w.enter(map_1, in_battle);
    w.store.serve();
    BOOST_TEST(why(9, T, {keep}) == DungeonJoin::in_battle);
    w.realm->finder.set_dungeons(nullptr);
    BOOST_TEST(why(1, T, {keep}) == DungeonJoin::no_data);
    BOOST_TEST(w.realm->finder.entries() == 0U);

    // Those closed to it are left out, the others kept.
    w.realm->finder.set_dungeons(some_dungeons());
    w.join(1, T, {old_one, keep, nerub});
    BOOST_TEST(lines(w.told(1)).back() == "asked 1.202 1.204 queued");
}

BOOST_AUTO_TEST_CASE(a_group_is_asked_its_roles)
{
    Realm335 w;
    w.group({1, 2, 3});
    w.join(2, H);
    BOOST_TEST(lines(w.told(2)) == (Lines{"join 10", "join_failed"}), each); // it does not lead
    w.join(1, T | L);
    BOOST_TEST(lines(w.told(1)) == (Lines{"asked 6.261", "check 2 begins 1+3 2-0 3-0"}), each);
    BOOST_TEST(lines(w.told(3)) == (Lines{"asked 6.261", "check 2 begins 1+3 2-0 3-0"}), each);
    w.roles(3, T | D); // a mage: no tank
    BOOST_TEST(lines(w.told(1)) == (Lines{"chosen 3 8", "check 2 1+3 2-0 3+8"}), each);
    w.roles(3, D); // it has answered
    BOOST_TEST(w.told(1).empty());
    w.command(2, DungeonVerb::status); // its client comes back into the world
    BOOST_TEST(lines(w.told(2)).back() == "check 2 1+3 2-0 3+8");
    w.roles(2, H);
    BOOST_TEST(lines(w.told(1)).back() == "waits 6.261 queued");
    auto const told = lines(w.told(3));
    BOOST_TEST(told.at(told.size() - 2) == "check 1 1+3 2+4 3+8");
    BOOST_TEST(w.realm->finder.waiting() == 1U);

    // Two others come: they join its group, whose leader leads.
    w.join(4, D | L);
    w.join(5, D);
    w.pass(5s);
    auto const proposal = w.last(2, DungeonEventKind::proposal);
    BOOST_TEST_REQUIRE(proposal.has_value());
    BOOST_TEST(text(*proposal) == "proposal 0 3G? 4SG? 8G? 8? 8?");
    BOOST_TEST(text(*w.last(4, DungeonEventKind::proposal)) == "proposal 0 3? 4? 8? 8S? 8?");
    auto const group = w.store.group_of(1);
    for (Guid guid = 1; guid <= 5; ++guid)
        w.answer(guid, proposal->proposal.id);
    w.pass(100ms);
    w.pass(100ms);
    BOOST_TEST(w.store.group_of(5) == group);
    BOOST_TEST(w.store.group_of(4) == group);
    BOOST_TEST(w.store.groups.at(group).leader == 1U);
    BOOST_TEST(lines(w.told(4)).back() == "notice 0");
}

BOOST_AUTO_TEST_CASE(a_check_that_fails)
{
    Realm335 w;
    w.group({1, 2, 3});
    // Refused.
    w.join(1, T);
    w.roles(3, 0);
    auto told = lines(w.told(1));
    BOOST_TEST(Lines(told.begin() + 2, told.end()) == (Lines{"chosen 3 0", "check 6 1+2 2-0 3+0", "join 1/6", "join_failed"}), each);
    BOOST_TEST(lines(w.told(2)).back() == "join_failed");
    BOOST_TEST(!w.last(2, DungeonEventKind::join)); // for who asked
    // They cannot be of one party.
    w.come(8, 1);
    w.go(3);
    w.group({8, 4});
    w.join(8, T | D);
    w.roles(4, D);
    BOOST_TEST(lines(w.told(8)).back() == "waits 6.261 queued");
    w.command(8, DungeonVerb::leave);
    BOOST_TEST(lines(w.told(4)).back() == "left");
    w.come(9, 1);
    w.come(10, 1);
    w.group({9, 10});
    w.join(9, T);
    w.roles(10, T);
    told = lines(w.told(9));
    BOOST_TEST(Lines(told.end() - 3, told.end()) == (Lines{"check 4 9+2 10+2", "join 1/4", "join_failed"}), each);
    // Nothing for two minutes.
    w.join(9, T);
    w.pass(119s);
    BOOST_TEST(w.realm->finder.entries() == 1U);
    w.pass(1s);
    told = lines(w.told(9));
    BOOST_TEST(Lines(told.end() - 3, told.end()) == (Lines{"check 3 9+2 10-0", "join 1/3", "join_failed"}), each);
    // Asked again before the end: from the start.
    w.join(9, T);
    (void)w.told(10);
    w.join(9, T | L);
    BOOST_TEST(lines(w.told(10)) == (Lines{"check 5 9+2 10-0", "check_aborted", "asked 6.261", "check 2 begins 9+3 10-0"}), each);
    w.command(10, DungeonVerb::leave);
    BOOST_TEST(lines(w.told(9)).back() == "left");
    BOOST_TEST(w.realm->finder.entries() == 0U);
}

BOOST_AUTO_TEST_CASE(a_group_that_may_not)
{
    Realm335 w(6);
    w.come(7, 8, 18);
    w.group({1, 7});
    w.join(1, T, {keep, nerub});
    auto const told = w.told(1);
    BOOST_TEST_REQUIRE(told.at(0).join == DungeonJoin::party_closed);
    BOOST_TEST_REQUIRE(told[0].closed.size() == 1U); // the other one is not in the way
    BOOST_TEST(told[0].closed[0].character == 7U);
    BOOST_TEST(told[0].closed[0].dungeons.size() == 2U);
    BOOST_TEST(told[0].closed[0].dungeons[0].why == 2U);
    w.command(1, DungeonVerb::party_info);
    BOOST_TEST(w.last(1, DungeonEventKind::party_info)->closed.at(0).character == 7U);
    w.command(2, DungeonVerb::party_info); // alone: nothing
    BOOST_TEST(!w.last(2, DungeonEventKind::party_info));
    w.command(7, DungeonVerb::player_info);
    auto const info = w.last(7, DungeonEventKind::player_info);
    BOOST_TEST(info->slots.empty());
    BOOST_TEST(info->closed.at(0).dungeons.size() == 4U);
    w.command(2, DungeonVerb::player_info);
    BOOST_TEST(w.last(2, DungeonEventKind::player_info)->slots == (std::vector{random_80}), each);

    w.go(7);
    w.join(1, T);
    BOOST_TEST(w.last(1, DungeonEventKind::join)->join == DungeonJoin::member_away);
}

BOOST_AUTO_TEST_CASE(a_group_that_changes)
{
    auto const waiting = [](Realm335& w) {
        w.group({1, 2, 3});
        w.join(1, T);
        w.roles(2, H);
        w.roles(3, D);
        BOOST_TEST_REQUIRE(w.realm->finder.waiting() == 1U);
        (void)w.told(1);
        (void)w.told(3);
    };
    { // One goes.
        Realm335 w;
        waiting(w);
        w.store.leave(w.store.group_of(3), 3, 0);
        BOOST_TEST(lines(w.told(1)) == (Lines{"left both"}), each);
        BOOST_TEST(lines(w.told(3)) == (Lines{"left both"}), each);
        BOOST_TEST(w.realm->finder.entries() == 0U);
    }
    { // One leaves the game.
        Realm335 w;
        waiting(w);
        w.go(3);
        BOOST_TEST(lines(w.told(1)) == (Lines{"member_offline"}), each);
        BOOST_TEST(w.realm->finder.entries() == 0U);
    }
    { // One comes, that waited alone.
        Realm335 w;
        waiting(w);
        w.join(4, D);
        (void)w.told(4);
        msg::GroupEdit edit;
        edit.op = GroupOp::join;
        edit.group = w.store.group_of(1);
        edit.target = 4;
        (void)w.store.edit(edit);
        BOOST_TEST(lines(w.told(4)) == (Lines{"left both"}), each);
        BOOST_TEST(lines(w.told(1)) == (Lines{"left both"}), each);
        BOOST_TEST(w.realm->finder.entries() == 0U);
    }
    { // It becomes a raid.
        Realm335 w;
        waiting(w);
        auto& group = w.store.groups.at(w.store.group_of(1));
        group.raid = true;
        w.store.change(group, msg::GroupChange::raid, 0);
        BOOST_TEST(lines(w.told(1)) == (Lines{"left both"}), each);
        w.join(1, T);
        BOOST_TEST(w.told(1).at(0).join == DungeonJoin::too_many);
    }
    { // One goes while its roles are asked: the others go on.
        Realm335 w;
        w.group({1, 2, 3});
        w.join(1, T);
        w.roles(2, H);
        (void)w.told(1);
        w.store.leave(w.store.group_of(3), 3, 0);
        BOOST_TEST(lines(w.told(1)) == (Lines{"check 1 1+2 2+4", "waits 6.261 queued"}), each);
        BOOST_TEST(lines(w.told(3)).back() == "left both");
        // And the last but one: there is no group.
        w.store.leave(w.store.group_of(2), 2, 0);
        BOOST_TEST(w.realm->finder.entries() == 0U);
    }
}

BOOST_AUTO_TEST_CASE(neither_enemies_nor_who_is_ignored)
{
    Realm335 w(4);
    w.come(5, 8, 75, link::Faction::horde);
    w.join(1, T);
    w.join(2, H);
    w.join(3, D);
    w.join(4, D);
    w.join(5, D);
    w.pass(5s);
    BOOST_TEST(w.realm->finder.proposals() == 0U);
    // Shared by the realm's rules: in the next search.
    w.realm->rules.set_shared(Together::group);
    for (Guid guid = 1; guid <= 5; ++guid)
        w.join(guid, guid == 1 ? T : guid == 2 ? H : D);
    w.pass(5s);
    BOOST_TEST(w.realm->finder.proposals() == 1U);

    Realm335 other(5);
    auto& contacts = other.realm->people.contacts();
    contacts.connected();
    while (auto const load = contacts.next_load(other.now))
    {
        msg::ContactsLoaded out;
        for (auto const guid : load->characters)
        {
            msg::ContactList list{.character = guid, .found = true, .contacts = {}};
            if (guid == 4)
                list.contacts.push_back({.guid = 2, .name = {}, .faction = {}, .flags = msg::contact_flag::ignored, .note = {}});
            out.lists.push_back(std::move(list));
        }
        std::vector<Guid> ready;
        contacts.loaded(*load, out, ready);
    }
    for (Guid guid = 1; guid <= 5; ++guid)
        other.join(guid, guid == 1 ? T : guid == 2 ? H : D);
    other.pass(5s);
    BOOST_TEST(other.realm->finder.proposals() == 0U);
    other.come(6);
    other.join(6, D);
    other.pass(5s);
    BOOST_TEST(other.realm->finder.proposals() == 1U);
    BOOST_TEST(other.realm->finder.waiting() == 1U);
}

BOOST_AUTO_TEST_CASE(the_times_it_is_told)
{
    Realm335 w;
    (void)w.party();
    for (Guid guid = 11; guid <= 12; ++guid)
        w.come(guid, 2);
    w.join(11, T | D);
    w.join(12, H);
    w.pass(30s);
    auto const told = w.last(11, DungeonEventKind::waits);
    BOOST_TEST_REQUIRE(told.has_value());
    auto const& waits = told->waits;
    BOOST_TEST(waits.dungeon == 261U); // its number alone
    BOOST_TEST(waits.since == 30U);
    BOOST_TEST(waits.mine == 5U); // of the last tank
    BOOST_TEST(waits.damage == 5U);
    BOOST_TEST(static_cast<int>(waits.tanks_needed) == 0);
    BOOST_TEST(static_cast<int>(waits.healers_needed) == 0);
    BOOST_TEST(static_cast<int>(waits.damage_needed) == 3);
    // For the dungeon nobody went to yet: not known.
    w.join(12, H, {nerub});
    w.pass(15s);
    BOOST_TEST(w.last(12, DungeonEventKind::waits)->waits.mine == msg::DungeonWaits::unknown);
    w.forget();
    w.pass(14s);
    BOOST_TEST(!w.last(12, DungeonEventKind::waits));
    w.pass(1s);
    BOOST_TEST(w.last(12, DungeonEventKind::waits).has_value());
}

// Everybody says yes; the store, or one of them, does not follow.
BOOST_AUTO_TEST_CASE(the_party_cannot_be_made)
{
    { // The store is away.
        Realm335 w;
        auto const id = w.proposed();
        w.store.there = false;
        for (Guid guid = 1; guid <= 5; ++guid)
            w.answer(guid, id);
        w.pass(100ms);
        BOOST_TEST(lines(w.told(3)).back() == "notice 1");
        BOOST_TEST(w.realm->finder.counters().not_made == 1U);
        w.store.there = true;
        w.join(3, D); // it is free
        BOOST_TEST(lines(w.told(3)).back() == "asked 6.261 queued");
    }
    { // It goes in the middle.
        Realm335 w;
        auto const id = w.proposed();
        w.store.answers_left = 2;
        for (Guid guid = 1; guid <= 5; ++guid)
            w.answer(guid, id);
        w.pass(100ms);
        BOOST_TEST(w.store.groups.at(w.store.group_of(1)).members.size() == 3U);
        BOOST_TEST(lines(w.told(5)).back() == "notice 1");
        auto const told = lines(w.told(1));
        BOOST_TEST(Lines(told.end() - 2, told.end()) == (Lines{"notice 1", "notice 0"}), each);
    }
    { // One was in a group nobody spoke of yet: it comes out of it.
        Realm335 w(6);
        auto const id = w.proposed();
        for (Guid guid = 1; guid <= 4; ++guid)
            w.answer(guid, id);
        auto& other = w.store.groups[7];
        other.group = 7;
        other.leader = 5;
        other.members = {{5, 0, 0, "N5"}, {6, 0, 0, "N6"}};
        w.answer(5, id);
        w.pass(100ms);
        w.pass(100ms);
        BOOST_TEST(w.store.groups.at(w.store.group_of(1)).members.size() == 4U);
        BOOST_TEST(w.realm->finder.counters().not_made == 1U);
    }
}

BOOST_AUTO_TEST_CASE(two_groups_become_one)
{
    Realm335 w;
    w.group({3, 1});
    w.group({4, 2, 5});
    w.join(3, D);
    w.roles(1, T);
    w.join(4, D);
    w.roles(2, H);
    w.roles(5, D);
    w.pass(5s);
    auto const id = w.last(1, DungeonEventKind::proposal)->proposal.id;
    auto const group = w.store.group_of(4);
    for (Guid guid = 1; guid <= 5; ++guid)
        w.answer(guid, id);
    w.pass(100ms);
    for (Guid guid = 1; guid <= 5; ++guid)
        BOOST_TEST(w.store.group_of(guid) == group); // the larger one
    BOOST_TEST(w.store.groups.size() == 1U);
    BOOST_TEST(w.store.groups.at(group).leader == 4U);
    BOOST_TEST(w.realm->finder.counters().parties == 1U);
}

BOOST_AUTO_TEST_CASE(a_vote)
{
    Realm335 w;
    auto const group = w.party();
    w.uninvite(1, 4, "asleep");
    BOOST_TEST(w.store.group_of(4) == group); // its leader alone does not put it out
    BOOST_TEST(lines(w.told(1)) == (Lines{"vote on 1/2 of 3 yes"}), each);
    BOOST_TEST(lines(w.told(4)) == (Lines{"vote on 1/2 of 3 no"}), each);
    BOOST_TEST(w.last(2, DungeonEventKind::vote)->vote.reason == "asleep");
    BOOST_TEST(w.last(2, DungeonEventKind::vote)->vote.seconds == 30U);
    w.uninvite(2, 5); // one at a time
    BOOST_TEST(lines(w.told(2)) == (Lines{"vote on 1/2 of 3"}), each);
    w.vote(1, false); // it has voted
    w.vote(2, true);
    BOOST_TEST(lines(w.told(2)) == (Lines{"vote on 2/3 of 3 yes"}), each);
    w.vote(3, true);
    BOOST_TEST(lines(w.told(1)) == (Lines{"vote on 2/3 of 3 yes", "vote over 3/4 of 3 yes", w.list(1)->dungeon == keep ? "look again 1.202" : "look again 1.204"}), each);
    BOOST_TEST(lines(w.told(2)) == (Lines{"vote over 3/4 of 3 yes"}), each);
    BOOST_TEST(w.store.group_of(4) == 0U);
    BOOST_TEST(w.store.groups.at(group).members.size() == 4U);

    // Too few can still agree: over at once.
    w.forget();
    w.uninvite(2, 3); // anyone may ask
    w.vote(5, false);
    BOOST_TEST(lines(w.told(1)).back() == "vote over 1/3 of 3");
    BOOST_TEST(w.store.group_of(3) == group);
    // Nobody answers.
    w.uninvite(2, 3);
    w.pass(29s);
    BOOST_TEST(lines(w.told(1)).back() == "vote on 1/2 of 3");
    w.pass(1s);
    BOOST_TEST(lines(w.told(1)).back() == "vote over 1/2 of 3");
    BOOST_TEST(w.store.group_of(3) == group);
    // Its leader: another leads first.
    w.uninvite(2, 1);
    w.vote(3, true);
    w.vote(5, true);
    BOOST_TEST(w.store.group_of(1) == 0U);
    BOOST_TEST(w.store.groups.at(group).leader != 1U);
    // The one voted upon goes by itself.
    w.uninvite(2, 3);
    w.store.leave(group, 3, 0);
    BOOST_TEST(lines(w.told(5)).back() == "vote over 1/2 of 2");
    // Two of them: no vote, its leader does as anywhere.
    BOOST_TEST_REQUIRE(w.store.groups.at(group).members.size() == 2U);
    auto const leader = w.store.groups.at(group).leader;
    w.uninvite(leader, leader == 2 ? 5 : 2);
    BOOST_TEST(w.store.groups.empty());
}

BOOST_AUTO_TEST_CASE(no_vote_in_another_group)
{
    Realm335 w;
    w.group({1, 2, 3, 4});
    w.uninvite(1, 4);
    BOOST_TEST(w.store.group_of(4) == 0U);
    BOOST_TEST(w.told(1).empty());
}

// A party that has lost one looks for another: for its own dungeon, and those who are there are asked nothing.
BOOST_AUTO_TEST_CASE(another_in_its_place)
{
    Realm335 w;
    auto const group = w.party();
    auto const slot = w.realm->mirrors.group(group) != nullptr ? w.store.last : 0;
    BOOST_TEST(slot != 0U);
    w.store.leave(group, 5, 0);
    w.come(6);
    w.join(6, D, {keep, nerub});
    w.join(1, T | L, {old_one}); // whatever it asks
    BOOST_TEST(lines(w.told(1)).back() == "check 2 begins 1+3 2-4 3-8 4-8"); // what they were
    w.roles(2, H);
    w.roles(3, D);
    w.roles(4, D);
    w.pass(5s);
    BOOST_TEST(text(*w.last(1, DungeonEventKind::proposal)) == "proposal 0 silent 3SDG+ 4DG+ 8? 8DG+ 8DG+");
    BOOST_TEST(text(*w.last(6, DungeonEventKind::proposal)) == "proposal 0 3D+ 4D+ 8S? 8D+ 8D+");
    auto const id = w.last(6, DungeonEventKind::proposal)->proposal.id;
    (void)w.told(1);
    w.answer(6, id);
    w.pass(100ms);
    BOOST_TEST(w.store.group_of(6) == group);
    BOOST_TEST(lines(w.told(1)) == (Lines{"proposal 0 silent 3SDG+ 4DG+ 8+ 8DG+ 8DG+", "proposal 2 silent 3SDG+ 4DG+ 8+ 8DG+ 8DG+", "found", "notice 0"}), each);

    // While it waits, one more goes: the others still wait.
    w.store.leave(group, 6, 0);
    w.join(1, T);
    for (Guid guid = 2; guid <= 4; ++guid)
        w.roles(guid, guid == 2 ? H : D);
    BOOST_TEST(w.realm->finder.waiting() == 1U);
    (void)w.told(1);
    w.store.leave(group, 4, 0);
    BOOST_TEST(w.realm->finder.waiting() == 1U);
    BOOST_TEST(lines(w.told(4)).back() == "left both");
    BOOST_TEST(w.told(1).empty());
}

// The service falls: all of it is forgotten, and a party is a group like the others.
BOOST_AUTO_TEST_CASE(it_starts_again)
{
    Realm335 w;
    auto const group = w.party();
    w.again();
    for (Guid guid = 1; guid <= 5; ++guid)
        w.come(guid, 0, 75, link::Faction::alliance, 2);
    BOOST_TEST_REQUIRE(w.list(1).has_value());
    BOOST_TEST(w.list(1)->group == group);
    BOOST_TEST(w.list(1)->dungeon == 0U);
    w.command(1, DungeonVerb::status);
    BOOST_TEST(lines(w.told(1)) == (Lines{"now both"}), each);
    w.uninvite(1, 5);
    BOOST_TEST(w.store.group_of(5) == 0U);
}

BOOST_AUTO_TEST_CASE(the_other_versions_have_none)
{
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc})
    {
        Realm335 w;
        w.realm->rules.expansion = version;
        w.join(1, T);
        BOOST_TEST(w.told(1).empty());
        BOOST_TEST(w.realm->finder.entries() == 0U);
    }
}

BOOST_AUTO_TEST_CASE(what_comes_too_soon_waits)
{
    Realm335 w(0);
    w.join(1, T);
    w.come(1);
    BOOST_TEST(lines(w.told(1)) == (Lines{"join 0", "asked 6.261 queued"}), each);
    w.join(2, H); // it never comes
    w.now += 3s;
    w.realm->tick(w.now);
    BOOST_TEST(lines(w.told(2)) == (Lines{"join 13", "join_failed"}), each);
}

// Anybody does anything, for a long time: nobody is in two places, and every party is a good one.
BOOST_AUTO_TEST_CASE(anything_in_any_order)
{
    std::mt19937 random{335};
    auto const any = [&](std::uint32_t below) { return static_cast<std::uint32_t>(random() % below); };
    for (int round = 0; round < 40; ++round)
    {
        constexpr Guid players = 14;
        Realm335 w(0);
        std::map<Guid, std::uint64_t> epoch;
        std::set<Guid> here;
        static constexpr std::array<std::uint8_t, 10> classes{1, 2, 3, 4, 5, 6, 7, 8, 9, 11};
        auto const come = [&](Guid guid) {
            w.come(guid, classes.at(guid % classes.size()), static_cast<std::uint8_t>(68 + guid % 8), link::Faction::alliance, ++epoch[guid]);
            here.insert(guid);
        };
        for (Guid guid = 1; guid <= players; ++guid)
            come(guid);
        for (int step = 0; step < 400; ++step)
        {
            Guid const guid = 1 + any(players);
            if (!here.contains(guid))
            {
                come(guid);
                continue;
            }
            switch (any(12))
            {
            case 0:
            case 1:
            case 2: w.join(guid, static_cast<std::uint8_t>(any(16)), any(2) == 0 ? std::vector{random_80} : any(2) == 0 ? std::vector{keep} : std::vector{keep, nerub}); break;
            case 3: w.command(guid, DungeonVerb::leave); break;
            case 4:
            case 5: w.roles(guid, static_cast<std::uint8_t>(any(8) == 0 ? 0 : 2 + any(14))); break;
            case 6:
            case 7:
                if (auto const it = w.last(guid, DungeonEventKind::proposal))
                    for (Guid other = 1; other <= players; ++other)
                        if (here.contains(other) && any(8) != 0)
                            w.answer(other, it->proposal.id, any(12) != 0);
                break;
            case 8:
            {
                auto const other = 1 + any(players);
                if (auto const group = w.store.group_of(guid); group != 0)
                    any(3) == 0 ? w.store.leave(group, guid, 0) : w.uninvite(guid, other);
                else if (other != guid && here.contains(other) && w.store.group_of(other) == 0)
                    w.group({guid, other});
                break;
            }
            case 9: w.vote(guid, any(3) != 0); break;
            case 10:
                w.go(guid);
                here.erase(guid);
                break;
            default: w.pass(std::chrono::milliseconds{any(12'000)}); break;
            }
            w.store.serve();
            BOOST_TEST_REQUIRE(w.realm->finder.waiting() <= w.realm->finder.entries());
        }
        // Left alone, it comes to rest: no proposal, no check, and those who wait can make no party.
        w.pass(200s);
        w.pass(200s);
        w.pass(200s);
        BOOST_TEST_REQUIRE(w.realm->finder.proposals() == 0U);
        BOOST_TEST_REQUIRE(w.realm->finder.waiting() == w.realm->finder.entries());
        for (auto const& [id, group] : w.store.groups)
            BOOST_TEST_REQUIRE(group.members.size() <= 5U);
        std::set<Guid> seen;
        for (auto const& [id, group] : w.store.groups)
            for (auto const& member : group.members)
                BOOST_TEST_REQUIRE(seen.insert(member.character).second);
        for (auto const guid : here)
            w.go(guid);
        BOOST_TEST_REQUIRE(w.realm->finder.entries() == 0U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
