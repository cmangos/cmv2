// SPDX-License-Identifier: MIT
// The groups of players, on SQLite or on the server of CM_TEST_ENGINE.
#include "Copies.h"
#include "Game.h"

#include "vault/db/Groups.h"
#include "vault/db/Leases.h"
#include "vault/db/Mirrors.h"
#include "vault/db/Saves.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;
namespace bits = cm::link::msg::group_member;
using msg::GroupChange;
using msg::GroupOp;
using msg::GroupResult;

namespace
{

struct Groups : Game
{
    std::uint32_t one(std::string name, std::int64_t realm = 3) { return static_cast<std::uint32_t>(make(std::move(name), realm, ++m_account).id); }

    msg::GroupEditResult edit(msg::GroupEdit const& asked) { return edit_group(*db, news, asked).value(); }
    msg::GroupEdit command(std::uint32_t group, GroupOp op, std::uint32_t actor, std::uint32_t target = 0)
    {
        return {.key = ++m_key, .realm = 3, .group = group, .version = version(group), .op = op, .actor = actor, .target = target};
    }
    msg::GroupEditResult run(std::uint32_t group, GroupOp op, std::uint32_t actor, std::uint32_t target = 0)
    {
        return edit(command(group, op, actor, target));
    }
    std::uint32_t group_of(std::uint32_t leader, std::uint32_t first)
    {
        auto const made = run(0, GroupOp::create, leader, first);
        BOOST_REQUIRE((made.result == GroupResult::ok));
        BOOST_REQUIRE(made.group != 0U);
        return made.group;
    }
    std::optional<msg::GroupMirror> as_it_is(std::uint32_t group)
    {
        auto const found = groups_of(*db, 3, std::array{group}).value();
        return found.empty() ? std::nullopt : std::optional{found.begin()->second};
    }
    std::uint64_t version(std::uint32_t group)
    {
        auto const found = group != 0 ? as_it_is(group) : std::nullopt;
        return found ? found->version : 0;
    }
    std::uint32_t whose(std::uint32_t character)
    {
        return mirrors_of(*db, {.realm = 3, .characters = {character}, .groups = {}, .guilds = {}}).value().profiles.at(0).group;
    }
    std::uint8_t flags(std::uint32_t group, std::uint32_t character)
    {
        auto const now_ = as_it_is(group).value();
        return std::ranges::find(now_.members, character, &msg::GroupMember::character)->flags;
    }

    // As a map does: it has the character, then writes it for the last time.
    static constexpr ProcessId process = 2001;
    Epoch plays(std::uint32_t character) { return take(*db, 3, character, process, now).value().value(); }
    Verdict goes(std::uint32_t character, Epoch epoch, link::Expansion version, bool quit, Seq seq = 1)
    {
        msg::WriteEntry last{character, epoch, seq, {}};
        last.difference.logout = last.difference.release = true;
        last.difference.quit = quit;
        news = {};
        return db->transaction([&] { return save(*db, news, {.process = process, .realm = 3, .expansion = version}, {&last, 1}, {}, now); })->front().verdict;
    }

private:
    std::uint64_t m_key = 0;
    std::int64_t m_account = 100;
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(groups, Groups)

// A party made by an invitation, joined up to five, made a raid, filled by subgroups.
BOOST_AUTO_TEST_CASE(a_group_is_made_joined_raided_and_kept)
{
    std::vector<std::uint32_t> players;
    for (int i = 0; i < 12; ++i)
        players.push_back(one(std::format("Raider{}", static_cast<char>('a' + 11 - i)))); // neither by name
    std::ranges::rotate(players, players.begin() + 4);                                     // nor by number
    auto const lead = players[0];
    auto const group = group_of(lead, players[1]);
    BOOST_TEST(version(group) == 2U);
    BOOST_TEST(whose(players[1]) == group);
    BOOST_TEST((run(group, GroupOp::join, lead, players[1]).result == GroupResult::already_in_group));
    BOOST_TEST((run(group, GroupOp::join, lead, 0x7000).result == GroupResult::target_not_found));
    BOOST_TEST((run(group, GroupOp::join, lead, one("Abroad", 2)).result == GroupResult::target_not_found));
    BOOST_TEST((run(group, GroupOp::join, players[1], players[2]).result == GroupResult::not_leader));
    BOOST_TEST((run(group, GroupOp::join, players[3], players[2]).result == GroupResult::not_in_group));
    for (std::size_t i = 2; i < 5; ++i)
        BOOST_TEST((run(group, GroupOp::join, lead, players[i]).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::join, lead, players[5]).result == GroupResult::full));
    BOOST_TEST((run(group, GroupOp::subgroup, lead, players[1]).result == GroupResult::not_raid));
    BOOST_TEST((run(group, GroupOp::raid, players[1]).result == GroupResult::not_leader));
    BOOST_TEST((run(group, GroupOp::raid, lead).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::raid, lead).result == GroupResult::not_raid));
    for (std::size_t i = 5; i < players.size(); ++i)
        BOOST_TEST((run(group, GroupOp::join, lead, players[i]).result == GroupResult::ok));

