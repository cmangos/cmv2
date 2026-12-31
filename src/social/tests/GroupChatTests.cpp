// SPDX-License-Identifier: MIT
// The copies of the groups and the guilds, without network: loaded for those who come, changed in order, loaded again after a gap, dropped
// when nobody of them plays. Then what is said to a party, a raid, a guild, its officers, and who hears it.
#include "CoreSupport.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <map>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
namespace right = cm::link::msg::guild_right;

namespace
{

msg::GroupMirror group(std::uint32_t id, std::uint64_t version, bool raid, Guid leader,
                       std::vector<msg::GroupMember> members)
{
    return msg::GroupMirror{id, version, raid, leader, std::move(members)};
}

msg::GuildMirror guild(std::uint32_t id, std::uint64_t version, Guid leader, std::vector<msg::GuildMember> members)
{
    // Master and officer: everything; member: the guild's chat; listener: hears it; nobody.
    msg::GuildMirror out{id,
                         version,
                         leader,
                         {{0, right::all},
                          {1, right::all},
                          {2, right::chat_listen | right::chat_speak},
                          {3, right::chat_listen},
                          {4, 0}},
                         std::move(members)};
    out.name = "Les Veilleurs";
    return out;
}

msg::SocialProfile profile(Guid guid, std::uint32_t group_id = 0, std::uint64_t group_version = 0,
                           std::uint32_t guild_id = 0, std::uint64_t guild_version = 0)
{
    return msg::SocialProfile{guid, true, group_id, group_version, guild_id, guild_version};
}

// Answers every load from `groups` and `guilds` as the store would.
struct Store
{
    std::map<std::uint32_t, msg::GroupMirror> groups;
    std::map<std::uint32_t, msg::GuildMirror> guilds;

    msg::MirrorLoaded answer(msg::MirrorLoad const& load) const
    {
        msg::MirrorLoaded out;
        for (auto const guid : load.characters)
        {
            auto p = profile(guid);
            for (auto const& [id, g] : groups)
                if (std::ranges::find(g.members, guid, &msg::GroupMember::character) != g.members.end())
                {
                    p.group = id;
                    p.group_version = g.version;
                }
            for (auto const& [id, g] : guilds)
                if (std::ranges::find(g.members, guid, &msg::GuildMember::character) != g.members.end())
                {
                    p.guild = id;
                    p.guild_version = g.version;
                }
            out.profiles.push_back(p);
        }
        for (auto const& asked : load.groups)
        {
            auto const it = groups.find(asked.id);
            if (it == groups.end())
                out.gone_groups.push_back(asked.id);
            else if (it->second.version != asked.version)
                out.groups.push_back(it->second);
        }
        for (auto const& asked : load.guilds)
        {
            auto const it = guilds.find(asked.id);
            if (it == guilds.end())
                out.gone_guilds.push_back(asked.id);
            else if (it->second.version != asked.version)
                out.guilds.push_back(it->second);
        }
        return out;
    }

