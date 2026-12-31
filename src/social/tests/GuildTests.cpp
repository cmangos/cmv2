// SPDX-License-Identifier: MIT
// The guilds of a realm, without network: what is asked is looked at here, then asked of the store (answered here by hand); what comes back
// from it becomes what the members are told. Invitations, the roster, who comes and goes, what the map is told.
#include "CoreSupport.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <map>

using namespace cm;
using namespace cm::social;
using namespace cm::social::test;
namespace right = cm::link::msg::guild_right;
using msg::GuildCode;
using msg::GuildEventKind;
using msg::GuildVerb;

namespace
{

constexpr std::int64_t unix_now = 1'800'000'000;

msg::GuildMember member(Guid guid, std::uint8_t rank, std::string name, std::string officer_note = {})
{
    msg::GuildMember m;
    m.character = guid;
    m.rank = rank;
    m.name = std::move(name);
    m.officer_note = std::move(officer_note);
    m.public_note = "note of " + m.name;
    m.logout_at = unix_now - 3600;
    m.level = 60;
    return m;
}

// Lea masters guild 11: Ana officer, Bob member, Cid initiate (rank 4, offline). Eva and Zed in no guild, Zed of the
// Horde. Lea, Ana, Eva and Zed on relay A; Bob on relay B.
struct Veilleurs : World
{
    msg::GuildMirror guild;
    struct Asked
    {
        msg::GuildEdit edit;
        std::function<void(std::optional<msg::GuildEditResult>)> done;
    };
    std::vector<Asked> asked;
    msg::GuildLog log;
    std::map<Guid, std::pair<std::uint32_t, std::uint8_t>> above_heads; // what the map was told last

    static constexpr Guid lea = 5001, ana = 5002, bob = 5003, cid = 5004, eva = 5005, zed = 5006;