    open(); // as after a restart
    auto const kept = as_it_is(group).value();
    BOOST_TEST(kept.raid);
    BOOST_TEST(kept.leader == lead);
    BOOST_TEST(kept.version == 13U);
    BOOST_REQUIRE(kept.members.size() == 12U);
    for (std::size_t i = 0; i < players.size(); ++i) // in the order they joined
    {
        BOOST_TEST(kept.members[i].character == players[i]);
        BOOST_TEST(kept.members[i].subgroup == i / 5);
        BOOST_TEST(kept.members[i].name == find_character(*db, 3, std::int64_t{players[i]})->name);
    }
    BOOST_REQUIRE(news.groups.size() == 2U + 3 + 1 + 7);
    BOOST_TEST(news.groups[0].character == lead); // the leader joins first
    BOOST_TEST((follow(msg::GroupMirror{.group = group, .version = 0, .leader = lead, .members = {}}, news.groups) == kept));

    // The one who asks holds it, or another version, or one that is no more.
    auto const loaded = mirrors_of(*db, {.realm = 3, .characters = {players[3], 0x7000, players[11]}, .groups = {{group, 0}, {group + 1000, 1}}, .guilds = {}}).value();
    BOOST_REQUIRE(loaded.profiles.size() == 3U);
    BOOST_TEST((loaded.profiles[0] == msg::SocialProfile{players[3], true, group, 13, 0, 0}));
    BOOST_TEST((loaded.profiles[1] == msg::SocialProfile{0x7000, false, 0, 0, 0, 0}));
    BOOST_REQUIRE(loaded.groups.size() == 1U);
    BOOST_TEST((loaded.groups[0] == kept));
    BOOST_TEST((loaded.gone_groups == std::vector<std::uint32_t>{group + 1000}));
    auto const same = mirrors_of(*db, {.realm = 3, .characters = {}, .groups = {{group, 13}}, .guilds = {}}).value();
    BOOST_TEST(same.groups.empty());
    BOOST_TEST(same.gone_groups.empty());
    BOOST_TEST(mirrors_of(*db, {.realm = 2, .characters = {}, .groups = {{group, 13}}, .guilds = {}})->gone_groups.size() == 1U);
}

BOOST_AUTO_TEST_CASE(a_raid_is_full_at_forty)
{
    std::vector<std::uint32_t> players;
    for (int i = 0; i < 41; ++i)
        players.push_back(one(std::format("R{}{}", static_cast<char>('a' + i / 26), static_cast<char>('a' + i % 26))));
    auto const group = group_of(players[0], players[1]);
    BOOST_REQUIRE((run(group, GroupOp::raid, players[0]).result == GroupResult::ok));
    for (std::size_t i = 2; i < 40; ++i)
        BOOST_REQUIRE((run(group, GroupOp::join, players[0], players[i]).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::join, players[0], players[40]).result == GroupResult::full));
    auto const full = as_it_is(group).value();
    for (std::uint8_t subgroup = 0; subgroup < msg::subgroup_count; ++subgroup)
        BOOST_TEST(std::ranges::count(full.members, subgroup, &msg::GroupMember::subgroup) == 5);
    // One leaves the second subgroup: the next one takes its place.
    BOOST_REQUIRE((run(group, GroupOp::leave, players[7]).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::join, players[0], players[40]).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->members.back().subgroup == 1U);
}