    // Serves every load the mirrors want; the characters that became ready.
    std::vector<Guid> serve(Mirrors& mirrors, Clock::time_point now) const
    {
        std::vector<Guid> ready;
        while (auto load = mirrors.next_load(now))
            mirrors.loaded(*load, answer(*load), ready);
        return ready;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(mirrors)

BOOST_AUTO_TEST_CASE(a_character_s_group_and_guild_are_loaded_when_it_comes)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    store.groups[1] = group(1, 3, true, 4211, {{4211, 0, 0}, {4212, 1, msg::group_member::assistant}});
    store.guilds[11] = guild(11, 5, 4212, {{4211, 2}, {4212, 0}, {9999, 3}});
    mirrors.entered(4211);
    BOOST_TEST(!mirrors.next_load(now)); // the link is down: nothing goes
    mirrors.connected({});
    auto const first = mirrors.next_load(now);
    BOOST_REQUIRE(first);
    BOOST_TEST(first->realm == 1u);
    BOOST_TEST(first->characters == std::vector<std::uint32_t>{4211});
    BOOST_TEST(first->groups.empty());
    std::vector<Guid> ready;
    mirrors.loaded(*first, store.answer(*first), ready);
    BOOST_TEST(ready.empty()); // its group and guild are not held yet
    BOOST_TEST(!mirrors.ready(4211));
    auto const second = mirrors.next_load(now);
    BOOST_REQUIRE(second);
    BOOST_TEST(second->characters.empty());
    BOOST_REQUIRE(second->groups.size() == 1u);
    BOOST_TEST(second->groups[0].id == 1u);
    BOOST_TEST(second->groups[0].version == 0u);
    BOOST_REQUIRE(second->guilds.size() == 1u);
    mirrors.loaded(*second, store.answer(*second), ready);
    BOOST_TEST(ready == std::vector<Guid>{4211});
    BOOST_TEST(mirrors.ready(4211));
    auto const* g = mirrors.group_of(4211);
    BOOST_REQUIRE(g != nullptr);
    BOOST_TEST(g->raid);
    BOOST_TEST(g->leader == 4211u);
    BOOST_TEST(g->version == 3u);
    auto const* guild_of = mirrors.guild_of(4211);
    BOOST_REQUIRE(guild_of != nullptr);
    BOOST_TEST(guild_of->rights(4211) == (right::chat_listen | right::chat_speak));
    BOOST_TEST(guild_of->rights(9999) == right::chat_listen); // offline members are in the mirror too
    BOOST_TEST(mirrors.counters().profiles == 1u);
    BOOST_TEST(mirrors.counters().snapshots == 2u);

    // A second member comes: its profile only (the objects are held).
    mirrors.entered(4212);
    auto const third = mirrors.next_load(now);
    BOOST_REQUIRE(third);
    BOOST_TEST(third->groups.empty());
    BOOST_TEST(third->guilds.empty());
    ready.clear();
    mirrors.loaded(*third, store.answer(*third), ready);
    BOOST_TEST(ready == std::vector<Guid>{4212});
    BOOST_TEST(!mirrors.next_load(now));
}

BOOST_AUTO_TEST_CASE(a_character_without_group_nor_guild_is_ready_at_its_profile)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    mirrors.connected({});
    mirrors.entered(4211);
    BOOST_TEST(store.serve(mirrors, now) == std::vector<Guid>{4211});
    BOOST_TEST(mirrors.group_of(4211) == nullptr);
    BOOST_TEST(mirrors.guild_of(4211) == nullptr);
}

BOOST_AUTO_TEST_CASE(changes_apply_in_order_a_gap_reloads_and_what_comes_meanwhile_waits)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    store.groups[1] = group(1, 3, false, 4211, {{4211, 0, 0}, {4212, 0, 0}});
    mirrors.connected({});
    mirrors.entered(4211);
    mirrors.entered(4212);
    store.serve(mirrors, now);
    BOOST_REQUIRE(mirrors.group_of(4212) != nullptr);
    std::vector<Guid> ready;

    // v4: Bob leaves; v3 again: stale.
    mirrors.apply(msg::GroupChanged{1, 1, 4, msg::GroupChange::left, 4212, 0, 0, false}, ready);
    BOOST_TEST(mirrors.group_of(4212) == nullptr);
    BOOST_TEST(mirrors.group(1)->members.size() == 1u);
    mirrors.apply(msg::GroupChanged{1, 1, 3, msg::GroupChange::joined, 4212, 0, 0, false}, ready);
    BOOST_TEST(mirrors.counters().stale == 1u);
    BOOST_TEST(mirrors.group_of(4212) == nullptr);

    // v6 after v4: v5 was lost. The group is asked again with the version held.
    store.groups[1] = group(1, 6, true, 4211, {{4211, 0, 0}, {4213, 2, 0}});
    mirrors.apply(msg::GroupChanged{1, 1, 6, msg::GroupChange::raid, 0, 0, 0, true}, ready);
    BOOST_TEST(mirrors.counters().gaps == 1u);
    BOOST_TEST(!mirrors.group(1)->raid);
    auto const load = mirrors.next_load(now);
    BOOST_REQUIRE(load);
    BOOST_REQUIRE(load->groups.size() == 1u);
    BOOST_TEST(load->groups[0].version == 4u);
    // v7 comes before the snapshot (v6): it waits, then applies on top of it.
    mirrors.apply(msg::GroupChanged{1, 1, 7, msg::GroupChange::leader, 4213, 0, 0, false}, ready);
    BOOST_TEST(mirrors.group(1)->version == 4u);
    mirrors.loaded(*load, store.answer(*load), ready);
    BOOST_TEST(mirrors.group(1)->version == 7u);
    BOOST_TEST(mirrors.group(1)->raid);
    BOOST_TEST(mirrors.group(1)->leader == 4213u);
    BOOST_TEST(mirrors.group(1)->member(4213)->subgroup == 2u);