    Veilleurs()
    {
        guild.guild = 11;
        guild.version = 7;
        guild.leader = lea;
        guild.name = "Les Veilleurs";
        guild.motd = "Raid at nine";
        guild.ranks = {{0, right::all, "Master"},
                       {1, right::all, "Officer"},
                       {2, right::member | right::invite, "Veteran"},
                       {3, right::member, "Member"},
                       {4, right::member, "Initiate"}};
        guild.members = {member(lea, 0, "Lea"), member(ana, 1, "Ana"), member(bob, 3, "Bob", "slacker"),
                         member(cid, 4, "Cid")};
        realm->guilds.set_store([this](msg::GuildEdit const& edit, auto done) {
            asked.push_back({edit, std::move(done)});
            return true;
        }, [this](msg::GuildLogQuery const&, auto const& done) {
            done(log);
            return true;
        });
        realm->guilds.set_map([this](Player const& who, std::uint32_t its_guild, std::uint8_t rank) { above_heads[who.guid] = {its_guild, rank}; });
        realm->guilds.set_clock([] { return unix_now; });
        realm->mirrors.connected({});
        come(lea, "Lea", relay_a, 1);
        come(ana, "Ana", relay_a, 2);
        come(bob, "Bob", relay_b, 3);
        come(eva, "Eva", relay_a, 5);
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
                if (std::ranges::find(guild.members, guid, &msg::GuildMember::character) != guild.members.end())
                {
                    p.guild = guild.guild;
                    p.guild_version = guild.version;
                }
                out.profiles.push_back(p);
            }
            for (auto const& g : load->guilds)
                if (g.version != guild.version)
                    out.guilds.push_back(guild);
            realm->mirrors.loaded(*load, out, ready);
        }
        realm->mirrors_came(ready, now);
    }

    void come(Guid guid, std::string name, std::uint64_t relay, std::uint64_t session)
    {
        enter(map_1, player(guid, 100 + guid, std::move(name), {relay, session}));
    }

    void command(Guid guid, GuildVerb verb, std::string target = {}, std::string text = {})
    {
        auto const* p = realm->presence.find(guid);
        BOOST_REQUIRE(p != nullptr);
        msg::GuildCommand c;
        c.session = p->route.session;
        c.account = p->account;
        c.character = guid;
        c.verb = verb;
        c.target = std::move(target);
        c.text = std::move(text);
        realm->chat.on_guild(p->route.relay, c, now);
    }

    // The store's answer to what was asked it. It may be asked again at once: `asked` grows meanwhile.
    void answer(std::size_t at, msg::GuildResult result, std::uint64_t version)
    {
        auto const done = asked.at(at).done;
        done(msg::GuildEditResult{result, version});
    }

    // the store's change after its commit, as the social service receives it.
    void change(msg::GuildChanged c)
    {
        c.realm = 1;
        c.guild = guild.guild;
        c.version = ++guild.version;
        std::vector<Guid> ready;
        realm->mirrors.apply(c, ready);
        realm->mirrors_came(ready, now);
    }

    // The guild events session `session` of `port` received.
    std::vector<msg::GuildEvent> events(RecordingPort const& port, std::uint64_t session)
    {
        distributor.pump();
        std::vector<msg::GuildEvent> out;
        for (auto const& e : port.all<msg::GuildEvent>())
            if (std::ranges::contains(e.to, session, &msg::Recipient::session))
                out.push_back(e);
        return out;
    }
    std::optional<msg::GuildEvent> last(RecordingPort const& port, std::uint64_t session, GuildEventKind kind)
    {
        auto const all = events(port, session);
        for (auto it = all.rbegin(); it != all.rend(); ++it)
            if (it->kind == kind)
                return *it;
        return std::nullopt;
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(guilds, Veilleurs)

// Coming into the world: the motd to the member, signed on to the others; leaving: signed off.
BOOST_AUTO_TEST_CASE(members_are_told_who_comes_and_goes)
{
    come(cid, "Cid", relay_b, 4);
    serve();
    auto const motd = last(*b, 4, GuildEventKind::motd);
    BOOST_REQUIRE(motd.has_value());
    BOOST_TEST(motd->text == "Raid at nine");
    auto const on = last(*a, 1, GuildEventKind::signed_on);
    BOOST_REQUIRE(on.has_value());
    BOOST_TEST(on->target.name == "Cid");
    BOOST_TEST(!last(*b, 4, GuildEventKind::signed_on).has_value()); // not to itself
    BOOST_TEST(!last(*a, 5, GuildEventKind::signed_on).has_value()); // Eva is not a member
    leave(map_1, cid, 1);
    BOOST_TEST(last(*a, 2, GuildEventKind::signed_off).has_value());
}

// An invitation: checked (found, faction, no guild, the inviter's rank), kept, accepted as the inviter's join.
BOOST_AUTO_TEST_CASE(an_invitation_is_checked_kept_and_accepted)
{
    command(bob, GuildVerb::invite, "Eva"); // a member may not invite
    BOOST_TEST((last(*b, 3, GuildEventKind::result)->code == GuildCode::no_rights));
    command(ana, GuildVerb::invite, "Nobody");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::player_not_found));
    command(ana, GuildVerb::invite, "zed");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::not_allied));
    command(ana, GuildVerb::invite, "BOB");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::already_in_guild));
    command(ana, GuildVerb::invite, "eva");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::ok));
    auto const invited = last(*a, 5, GuildEventKind::invited);
    BOOST_REQUIRE(invited.has_value());
    BOOST_TEST(invited->name == "Les Veilleurs");
    BOOST_TEST(invited->actor.name == "Ana");
    command(lea, GuildVerb::invite, "Eva");
    BOOST_TEST((last(*a, 1, GuildEventKind::result)->code == GuildCode::already_invited));
    BOOST_TEST(asked.empty());

    command(eva, GuildVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    auto const& join = asked[0].edit;
    BOOST_TEST((join.op == msg::GuildOp::join));
    BOOST_TEST(join.actor == ana);
    BOOST_TEST(join.target == eva);
    BOOST_TEST(join.version == 7u);
    // the store's change comes back: everyone present is told, Eva too; then her accept's result.
    msg::GuildChanged joined;
    joined.change = msg::GuildChange::joined;
    joined.character = eva;
    joined.rank = 4;
    joined.actor = ana;
    joined.member = member(eva, 4, "Eva");
    change(joined);
    asked[0].done(msg::GuildEditResult{msg::GuildResult::ok, 8});
    BOOST_TEST(last(*a, 5, GuildEventKind::joined)->target.name == "Eva");
    // To her alone, before that: the message of the day.
    auto const hers = events(*a, 5);
    auto const motd = std::ranges::find(hers, GuildEventKind::motd, &msg::GuildEvent::kind);
    BOOST_REQUIRE((motd != hers.end()));
    BOOST_TEST(motd->text == "Raid at nine");
    BOOST_TEST((motd < std::ranges::find(hers, GuildEventKind::joined, &msg::GuildEvent::kind)));
    BOOST_TEST(!last(*a, 2, GuildEventKind::motd).has_value());
    BOOST_TEST(last(*b, 3, GuildEventKind::joined).has_value());
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::ok));
    command(eva, GuildVerb::accept); // used
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::no_invitation));
}