// Checked on the same version: one wins, the other changes nothing. The same one again, its answer forgotten: neither.
BOOST_AUTO_TEST_CASE(two_changes_of_one_version)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const group = group_of(ana, bob);
    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));
    auto const first = command(group, GroupOp::set_leader, ana, bob);
    auto const second = command(group, GroupOp::set_leader, ana, cid);
    auto const won = edit(first);
    BOOST_TEST((won.result == GroupResult::ok));
    news = {};
    BOOST_TEST((edit(second) == msg::GroupEditResult{GroupResult::version_conflict, group, won.version}));
    BOOST_TEST((edit(first).result == GroupResult::version_conflict));
    BOOST_TEST(as_it_is(group)->leader == bob);
    BOOST_TEST((run(group, GroupOp::set_leader, ana, cid).result == GroupResult::not_leader)); // no more
    BOOST_TEST((run(group, GroupOp::set_leader, bob, bob).result == GroupResult::invalid));
    // Without a version only what cannot be done twice.
    for (auto const op : {GroupOp::remove, GroupOp::set_leader, GroupOp::loot, GroupOp::raid, GroupOp::disband})
    {
        auto blind = command(group, op, bob, cid);
        blind.version = 0;
        BOOST_TEST((edit(blind).result == GroupResult::invalid));
    }
    auto again = command(group, GroupOp::join, bob, cid);
    again.version = 0;
    BOOST_TEST((edit(again).result == GroupResult::already_in_group));
    BOOST_TEST((run(0, GroupOp::create, one("Dan"), cid).result == GroupResult::already_in_group));
    BOOST_TEST(news.groups.empty());
    BOOST_TEST((run(group + 7, GroupOp::raid, bob).result == GroupResult::invalid)); // there is none: no version
    auto elsewhere = command(group, GroupOp::raid, bob);
    elsewhere.realm = 2;
    BOOST_TEST((edit(elsewhere).result == GroupResult::not_found));
}

BOOST_AUTO_TEST_CASE(an_invitation_of_one_who_has_a_group_by_now)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const group = group_of(ana, bob);
    BOOST_TEST((run(0, GroupOp::create, ana, cid) == msg::GroupEditResult{GroupResult::ok, group, 3})); // the same one
    auto const dan = one("Dan");
    BOOST_TEST((run(0, GroupOp::create, bob, dan).result == GroupResult::not_leader));
    BOOST_TEST((run(0, GroupOp::create, dan, dan).result == GroupResult::invalid));
    BOOST_TEST((run(0, GroupOp::create, dan, 0x7000).result == GroupResult::target_not_found));
    BOOST_TEST((run(0, GroupOp::create, 0x7000, dan).result == GroupResult::invalid));
    BOOST_TEST(count("party") == 1);
}