    // Disbanded: Maria is in no group any more.
    mirrors.apply(msg::GroupChanged{1, 1, 8, msg::GroupChange::disbanded, 0, 0, 0, false}, ready);
    BOOST_TEST(mirrors.group(1) == nullptr);
    BOOST_TEST(mirrors.group_of(4211) == nullptr);
    BOOST_TEST(mirrors.ready(4211));
}

BOOST_AUTO_TEST_CASE(guild_changes_move_ranks_and_rights)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    store.guilds[11] = guild(11, 1, 4212, {{4211, 3}, {4212, 0}});
    mirrors.connected({});
    mirrors.entered(4211);
    store.serve(mirrors, now);
    std::vector<Guid> ready;
    auto const* g = mirrors.guild_of(4211);
    BOOST_REQUIRE(g != nullptr);
    BOOST_TEST(g->rights(4211) == right::chat_listen);
    mirrors.apply(msg::GuildChanged{1, 11, 2, msg::GuildChange::member_rank, 4211, 2, 0}, ready);
    BOOST_TEST(mirrors.guild_of(4211)->rights(4211) == (right::chat_listen | right::chat_speak));
    mirrors.apply(msg::GuildChanged{1, 11, 3, msg::GuildChange::rank_rights, 0, 2, right::chat_listen}, ready);
    BOOST_TEST(mirrors.guild_of(4211)->rights(4211) == right::chat_listen);
    mirrors.apply(msg::GuildChanged{1, 11, 4, msg::GuildChange::left, 4211, 0, 0}, ready);
    BOOST_TEST(mirrors.guild_of(4211) == nullptr);
    BOOST_TEST(mirrors.guild(11) != nullptr); // still held: released later
}

BOOST_AUTO_TEST_CASE(a_change_that_brings_in_a_character_loads_its_object)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    mirrors.connected({});
    mirrors.entered(4211);
    store.serve(mirrors, now);
    std::vector<Guid> ready;
    // A group of nobody here: ignored.
    mirrors.apply(msg::GroupChanged{1, 5, 2, msg::GroupChange::joined, 7777, 0, 0, false}, ready);
    BOOST_TEST(mirrors.counters().ignored == 1u);
    BOOST_TEST(!mirrors.next_load(now));
    // Maria joins group 9 (new to us): loaded, then she is in it.
    store.groups[9] = group(9, 2, false, 7777, {{7777, 0, 0}, {4211, 0, 0}});
    mirrors.apply(msg::GroupChanged{1, 9, 2, msg::GroupChange::joined, 4211, 0, 0, false}, ready);
    store.serve(mirrors, now);
    BOOST_REQUIRE(mirrors.group_of(4211) != nullptr);
    BOOST_TEST(mirrors.group_of(4211)->id == 9u);
    BOOST_TEST(mirrors.group(9)->version == 2u);
}

// A profile that names a later version than the one held: a change was lost on the way.
BOOST_AUTO_TEST_CASE(a_profile_ahead_of_its_group_loads_it_again)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    store.groups[1] = group(1, 3, false, 4211, {{4211, 0, 0}, {4212, 0, 0}});
    mirrors.connected({});
    mirrors.entered(4211);
    store.serve(mirrors, now);
    store.groups[1] = group(1, 5, true, 4212, {{4211, 0, 0}, {4212, 0, 0}});
    mirrors.entered(4212);
    store.serve(mirrors, now);
    BOOST_TEST(mirrors.group(1)->version == 5u);
    BOOST_TEST(mirrors.group(1)->leader == 4212u);
}