// A guild that has no message of the day shows none: not an empty line.
BOOST_AUTO_TEST_CASE(who_joins_a_guild_without_a_message_reads_none)
{
    msg::GuildChanged none;
    none.change = msg::GuildChange::motd;
    change(none);
    a->sent.clear();
    msg::GuildChanged joined;
    joined.change = msg::GuildChange::joined;
    joined.character = eva;
    joined.rank = 4;
    joined.member = member(eva, 4, "Eva");
    change(joined);
    BOOST_TEST(last(*a, 5, GuildEventKind::joined).has_value());
    BOOST_TEST(!last(*a, 5, GuildEventKind::motd).has_value());
}

// Writes are checked on the mirror first (rights, ranks), then asked of the store at the mirror's version.
BOOST_AUTO_TEST_CASE(writes_are_checked_then_asked_at_the_version_held)
{
    command(bob, GuildVerb::promote, "Cid");
    BOOST_TEST((last(*b, 3, GuildEventKind::result)->code == GuildCode::no_rights));
    command(ana, GuildVerb::promote, "Lea");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::rank_too_high));
    command(ana, GuildVerb::demote, "Cid");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::rank_too_low));
    command(ana, GuildVerb::remove, "Nobody");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::not_in_your_guild));
    command(lea, GuildVerb::leave);
    BOOST_TEST((last(*a, 1, GuildEventKind::result)->code == GuildCode::leader_leave));
    BOOST_TEST(asked.empty());

    command(ana, GuildVerb::promote, "cid"); // Cid is offline: by its record
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST((asked[0].edit.op == msg::GuildOp::promote));
    BOOST_TEST(asked[0].edit.target == cid);
    BOOST_TEST(asked[0].edit.version == 7u);
    command(ana, GuildVerb::motd, {}, "New motd");
    BOOST_REQUIRE(asked.size() == 2u);
    asked[1].done(std::nullopt); // the link failed
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::unavailable));
}