BOOST_AUTO_TEST_CASE(loot_assistants_roles_and_subgroups)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const group = group_of(ana, bob);
    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));

    auto loot = command(group, GroupOp::loot, ana);
    loot.loot_method = msg::LootMethod::master;
    loot.loot_threshold = 4;
    loot.looter = dan;
    BOOST_TEST((edit(loot).result == GroupResult::target_not_in_group));
    loot.looter = 0; // the leader then
    BOOST_TEST((edit(loot).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->looter == ana);
    loot = command(group, GroupOp::loot, ana);
    loot.loot_method = msg::LootMethod::master;
    loot.loot_threshold = 4;
    loot.looter = cid;
    BOOST_TEST((edit(loot).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::loot, bob).result == GroupResult::not_leader));
    for (std::uint8_t const threshold : {std::uint8_t{1}, std::uint8_t{7}})
    {
        loot = command(group, GroupOp::loot, ana);
        loot.loot_threshold = threshold;
        BOOST_TEST((edit(loot).result == GroupResult::invalid));
    }

    BOOST_TEST((run(group, GroupOp::assistant, ana, bob).result == GroupResult::not_raid));
    BOOST_TEST((run(group, GroupOp::role, ana, bob).result == GroupResult::not_raid));
    BOOST_REQUIRE((run(group, GroupOp::raid, ana).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::assistant, ana, bob).result == GroupResult::ok));
    auto const before = version(group);
    BOOST_TEST((run(group, GroupOp::assistant, ana, bob) == msg::GroupEditResult{GroupResult::ok, group, before})); // so already
    BOOST_TEST((run(group, GroupOp::assistant, ana, dan).result == GroupResult::target_not_in_group));
    // An assistant moves the members, gives the roles, takes in; it makes no assistant.
    auto move = command(group, GroupOp::subgroup, bob, cid);
    move.subgroup = 3;
    BOOST_TEST((edit(move).result == GroupResult::ok));
    BOOST_TEST((run(group, GroupOp::assistant, bob, cid).result == GroupResult::not_leader));
    BOOST_TEST((run(group, GroupOp::subgroup, cid, bob).result == GroupResult::not_leader));
    BOOST_TEST((run(group, GroupOp::remove, bob, ana).result == GroupResult::not_leader)); // not the leader
    auto const role = [&](std::uint32_t actor, std::uint32_t target, std::uint8_t which, bool on = true) {
        auto wanted = command(group, GroupOp::role, actor, target);
        wanted.flags = which;
        wanted.on = on;
        return edit(wanted).result;
    };
    BOOST_TEST((role(bob, cid, bits::main_tank) == GroupResult::ok));
    BOOST_TEST((role(bob, cid, bits::main_assist) == GroupResult::ok));
    BOOST_TEST((role(cid, cid, bits::main_tank) == GroupResult::not_leader));
    BOOST_TEST((role(ana, bob, bits::all) == GroupResult::invalid));
    BOOST_TEST((role(ana, bob, bits::assistant) == GroupResult::invalid));
    BOOST_TEST((role(ana, bob, bits::main_tank) == GroupResult::ok)); // Cid has it no more
    BOOST_TEST(flags(group, bob) == (bits::assistant | bits::main_tank));
    BOOST_TEST(flags(group, cid) == bits::main_assist);
    BOOST_TEST((role(ana, cid, bits::main_assist, false) == GroupResult::ok));
    BOOST_TEST(flags(group, cid) == 0U);

    auto swap = command(group, GroupOp::swap, bob, cid);
    BOOST_TEST((edit(swap).result == GroupResult::target_not_in_group));
    swap.other = cid;
    BOOST_TEST((edit(swap).result == GroupResult::invalid));
    swap.other = ana;
    BOOST_TEST((edit(swap).result == GroupResult::ok));
    auto difficulty = command(group, GroupOp::difficulty, ana);
    difficulty.dungeon_difficulty = 1;
    difficulty.raid_difficulty = 3;
    BOOST_TEST((edit(difficulty).result == GroupResult::ok));
    difficulty.actor = bob;
    difficulty.version = version(group);
    BOOST_TEST((edit(difficulty).result == GroupResult::not_leader));

    open();
    auto const after = as_it_is(group).value();
    BOOST_TEST((after.loot_method == msg::LootMethod::master));
    BOOST_TEST(after.looter == cid);
    BOOST_TEST(after.loot_threshold == 4U);
    BOOST_TEST(after.dungeon_difficulty == 1U);
    BOOST_TEST(after.raid_difficulty == 3U);
    std::vector<msg::GroupMember> const members{{ana, 3, 0, "Ana"}, {bob, 0, static_cast<std::uint8_t>(bits::assistant | bits::main_tank), "Bob"}, {cid, 0, 0, "Cid"}};
    BOOST_TEST((after.members == members));
    BOOST_TEST((follow(msg::GroupMirror{.group = group, .version = 0, .leader = ana, .members = {}}, news.groups) == after));
}