BOOST_AUTO_TEST_CASE(a_reconnection_asks_everything_held_with_its_version)
{
    auto const now = Clock::now();
    Mirrors mirrors{1};
    Store store;
    store.groups[1] = group(1, 3, false, 4211, {{4211, 0, 0}, {4212, 0, 0}});
    store.guilds[11] = guild(11, 5, 4211, {{4211, 0}});
    mirrors.connected({});
    mirrors.entered(4211);
    mirrors.entered(4212);
    store.serve(mirrors, now);
    mirrors.disconnected();
    // While cut: Bob left the group (v4), the guild did not change.
    store.groups[1] = group(1, 4, false, 4211, {{4211, 0, 0}});
    std::vector<Guid> const online{4211, 4212};
    mirrors.connected(online);
    auto const load = mirrors.next_load(now);
    BOOST_REQUIRE(load);
    BOOST_TEST(load->characters.size() == 2u);
    BOOST_REQUIRE(load->groups.size() == 1u);
    BOOST_TEST(load->groups[0].version == 3u);
    BOOST_REQUIRE(load->guilds.size() == 1u);
    BOOST_TEST(load->guilds[0].version == 5u);
    auto const answer = store.answer(*load);
    BOOST_TEST(answer.groups.size() == 1u); // only what changed comes back
    BOOST_TEST(answer.guilds.empty());
    std::vector<Guid> ready;
    mirrors.loaded(*load, answer, ready);
    BOOST_TEST(mirrors.group_of(4212) == nullptr);
    BOOST_TEST(mirrors.group(1)->version == 4u);
    BOOST_TEST(mirrors.ready(4212)); // ready all along: a revalidation never holds the chat back
    BOOST_TEST(mirrors.counters().revalidations == 2u);
}

BOOST_AUTO_TEST_CASE(a_failed_load_is_asked_again_and_objects_nobody_uses_are_released)
{
    auto now = Clock::now();
    Mirrors mirrors{1, MirrorLimits{.keep = 10s, .retry = 2s, .buffered = 256}};
    Store store;
    store.groups[1] = group(1, 3, false, 4211, {{4211, 0, 0}});
    mirrors.connected({});
    mirrors.entered(4211);
    auto const load = mirrors.next_load(now);
    BOOST_REQUIRE(load);
    mirrors.failed(*load, now);
    BOOST_TEST(!mirrors.next_load(now + 1s)); // not before the retry
    store.serve(mirrors, now + 3s);
    BOOST_REQUIRE(mirrors.group_of(4211) != nullptr);
    mirrors.offline(4211);
    now += 5s;
    mirrors.tick(now);
    mirrors.tick(now + 5s); // idle for 5 s: kept
    BOOST_TEST(mirrors.groups() == 1u);
    mirrors.tick(now + 11s);
    BOOST_TEST(mirrors.groups() == 0u);
    BOOST_TEST(mirrors.counters().released == 1u);
}

BOOST_AUTO_TEST_SUITE_END()

// --- The chat of groups and guilds ----------------------------------------------------------------------------------

namespace
{

// A raid of six on two relays: Lea leads (subgroup 0, relay A), Ana assists (0, B), Bob (0, A), Cid (1, B), Dan (1, A)
// in a battleground, Eva (1, B). A guild: Lea master, Ana officer, Bob member, Cid listener, Dan nobody; Eva not in it.
struct Fixture : World
{
    Store store;

    static constexpr Guid lea = 5001, ana = 5002, bob = 5003, cid = 5004, dan = 5005, eva = 5006;

    Fixture()
    {
        store.groups[1] = group(1, 1, true, lea,
                                {{lea, 0, 0}, {ana, 0, msg::group_member::assistant}, {bob, 0, 0}, {cid, 1, 0},
                                 {dan, 1, 0}, {eva, 1, 0}});
        store.guilds[11] = guild(11, 1, lea, {{lea, 0}, {ana, 1}, {bob, 2}, {cid, 3}, {dan, 4}});
        realm->mirrors.connected({});
        come(lea, "Lea", relay_a, 1);
        come(ana, "Ana", relay_b, 2);
        come(bob, "Bob", relay_a, 3);
        come(cid, "Cid", relay_b, 4);
        auto in_battle = player(dan, 100 + dan, "Dan", {relay_a, 5});
        in_battle.facts.map_type = msg::MapType::battleground;
        enter(map_1, in_battle);
        come(eva, "Eva", relay_b, 6);
        serve();
    }
    void serve() { realm->mirrors_came(store.serve(realm->mirrors, now), now); }
    void come(Guid guid, std::string name, std::uint64_t relay, std::uint64_t session)
    {
        enter(map_1, player(guid, 100 + guid, std::move(name), {relay, session}));
    }