// The changes the store sends become the members' events: promoted with the rank's name, a new master told once,
// removed (the removed member told too), the motd, the ranks; a disband.
BOOST_AUTO_TEST_CASE(changes_become_the_members_events)
{
    msg::GuildChanged promoted;
    promoted.change = msg::GuildChange::member_rank;
    promoted.character = bob;
    promoted.rank = 2;
    promoted.actor = ana;
    change(promoted);
    auto const event = last(*b, 3, GuildEventKind::promoted);
    BOOST_REQUIRE(event.has_value());
    BOOST_TEST(event->actor.name == "Ana");
    BOOST_TEST(event->target.name == "Bob");
    BOOST_TEST(event->name == "Veteran");

    // A new master: leader, then its rank and the former master's: one event.
    msg::GuildChanged leader;
    leader.change = msg::GuildChange::leader;
    leader.character = ana;
    leader.actor = lea;
    change(leader);
    msg::GuildChanged up = promoted;
    up.character = ana;
    up.rank = 0;
    up.actor = lea;
    change(up);
    msg::GuildChanged down = promoted;
    down.character = lea;
    down.rank = 1;
    down.actor = lea;
    change(down);
    auto const all = events(*a, 1);
    BOOST_TEST(std::ranges::count_if(all, [](auto const& e) { return e.kind == GuildEventKind::leader_changed; }) == 1);
    BOOST_TEST(std::ranges::count_if(all, [](auto const& e) {
                   return e.kind == GuildEventKind::promoted || e.kind == GuildEventKind::demoted;
               }) == 1); // Bob's only
    BOOST_TEST(last(*a, 1, GuildEventKind::leader_changed)->target.name == "Ana");

    msg::GuildChanged removed;
    removed.change = msg::GuildChange::left;
    removed.character = bob;
    removed.actor = ana;
    change(removed);
    BOOST_TEST(last(*b, 3, GuildEventKind::removed)->target.name == "Bob");
    BOOST_TEST(last(*a, 1, GuildEventKind::removed)->actor.name == "Ana");

    msg::GuildChanged motd;
    motd.change = msg::GuildChange::motd;
    motd.text = "Changed";
    motd.actor = ana;
    change(motd);
    BOOST_TEST(last(*a, 2, GuildEventKind::motd)->text == "Changed");

    msg::GuildChanged disband;
    disband.change = msg::GuildChange::disbanded;
    disband.actor = ana;
    change(disband);
    BOOST_TEST(last(*a, 1, GuildEventKind::disbanded).has_value());
    BOOST_TEST(realm->mirrors.guild(11) == nullptr);
    BOOST_TEST(above_heads.at(lea).first == 0u);
}

// The roster from the mirror: online members as presence has them, the others as the store saw them; officers' notes
// only to a rank that may see them.
BOOST_AUTO_TEST_CASE(the_roster_hides_officer_notes_from_who_may_not_see_them)
{
    command(bob, GuildVerb::roster);
    auto const seen = last(*b, 3, GuildEventKind::roster);
    BOOST_REQUIRE(seen.has_value());
    BOOST_TEST(seen->roster.size() == 4u);
    BOOST_TEST(seen->ranks.size() == 5u);
    auto const own = std::ranges::find(seen->roster, bob, &msg::GuildRosterEntry::character);
    BOOST_REQUIRE(own != seen->roster.end());
    BOOST_TEST(own->officer_note.empty());
    BOOST_TEST(own->online);
    BOOST_TEST(own->level == 70u); // presence's, not the record's
    auto const offline = std::ranges::find(seen->roster, cid, &msg::GuildRosterEntry::character);
    BOOST_TEST(!offline->online);
    BOOST_TEST(offline->offline_s == 3600u);
    BOOST_TEST(offline->public_note == "note of Cid");

    command(ana, GuildVerb::roster);
    auto const officer = last(*a, 2, GuildEventKind::roster);
    BOOST_REQUIRE(officer.has_value());
    auto const bob_seen = std::ranges::find(officer->roster, bob, &msg::GuildRosterEntry::character);
    BOOST_TEST(bob_seen->officer_note == "slacker");
}

// A command from a session not yet present waits for it; past the wait, unavailable.
BOOST_AUTO_TEST_CASE(a_command_waits_for_its_session)
{
    msg::GuildCommand c;
    c.session = 7;
    c.account = 100 + 5007;
    c.character = 5007;
    c.verb = GuildVerb::roster;
    realm->chat.on_guild(relay_b, c, now);
    BOOST_TEST(realm->chat.waiting() == 1u);
    now += 3s;
    realm->tick(now);
    BOOST_TEST(realm->chat.waiting() == 0u);
    BOOST_TEST((last(*b, 7, GuildEventKind::result)->code == GuildCode::unavailable));
}