BOOST_AUTO_TEST_CASE(a_subgroup_has_five)
{
    std::vector<std::uint32_t> players;
    for (char c = 'a'; c < 'h'; ++c)
        players.push_back(one(std::string{"Six"} + c));
    auto const group = group_of(players[0], players[1]);
    BOOST_REQUIRE((run(group, GroupOp::raid, players[0]).result == GroupResult::ok));
    for (std::size_t i = 2; i < players.size(); ++i)
        BOOST_REQUIRE((run(group, GroupOp::join, players[0], players[i]).result == GroupResult::ok));
    auto move = command(group, GroupOp::subgroup, players[0], players[5]); // the first one is full
    BOOST_TEST((edit(move).result == GroupResult::subgroup_full));
    move.subgroup = 7;
    BOOST_TEST((edit(move).result == GroupResult::ok));
}

BOOST_AUTO_TEST_CASE(leaving_hands_the_lead_on_and_two_is_the_least)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const group = group_of(ana, bob);
    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::join, ana, dan).result == GroupResult::ok));
    auto loot = command(group, GroupOp::loot, ana);
    loot.loot_method = msg::LootMethod::master;
    BOOST_REQUIRE((edit(loot).result == GroupResult::ok));
    auto leave = command(group, GroupOp::leave, ana, cid); // Cid is proposed
    leave.version = 0;
    BOOST_TEST((edit(leave).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->leader == cid);
    BOOST_TEST(as_it_is(group)->looter == cid); // she gave the loot
    BOOST_TEST(whose(ana) == 0U);
    BOOST_TEST((edit(leave).result == GroupResult::not_in_group)); // asked again
    BOOST_TEST((run(group, GroupOp::remove, bob, cid).result == GroupResult::not_leader));
    BOOST_TEST((run(group, GroupOp::remove, cid, cid).result == GroupResult::invalid));
    BOOST_TEST((run(group, GroupOp::remove, cid, ana).result == GroupResult::target_not_in_group));
    BOOST_TEST((run(group, GroupOp::remove, cid, 0x7000).result == GroupResult::target_not_found));
    BOOST_TEST((run(group, GroupOp::remove, cid, dan).result == GroupResult::ok));
    BOOST_TEST((news.groups.back().change == GroupChange::left));
    BOOST_TEST(news.groups.back().actor == cid);
    // Two are left, and one goes.
    auto const last = version(group);
    BOOST_TEST((run(group, GroupOp::leave, bob) == msg::GroupEditResult{GroupResult::ok, 0, last + 1}));
    BOOST_TEST(!as_it_is(group).has_value());
    BOOST_TEST(whose(cid) == 0U);
    BOOST_TEST((news.groups.back().change == GroupChange::disbanded));
    BOOST_TEST(count("party") == 0);
    BOOST_TEST(count("party_member") == 0);
    BOOST_TEST(group_of(ana, bob) > group); // never the same number
}