    void say(Guid guid, msg::ChatType type, std::string text, std::uint32_t language = 7)
    {
        auto const* p = realm->presence.find(guid);
        BOOST_REQUIRE(p != nullptr);
        chat().on_chat(p->route.relay,
                      msg::ChatSend{p->route.session, p->account, guid, type, language, 0, {}, std::move(text)}, now);
    }

    Chat& chat() { return realm->chat; }

    // The sessions that received `text`, relay A's then relay B's, and the copies each relay got.
    struct Got
    {
        std::vector<std::uint64_t> a, b;
        std::size_t copies_a = 0, copies_b = 0;
        msg::ChatEvent event;
    };
    Got got(std::string const& text) const
    {
        Got out;
        for (auto const& e : a->all<msg::ChatEvent>())
            if (e.text == text)
            {
                ++out.copies_a;
                std::ranges::copy(sessions_of(e), std::back_inserter(out.a));
                out.event = e;
            }
        for (auto const& e : b->all<msg::ChatEvent>())
            if (e.text == text)
            {
                ++out.copies_b;
                std::ranges::copy(sessions_of(e), std::back_inserter(out.b));
                out.event = e;
            }
        std::ranges::sort(out.a);
        std::ranges::sort(out.b);
        return out;
    }
};

using Sessions = std::vector<std::uint64_t>;

} // namespace

BOOST_AUTO_TEST_SUITE(group_chat)

BOOST_FIXTURE_TEST_CASE(party_chat_in_a_raid_stays_in_the_subgroup_and_raid_chat_reaches_all, Fixture)
{
    say(bob, msg::ChatType::party, "p1");
    auto const party = got("p1");
    BOOST_TEST(party.a == (Sessions{1, 3})); // Lea, Bob (the sender too)
    BOOST_TEST(party.b == Sessions{2});      // Ana
    BOOST_TEST(party.copies_a == 1u);        // one copy per relay
    BOOST_TEST(party.copies_b == 1u);
    BOOST_TEST((party.event.type == msg::ChatEventType::party));
    BOOST_TEST(party.event.language == 7u);
    BOOST_TEST(party.event.sender.name == "Bob");
    say(lea, msg::ChatType::party, "p2"); // who leads the raid is marked there too
    BOOST_TEST((got("p2").event.type == msg::ChatEventType::party_leader));

    say(cid, msg::ChatType::raid, "r1");
    auto const raid = got("r1");
    BOOST_TEST(raid.a == (Sessions{1, 3, 5}));
    BOOST_TEST(raid.b == (Sessions{2, 4, 6}));
    BOOST_TEST(chat().counters().group_messages == 3u);
    BOOST_TEST(chat().counters().group_deliveries == 12u);
}

BOOST_FIXTURE_TEST_CASE(raid_leader_and_raid_warning_are_kept_to_the_leader_and_assistants, Fixture)
{
    say(bob, msg::ChatType::raid_leader, "no");
    say(lea, msg::ChatType::raid_leader, "rl");
    say(bob, msg::ChatType::raid_warning, "no either");
    say(ana, msg::ChatType::raid_warning, "rw");
    BOOST_TEST(got("no").copies_a + got("no").copies_b == 0u);
    BOOST_TEST(got("no either").copies_a + got("no either").copies_b == 0u);
    BOOST_TEST(chat().counters().refused == 2u);
    BOOST_TEST(got("rl").a == (Sessions{1, 3, 5}));
    BOOST_TEST((got("rl").event.type == msg::ChatEventType::raid_leader));
    // A raid warning skips Dan, in a battleground.
    auto const warning = got("rw");
    BOOST_TEST(warning.a == (Sessions{1, 3}));
    BOOST_TEST(warning.b == (Sessions{2, 4, 6}));
    BOOST_TEST(a->all<msg::SystemEvent>().empty()); // refused in silence: the client does not offer it
}