// It asked and never came in: the answer is for that character, not for whoever has its session by then.
BOOST_AUTO_TEST_CASE(an_answer_to_who_never_came_names_it)
{
    auto const from = [](auto command) {
        command.session = 7;
        command.account = 100 + 5007;
        command.character = 5007;
        return command;
    };
    msg::GuildCommand of_guild;
    of_guild.verb = GuildVerb::invite;
    msg::GroupCommand of_group;
    of_group.verb = msg::GroupVerb::invite;
    msg::DungeonCommand dungeon;
    dungeon.verb = msg::DungeonVerb::join;
    realm->chat.on_guild(relay_b, from(of_guild), now);
    realm->chat.on_group(relay_b, from(of_group), now);
    realm->chat.on_dungeon(relay_b, from(dungeon), now);
    realm->chat.on_chat(relay_b, from(msg::ChatSend{}), now);
    BOOST_TEST(realm->chat.waiting() == 4u);
    now += 3s;
    realm->tick(now);
    distributor.pump();
    std::vector<msg::Recipient> const it{{.session = 7, .character = 5007}};
    std::size_t kinds = 0;
    auto const check = [&](auto const& events) {
        kinds += events.empty() ? 0 : 1;
        for (auto const& event : events)
            BOOST_TEST((event.to == it));
    };
    check(b->all<msg::GuildEvent>());
    check(b->all<msg::GroupEvent>());
    check(b->all<msg::DungeonEvent>());
    check(b->all<msg::SystemEvent>());
    BOOST_TEST(kinds == 4u);
}

// One rank below its own is the highest it can give.
BOOST_AUTO_TEST_CASE(nobody_is_made_ones_equal)
{
    msg::GuildChanged up;
    up.change = msg::GuildChange::member_rank;
    up.character = bob;
    up.rank = 2;
    up.actor = lea;
    change(up);
    command(ana, GuildVerb::promote, "Bob");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::rank_too_high));
    command(lea, GuildVerb::promote, "Bob");
    BOOST_TEST(asked.size() == 1u);
}

BOOST_AUTO_TEST_CASE(who_ignores_an_officer_is_not_invited)
{
    auto& contacts = realm->people.contacts();
    contacts.connected();
    while (auto const load = contacts.next_load(now))
    {
        msg::ContactsLoaded out;
        for (auto const guid : load->characters)
        {
            msg::ContactList list{.character = guid, .found = true, .contacts = {}};
            if (guid == eva)
                list.contacts.push_back({.guid = ana, .name = {}, .faction = {}, .flags = msg::contact_flag::ignored, .note = {}});
            out.lists.push_back(std::move(list));
        }
        std::vector<Guid> ready;
        contacts.loaded(*load, out, ready);
    }
    command(ana, GuildVerb::invite, "Eva");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::ignoring_you));
    BOOST_TEST(!last(*a, 5, GuildEventKind::invited).has_value());
}

// The service comes back, and the maps say who plays: nobody has just come, and nothing is told again.
BOOST_AUTO_TEST_CASE(who_was_there_already_is_not_announced)
{
    enter(map_1, player(cid, 100 + cid, "Cid", {relay_b, 4}), false);
    serve();
    BOOST_TEST(!last(*a, 1, GuildEventKind::signed_on).has_value());
    BOOST_TEST(!last(*b, 4, GuildEventKind::motd).has_value());
    BOOST_TEST(above_heads.at(cid).first == 11u);
}

// There is no bank: nothing about one is asked of the store.
BOOST_AUTO_TEST_CASE(there_is_no_bank)
{
    command(ana, GuildVerb::rank_bank);
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::no_rights));
    command(lea, GuildVerb::rank_bank);
    BOOST_TEST((last(*a, 1, GuildEventKind::result)->code == GuildCode::invalid));
    BOOST_TEST(asked.empty());
}