// The lead without a proposal: an assistant of a raid first, then the first who joined.
BOOST_AUTO_TEST_CASE(who_leads_next)
{
    std::vector<std::uint32_t> p;
    for (char const* const name : {"Eva", "Dan", "Cid", "Bob", "Ana"})
        p.push_back(one(name));
    auto const group = group_of(p[4], p[3]);
    for (auto const i : {1U, 0U, 2U})
        BOOST_REQUIRE((run(group, GroupOp::join, p[4], p[i]).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::raid, p[4]).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::assistant, p[4], p[2]).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::leave, p[4], 0x7000).result == GroupResult::ok)); // nobody we know
    BOOST_TEST(as_it_is(group)->leader == p[2]);
    BOOST_REQUIRE((run(group, GroupOp::leave, p[2]).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->leader == p[3]);
    // The social service itself: a leader who is away for too long, then all of it.
    BOOST_REQUIRE((run(group, GroupOp::set_leader, 0, p[0]).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->leader == p[0]);
    BOOST_TEST((run(group, GroupOp::raid, 0).result == GroupResult::not_in_group));
    BOOST_TEST((run(group, GroupOp::disband, p[1]).result == GroupResult::not_leader));
    BOOST_REQUIRE((run(group, GroupOp::disband, 0).result == GroupResult::ok));
    BOOST_TEST(count("party_member") == 0);
}

BOOST_AUTO_TEST_CASE(a_character_deleted_or_given_another_name)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const group = group_of(ana, bob);
    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));
    news = {};
    BOOST_REQUIRE(rename_character(*db, news, 3, bob, "Rob", rules.naming).has_value());
    BOOST_REQUIRE(news.groups.size() == 1U);
    BOOST_TEST((news.groups[0].change == GroupChange::renamed));
    BOOST_TEST(news.groups[0].character == bob);
    BOOST_TEST(news.groups[0].name == "Rob");
    BOOST_TEST(news.groups[0].version == 4U);
    BOOST_TEST(as_it_is(group)->members[1].name == "Rob");
    BOOST_TEST(version(group) == 4U);
    // The leader is deleted: she leaves, the group goes on.
    news = {};
    BOOST_REQUIRE(delete_character(*db, news, 3, ana, now).has_value());
    BOOST_REQUIRE(news.groups.size() == 2U);
    BOOST_TEST((news.groups[0].change == GroupChange::left));
    BOOST_TEST(news.groups[0].actor == 0U);
    BOOST_TEST((news.groups[1].change == GroupChange::leader));
    BOOST_TEST(as_it_is(group)->leader == bob);
    // One of the last two: no group any more. And the one who is given back is in none.
    BOOST_REQUIRE(delete_character(*db, news, 3, cid, now).has_value());
    BOOST_TEST((news.groups.back().change == GroupChange::disbanded));
    BOOST_TEST(count("party") == 0);
    BOOST_REQUIRE(restore_character(*db, 3, ana, rules).has_value());
    BOOST_TEST(whose(ana) == 0U);
    news = {};
    BOOST_REQUIRE(rename_character(*db, news, 3, ana, "Anna", rules.naming).has_value());
    BOOST_REQUIRE(delete_character(*db, news, 3, ana, now).has_value());
    BOOST_TEST(news.groups.empty());
}

// Who quits the game leaves its party with its last write, until 2.4.3. One that is cut stays, and everyone in a raid, or in 3.3.5a.
BOOST_AUTO_TEST_CASE(who_quits_leaves_its_party)
{
    int n = 0;
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
        for (bool const raid : {false, true})
            for (bool const quits : {true, false})
                BOOST_TEST_CONTEXT(link::to_string(version) << (raid ? ", a raid" : ", a party") << (quits ? ", quits" : ", is cut"))
                {
                    auto const letter = static_cast<char>('a' + n++);
                    auto const ana = one(std::string{"Ana"} + letter);
                    auto const bob = one(std::string{"Bob"} + letter);
                    auto const cid = one(std::string{"Cid"} + letter);
                    auto const group = group_of(ana, bob);
                    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));
                    if (raid)
                        BOOST_REQUIRE((run(group, GroupOp::raid, ana).result == GroupResult::ok));
                    auto const epoch = plays(cid);
                    bool const out = quits && !raid && version != link::Expansion::wotlk;
                    BOOST_REQUIRE((goes(cid, epoch, version, quits) == Verdict::applied));
                    BOOST_TEST(whose(cid) == (out ? 0U : group));
                    BOOST_TEST(news.groups.size() == (out ? 1U : 0U));
                    if (!out)
                        continue;
                    BOOST_TEST((news.groups[0].change == GroupChange::left));
                    BOOST_TEST(news.groups[0].character == cid);
                    BOOST_TEST(news.groups[0].actor == 0U);
                    // Sent again by a map that heard nothing: it may have another group by then.
                    BOOST_REQUIRE((run(group, GroupOp::join, ana, cid).result == GroupResult::ok));
                    BOOST_REQUIRE((goes(cid, epoch, version, quits) == Verdict::applied));
                    BOOST_TEST(news.groups.empty());
                    BOOST_TEST(whose(cid) == group);
                }
}