BOOST_FIXTURE_TEST_CASE(in_a_party_raid_chat_is_refused_and_raid_warnings_follow_the_realm, Fixture)
{
    store.groups[1] = group(1, 2, false, lea, {{lea, 0, 0}, {bob, 0, 0}, {cid, 0, 0}});
    std::vector<Guid> ready;
    realm->mirrors.apply(msg::GroupChanged{1, 1, 2, msg::GroupChange::raid, 0, 0, 0, false}, ready);
    BOOST_TEST(!realm->mirrors.group(1)->raid);
    say(bob, msg::ChatType::raid, "not a raid");
    BOOST_TEST(got("not a raid").copies_a == 0u);
    // 2.4.3: every member of a party may warn.
    realm->rules.expansion = link::Expansion::tbc;
    say(bob, msg::ChatType::raid_warning, "anyone in a party");
    BOOST_TEST(got("anyone in a party").copies_a == 1u);
    // The others: nobody in a party, the leader neither.
    realm->rules.expansion = link::Expansion::wotlk;
    say(lea, msg::ChatType::raid_warning, "restricted");
    BOOST_TEST(got("restricted").copies_a == 0u);
    BOOST_TEST(chat().counters().refused == 2u); // the raid chat, then this one
}

// 3.3.5a's client may think that it is in a group still; its add-ons do. The others are told nothing: they have no words for it. That it
// is in no guild, all three can say.
BOOST_FIXTURE_TEST_CASE(who_speaks_to_a_group_it_is_not_in, Fixture)
{
    come(5007, "Alone", relay_a, 7);
    serve();
    auto const told = [&] {
        std::vector<msg::ChatType> out;
        for (auto const& one : a->all<msg::SystemEvent>())
        {
            BOOST_TEST((one.kind == msg::SystemKind::not_in_group));
            BOOST_TEST(sessions_of(one) == Sessions{7});
            out.push_back(one.chat);
        }
        return out;
    };
    auto const speak = [&] {
        for (auto const type : {msg::ChatType::party, msg::ChatType::raid, msg::ChatType::raid_leader, msg::ChatType::guild})
            say(5007, type, "anyone?");
        chat().on_addon(relay_a, msg::AddonSend{7, 5107, 5007, msg::ChatType::raid, {}, raw("DBM\tpull")}, now);
    };
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc})
    {
        realm->rules.expansion = version;
        speak();
        BOOST_TEST((told() == std::vector{msg::ChatType::guild}));
        a->sent.clear();
    }
    realm->rules.expansion = link::Expansion::wotlk;
    speak();
    BOOST_TEST((told() == std::vector{msg::ChatType::party, msg::ChatType::raid, msg::ChatType::raid_leader, msg::ChatType::guild, msg::ChatType::raid}));
    // In a party, there is no raid either; what a raid's member may not say is refused in silence.
    a->sent.clear();
    say(bob, msg::ChatType::raid_leader, "no");
    BOOST_TEST(a->sent.empty());
    store.groups[1] = group(1, 2, false, lea, {{lea, 0, 0}, {bob, 0, 0}});
    std::vector<Guid> ready;
    realm->mirrors.apply(msg::GroupChanged{1, 1, 2, msg::GroupChange::raid, 0, 0, 0, false}, ready);
    say(bob, msg::ChatType::raid, "a raid?");
    BOOST_REQUIRE(a->all<msg::SystemEvent>().size() == 1u);
    BOOST_TEST((a->all<msg::SystemEvent>()[0].chat == msg::ChatType::raid));
}

BOOST_FIXTURE_TEST_CASE(guild_and_officer_chat_follow_the_ranks_rights, Fixture)
{
    say(bob, msg::ChatType::guild, "g1", 7);
    auto const g = got("g1");
    BOOST_TEST(g.a == (Sessions{1, 3})); // Lea, Bob; not Dan (no right)
    BOOST_TEST(g.b == (Sessions{2, 4})); // Ana, Cid (hears only); not Eva (not a member)
    BOOST_TEST(g.event.language == 7u);   // as it was spoken
    BOOST_TEST((g.event.type == msg::ChatEventType::guild));
    say(cid, msg::ChatType::guild, "cid may not speak");
    BOOST_TEST(got("cid may not speak").copies_b == 0u);
    say(bob, msg::ChatType::officer, "bob is no officer");
    BOOST_TEST(got("bob is no officer").copies_a == 0u);
    say(ana, msg::ChatType::officer, "o1");
    auto const o = got("o1");
    BOOST_TEST(o.a == Sessions{1});
    BOOST_TEST(o.b == Sessions{2});
    say(eva, msg::ChatType::guild, "eva has no guild");
    BOOST_TEST(chat().counters().no_group == 1u);
    BOOST_TEST(chat().counters().refused == 2u);
    BOOST_TEST(chat().counters().guild_messages == 2u);
}