// The guild and the rank above each head: at the entry, at each change, and all of them when the map comes back.
BOOST_AUTO_TEST_CASE(the_map_knows_the_guild_of_each)
{
    using Its = std::pair<std::uint32_t, std::uint8_t>;
    BOOST_TEST((above_heads.at(lea) == Its{11, 0}));
    BOOST_TEST((above_heads.at(bob) == Its{11, 3}));
    BOOST_TEST((above_heads.at(eva) == Its{0, 0}));
    msg::GuildChanged promoted;
    promoted.change = msg::GuildChange::member_rank;
    promoted.character = bob;
    promoted.rank = 2;
    promoted.actor = ana;
    change(promoted);
    BOOST_TEST((above_heads.at(bob) == Its{11, 2}));
    msg::GuildChanged gone;
    gone.change = msg::GuildChange::left;
    gone.character = bob;
    change(gone);
    BOOST_TEST((above_heads.at(bob) == Its{0, 0}));
    above_heads.clear();
    realm->guilds.tell_map(std::array{lea, eva});
    BOOST_TEST(above_heads.size() == 2u);

    // Some changes were missed: Ana is out, Eva is in.
    std::erase_if(guild.members, [](msg::GuildMember const& one) { return one.character == ana; });
    guild.members.push_back(member(eva, 4, "Eva"));
    guild.version += 5;
    realm->mirrors.disconnected();
    realm->mirrors.connected(realm->presence.guids());
    serve();
    BOOST_TEST((above_heads.at(ana) == Its{0, 0}));
    BOOST_TEST((above_heads.at(eva) == Its{11, 4}));
}

// Its client waits for an answer: "no such guild" is said only when nothing may still come.
BOOST_AUTO_TEST_CASE(what_a_guild_is)
{
    auto const ask = [&](std::uint32_t id) {
        msg::GuildCommand c;
        c.session = 5;
        c.account = 100 + eva;
        c.character = eva;
        c.verb = GuildVerb::query;
        c.guild = id;
        a->sent.clear();
        realm->chat.on_guild(relay_a, c, now);
        return last(*a, 5, GuildEventKind::query);
    };
    BOOST_TEST(ask(11)->name == "Les Veilleurs"); // of another
    BOOST_TEST(ask(11)->ranks.size() == 5u);
    BOOST_TEST(ask(12)->name.empty());
    come(cid, "Cid", relay_b, 4); // who may be of guild 12
    BOOST_TEST(!ask(12).has_value());
    serve();
    BOOST_TEST(ask(12)->name.empty());
}

BOOST_AUTO_TEST_CASE(its_log_and_the_rights_of_a_rank)
{
    log = {.found = true, .entries = {{.kind = msg::GuildLogKind::invited, .actor = ana, .target = 999, .rank = 0, .at = 5}}};
    command(bob, GuildVerb::event_log);
    auto const told = last(*b, 3, GuildEventKind::event_log);
    BOOST_REQUIRE(told.has_value());
    BOOST_TEST(told->log.size() == 1u);
    BOOST_REQUIRE(told->names.size() == 1u); // 999 is nobody here
    BOOST_TEST(told->names[0].name == "Ana");
    command(bob, GuildVerb::permissions);
    auto const own = last(*b, 3, GuildEventKind::permissions);
    BOOST_REQUIRE(own.has_value());
    BOOST_TEST(own->rank == 3);
    BOOST_TEST(own->ranks.at(0).rights == right::member);
}

// Another change came first: it is asked again of the guild as it is now, and its player reads nothing of it.
BOOST_AUTO_TEST_CASE(a_change_that_comes_second_is_asked_again)
{
    command(ana, GuildVerb::promote, "Cid");
    BOOST_REQUIRE(asked.size() == 1u);
    answer(0, msg::GuildResult::version_conflict, 9);
    BOOST_REQUIRE(asked.size() == 2u);
    BOOST_TEST(asked[1].edit.version == 9u);
    BOOST_TEST(asked[1].edit.key != asked[0].edit.key); // the store answers a key once
    BOOST_TEST((asked[1].edit.op == msg::GuildOp::promote));
    BOOST_TEST(asked[1].edit.target == cid);
    BOOST_TEST(!last(*a, 2, GuildEventKind::result).has_value());
    answer(1, msg::GuildResult::rank_too_high, 9); // what the store says then is the answer
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::rank_too_high));
    BOOST_TEST(asked.size() == 2u);

    // Not for ever.
    command(ana, GuildVerb::motd, {}, "New motd");
    std::size_t at = 2;
    for (; at < asked.size() && at < 100; ++at)
        answer(at, msg::GuildResult::version_conflict, 10 + at);
    BOOST_TEST(at > 4u); // four clicks in a row are four changes
    BOOST_TEST(at < 100u);
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::busy));
}