// Of two: the other is alone, and the news say who went. A write that is refused changes nothing of its group.
BOOST_AUTO_TEST_CASE(who_quits_a_party_of_two_ends_it)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const group = group_of(ana, bob);
    auto const epoch = plays(bob);
    BOOST_TEST((goes(bob, epoch, link::Expansion::tbc, true, 3) == Verdict::gap));
    BOOST_TEST(news.groups.empty());
    BOOST_TEST(whose(bob) == group);
    BOOST_TEST((goes(bob, epoch - 1, link::Expansion::tbc, true) != Verdict::applied));
    BOOST_TEST(whose(bob) == group);
    auto const again = plays(bob);
    BOOST_REQUIRE((goes(bob, again, link::Expansion::tbc, true) == Verdict::applied));
    BOOST_REQUIRE(news.groups.size() == 1U);
    BOOST_TEST((news.groups[0].change == GroupChange::disbanded));
    BOOST_TEST(news.groups[0].character == bob);
    BOOST_TEST(news.groups[0].actor == 0U);
    BOOST_TEST(count("party_member") == 0);
    // Put out by the other.
    auto const second = group_of(ana, bob);
    BOOST_REQUIRE((run(second, GroupOp::remove, ana, bob).result == GroupResult::ok));
    BOOST_TEST(news.groups.back().character == bob);
    BOOST_TEST(news.groups.back().actor == ana);
    // By nobody: all of it.
    auto const third = group_of(ana, bob);
    BOOST_REQUIRE((run(third, GroupOp::disband, ana).result == GroupResult::ok));
    BOOST_TEST(news.groups.back().character == 0U);
    // Without a group, nothing.
    BOOST_REQUIRE((goes(bob, plays(bob), link::Expansion::tbc, true) == Verdict::applied));
    BOOST_TEST(news.groups.empty());
}

// A leader that quits, or is deleted: the lead goes to one who plays, an assistant of a raid first; to anyone when nobody does.
BOOST_AUTO_TEST_CASE(the_next_leader_plays)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const group = group_of(ana, bob);
    for (auto const other : {cid, dan})
        BOOST_REQUIRE((run(group, GroupOp::join, ana, other).result == GroupResult::ok));
    BOOST_REQUIRE((goes(bob, plays(bob), link::Expansion::classic, false) == Verdict::applied)); // he played, and was cut
    auto const epoch = plays(ana);
    (void)plays(cid);
    (void)plays(dan);
    BOOST_REQUIRE((goes(ana, epoch, link::Expansion::classic, true) == Verdict::applied));
    BOOST_TEST(as_it_is(group)->leader == cid); // Bob joined before, but is away
    BOOST_REQUIRE((run(group, GroupOp::join, cid, ana).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::raid, cid).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::assistant, cid, bob).result == GroupResult::ok));
    BOOST_REQUIRE((run(group, GroupOp::assistant, cid, ana).result == GroupResult::ok));
    (void)plays(ana);
    BOOST_REQUIRE((run(group, GroupOp::leave, cid).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->leader == ana); // before Dan, who assists nobody, and Bob, who is away
    BOOST_REQUIRE((run(group, GroupOp::leave, ana).result == GroupResult::ok));
    BOOST_TEST(as_it_is(group)->leader == dan);
}

// By the social service: invited by one who could then.
BOOST_AUTO_TEST_CASE(an_invitation_stands_without_who_made_it)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const group = group_of(ana, bob);
    auto join = command(group, GroupOp::join, 0, cid);
    join.version = 0;
    BOOST_TEST((edit(join).result == GroupResult::ok));
    BOOST_TEST(whose(cid) == group);
}

BOOST_AUTO_TEST_SUITE_END()