// Who is not heard is told why: it has no guild, or its rank there may not speak. An add-on too, in every version.
BOOST_FIXTURE_TEST_CASE(who_is_not_heard_by_a_guild_is_told_why, Fixture)
{
    struct Told
    {
        std::uint64_t session;
        msg::ChatType chat;
        std::string guild;
        bool operator==(Told const&) const = default;
    };
    auto const told = [&] {
        std::vector<Told> out;
        auto const take = [&out](RecordingPort& port) {
            for (auto const& one : port.all<msg::SystemEvent>())
            {
                BOOST_TEST((one.kind == msg::SystemKind::not_in_group));
                BOOST_REQUIRE(one.to.size() == 1u);
                out.push_back({one.to[0].session, one.chat, one.name});
            }
            port.sent.clear();
        };
        take(*a);
        take(*b);
        return out;
    };
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        realm->rules.expansion = version;
        say(bob, msg::ChatType::guild, "heard");
        BOOST_TEST(told().empty());
        say(bob, msg::ChatType::officer, "no officer");
        BOOST_TEST((told() == std::vector{Told{3, msg::ChatType::officer, "Les Veilleurs"}}));
        say(cid, msg::ChatType::guild, "who only listens");
        BOOST_TEST((told() == std::vector{Told{4, msg::ChatType::guild, "Les Veilleurs"}}));
        say(eva, msg::ChatType::guild, "no guild");
        say(eva, msg::ChatType::officer, "no guild");
        auto const without = told();
        BOOST_REQUIRE(without.size() == 2u);
        BOOST_TEST(without[0].guild.empty());
        BOOST_TEST((without[1].chat == msg::ChatType::officer));
        chat().on_addon(relay_a, msg::AddonSend{3, 100 + bob, bob, msg::ChatType::officer, {}, raw("LGP\tx")}, now);
        BOOST_TEST((told() == std::vector{Told{3, msg::ChatType::officer, "Les Veilleurs"}}));
    }
}

BOOST_FIXTURE_TEST_CASE(the_language_of_a_group_message, Fixture)
{
    say(bob, msg::ChatType::party, "common", 7);
    BOOST_TEST(got("common").event.language == 7u);
    say(bob, msg::ChatType::party, "orcish", 1);
    BOOST_TEST(b->all<msg::SystemEvent>().empty());
    BOOST_TEST(a->all<msg::SystemEvent>().size() == 1u); // Bob does not speak it
    BOOST_TEST((a->all<msg::SystemEvent>()[0].kind == msg::SystemKind::language_not_known));
    realm->rules.set_shared(Together::group);
    say(bob, msg::ChatType::party, "shared", 7);
    BOOST_TEST(got("shared").event.language == 0u);
    say(bob, msg::ChatType::guild, "a guild of one side", 7);
    BOOST_TEST(got("a guild of one side").event.language == 7u);
    realm->rules.set_shared(Together::guild);
    say(bob, msg::ChatType::guild, "a guild of both", 7);
    BOOST_TEST(got("a guild of both").event.language == 0u);
    realm->rules.shared = 0;
    auto facts = realm->presence.find(bob)->facts;
    facts.gm_on = true;
    realm->presence.facts(map_1, bob, 1, facts);
    say(bob, msg::ChatType::party, "gm", 7);
    BOOST_TEST(got("gm").event.language == 0u);
    facts.gm_on = false;
    facts.language_forced = true;
    facts.forced_language = 33;
    realm->presence.facts(map_1, bob, 1, facts);
    say(bob, msg::ChatType::party, "forced", 7);
    BOOST_TEST(got("forced").event.language == 33u);
}