// Its client closed the window when it accepted: it cannot accept twice.
BOOST_AUTO_TEST_CASE(who_accepts_while_the_guild_changes_comes_in)
{
    command(ana, GuildVerb::invite, "Eva");
    command(eva, GuildVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    answer(0, msg::GuildResult::version_conflict, 8);
    BOOST_REQUIRE(asked.size() == 2u);
    BOOST_TEST(asked[1].edit.version == 8u);
    BOOST_TEST(asked[1].edit.actor == ana);
    BOOST_TEST(asked[1].edit.target == eva);
    answer(1, msg::GuildResult::ok, 9);
    auto const told = events(*a, 5);
    BOOST_TEST(std::ranges::count(told, GuildEventKind::result, &msg::GuildEvent::kind) == 1);
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::ok));
}

// It could not come in: its invitation is over, and it may be invited again at once.
BOOST_AUTO_TEST_CASE(an_invitation_that_failed_is_over)
{
    command(ana, GuildVerb::invite, "Eva");
    command(eva, GuildVerb::accept);
    asked.at(0).done(std::nullopt); // the link failed
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::unavailable));
    command(lea, GuildVerb::invite, "Eva");
    BOOST_TEST((last(*a, 1, GuildEventKind::result)->code == GuildCode::ok));
    command(eva, GuildVerb::accept);
    for (std::size_t at = 1; at < asked.size() && at < 100; ++at)
        answer(at, msg::GuildResult::version_conflict, 10 + at);
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::no_invitation));
    command(ana, GuildVerb::invite, "Eva");
    BOOST_TEST((last(*a, 2, GuildEventKind::result)->code == GuildCode::ok));
}

// It is the guild that invites: who asked for it may be out of it since, or have no right to invite any more.
BOOST_AUTO_TEST_CASE(an_invitation_is_from_the_guild)
{
    auto const invited_by_ana = [&] {
        asked.clear();
        command(ana, GuildVerb::invite, "Eva");
    };
    msg::GuildChanged lower;
    lower.change = msg::GuildChange::member_rank;
    lower.character = ana;
    lower.rank = 3; // who may not invite
    lower.actor = lea;
    auto raised = lower;
    raised.rank = 1;

    invited_by_ana();
    change(lower);
    command(eva, GuildVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST(asked[0].edit.actor == lea); // the master, who always may
    answer(0, msg::GuildResult::invalid, 8);

    // Heard of only with the answer of the store.
    change(raised);
    invited_by_ana();
    command(eva, GuildVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST(asked[0].edit.actor == ana);
    change(lower);
    answer(0, msg::GuildResult::version_conflict, guild.version);
    BOOST_REQUIRE(asked.size() == 2u);
    BOOST_TEST(asked[1].edit.actor == lea);
    answer(1, msg::GuildResult::invalid, guild.version);

    change(raised);
    invited_by_ana();
    msg::GuildChanged gone;
    gone.change = msg::GuildChange::left;
    gone.character = ana;
    change(gone);
    command(eva, GuildVerb::accept);
    BOOST_REQUIRE(asked.size() == 1u);
    BOOST_TEST(asked[0].edit.actor == lea);
    // The store knows better: its words are about who invites, not about who is invited.
    for (auto const result : {msg::GuildResult::no_rights, msg::GuildResult::not_in_guild, msg::GuildResult::not_found})
    {
        answer(asked.size() - 1, result, guild.version);
        BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::no_invitation));
        command(lea, GuildVerb::invite, "Eva");
        command(eva, GuildVerb::accept);
    }
}

// The guild is no more.
BOOST_AUTO_TEST_CASE(an_invitation_ends_with_its_guild)
{
    command(ana, GuildVerb::invite, "Eva");
    msg::GuildChanged disband;
    disband.change = msg::GuildChange::disbanded;
    change(disband);
    command(eva, GuildVerb::accept);
    BOOST_TEST(asked.empty());
    BOOST_TEST((last(*a, 5, GuildEventKind::result)->code == GuildCode::no_invitation));
}

BOOST_AUTO_TEST_SUITE_END()