BOOST_FIXTURE_TEST_CASE(a_muted_member_is_told_and_an_addon_message_goes_to_the_guild, Fixture)
{
    set_account(100 + bob, 0, 60s, now);
    say(bob, msg::ChatType::guild, "muted");
    BOOST_TEST(got("muted").copies_a == 0u);
    BOOST_REQUIRE(a->all<msg::SystemEvent>().size() == 1u);
    BOOST_TEST((a->all<msg::SystemEvent>()[0].kind == msg::SystemKind::muted));
    // Addons: neither mute nor language; the same receivers.
    chat().on_addon(relay_a, msg::AddonSend{3, 100 + bob, bob, msg::ChatType::guild, {}, raw("DBM\t\xFFpull")}, now);
    auto const addons = b->all<msg::AddonEvent>();
    BOOST_REQUIRE(addons.size() == 1u);
    auto sessions = sessions_of(addons[0]);
    std::ranges::sort(sessions);
    BOOST_TEST(sessions == (Sessions{2, 4}));
    BOOST_TEST((addons[0].text == raw("DBM\t\xFFpull")));
    BOOST_TEST(chat().counters().addon_groups == 1u);
}

BOOST_FIXTURE_TEST_CASE(a_member_in_transit_between_two_maps_still_receives, Fixture)
{
    Presence::Changes changes;
    realm->presence.leave(map_1, cid, 1, msg::LeaveReason::transfer_out, now, changes);
    BOOST_TEST(realm->presence.find(cid)->in_transit);
    say(lea, msg::ChatType::raid, "moving");
    BOOST_TEST(got("moving").b == (Sessions{2, 4, 6}));
}

BOOST_FIXTURE_TEST_CASE(a_message_waits_for_its_sender_s_mirrors, Fixture)
{
    // Fay comes into the world; her profile is not in yet.
    store.groups[1].members.push_back({5007, 1, 0});
    store.groups[1].version = 2;
    std::vector<Guid> ready;
    realm->mirrors.apply(msg::GroupChanged{1, 1, 2, msg::GroupChange::joined, 5007, 1, 0, false}, ready);
    come(5007, "Fay", relay_b, 7);
    BOOST_TEST(!realm->mirrors.ready(5007));
    say(5007, msg::ChatType::raid, "early");
    BOOST_TEST(chat().waiting() == 1u);
    BOOST_TEST(got("early").copies_a == 0u);
    serve();
    BOOST_TEST(chat().waiting() == 0u);
    BOOST_TEST(got("early").a == (Sessions{1, 3, 5}));
    // A whisper behind a group message that waits keeps its place.
    store.groups[1].members.push_back({5009, 1, 0});
    store.groups[1].version = 3;
    realm->mirrors.apply(msg::GroupChanged{1, 1, 3, msg::GroupChange::joined, 5009, 1, 0, false}, ready);
    come(5009, "Hal", relay_b, 9);
    say(5009, msg::ChatType::raid, "first");
    chat().on_chat(relay_b, msg::ChatSend{9, 100 + 5009, 5009, msg::ChatType::whisper, 7, 0, "Lea", "second"}, now);
    BOOST_TEST(chat().waiting() == 2u);
    chat().entered(std::vector<Guid>{5009}, now); // presence again, mirrors still out: both wait
    BOOST_TEST(chat().waiting() == 2u);
    serve();
    BOOST_TEST(chat().waiting() == 0u);
    std::vector<std::string> order;
    for (auto const& event : a->all<msg::ChatEvent>())
        if (event.text == "first" || event.text == "second")
            order.push_back(event.text);
    BOOST_TEST(order == (std::vector<std::string>{"first", "second"}));
    // Without the store's answer, after the wait: chat unavailable.
    come(5008, "Gus", relay_b, 8);
    say(5008, msg::ChatType::party, "never");
    chat().tick(now + 3s);
    auto const notices = b->all<msg::SystemEvent>();
    BOOST_REQUIRE(!notices.empty());
    BOOST_TEST((notices.back().kind == msg::SystemKind::chat_unavailable));
    BOOST_TEST(sessions_of(notices.back()) == Sessions{8});
}

BOOST_AUTO_TEST_SUITE_END()
