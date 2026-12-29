// SPDX-License-Identifier: MIT
// The guilds, on SQLite or on the server of CM_TEST_ENGINE.
#include "Game.h"

#include "vault/db/Guilds.h"
#include "vault/db/Mirrors.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = cm::link::msg;
namespace right = cm::link::msg::guild_right;
using msg::GuildChange;
using msg::GuildLogKind;
using msg::GuildOp;
using msg::GuildResult;

namespace
{

struct Guilds : Game
{
    std::uint32_t one(std::string name, std::int64_t realm = 3) { return static_cast<std::uint32_t>(make(std::move(name), realm, ++m_account).id); }
    GuildMade refused(std::string_view name, std::uint32_t leader, std::int64_t realm = 3)
    {
        auto const made = create_guild(*db, news, realm, name, leader, now).value();
        BOOST_TEST(made.guild == 0U);
        return made.result;
    }
    std::uint32_t found(std::string_view name, std::uint32_t leader)
    {
        auto const made = create_guild(*db, news, 3, name, leader, now).value();
        BOOST_REQUIRE((made.result == GuildMade::made));
        return made.guild;
    }
    msg::GuildEditResult edit(msg::GuildEdit const& asked) { return edit_guild(*db, news, asked, ++m_time).value(); }
    msg::GuildEdit command(std::uint32_t guild, GuildOp op, std::uint32_t actor, std::uint32_t target = 0, std::string text = {})
    {
        return {.key = ++m_key, .realm = 3, .guild = guild, .version = version(guild), .op = op, .actor = actor, .target = target, .text = std::move(text)};
    }
    GuildResult run(std::uint32_t guild, GuildOp op, std::uint32_t actor, std::uint32_t target = 0, std::string text = {})
    {
        return edit(command(guild, op, actor, target, std::move(text))).result;
    }
    void join(std::uint32_t guild, std::uint32_t by, std::uint32_t who, int promotions = 0)
    {
        BOOST_REQUIRE((run(guild, GuildOp::join, by, who) == GuildResult::ok));
        for (int i = 0; i < promotions; ++i)
            BOOST_REQUIRE((run(guild, GuildOp::promote, by, who) == GuildResult::ok));
    }
    std::optional<msg::GuildMirror> as_it_is(std::uint32_t guild)
    {
        auto const all = guilds_of(*db, 3, std::array{guild}).value();
        return all.empty() ? std::nullopt : std::optional{all.begin()->second};
    }
    std::uint64_t version(std::uint32_t guild)
    {
        auto const it = as_it_is(guild);
        return it ? it->version : 1;
    }
    msg::SocialProfile profile(std::uint32_t character)
    {
        return mirrors_of(*db, {.realm = 3, .characters = {character}, .groups = {}, .guilds = {}}).value().profiles.at(0);
    }
    int rank(std::uint32_t guild, std::uint32_t character)
    {
        auto const it = as_it_is(guild).value();
        auto const member = std::ranges::find(it.members, character, &msg::GuildMember::character);
        return member != it.members.end() ? member->rank : -1;
    }
    std::vector<msg::GuildLogEntry> log(std::uint32_t guild) { return guild_log(*db, {.realm = 3, .guild = guild}).value().entries; }

private:
    std::uint64_t m_key = 0;
    std::int64_t m_account = 100;
    std::int64_t m_time = now;
};

// What somebody who holds a copy makes of what is told.
msg::GuildMirror follow(msg::GuildMirror held, std::vector<msg::GuildChanged> const& told)
{
    for (auto const& one : told)
    {
        BOOST_TEST(one.version == held.version + 1);
        held.version = one.version;
        auto const it = std::ranges::find(held.members, one.character, &msg::GuildMember::character);
        switch (one.change)
        {
        case GuildChange::joined: held.members.push_back(one.member); break;
        case GuildChange::left: held.members.erase(it); break;
        case GuildChange::member_rank: it->rank = one.rank; break;
        case GuildChange::rank_rights:
            if (one.rank == held.ranks.size())
                held.ranks.emplace_back();
            held.ranks[one.rank] = {.rank = one.rank, .rights = one.rights, .name = one.text};
            break;
        case GuildChange::rank_removed: held.ranks.pop_back(); break;
        case GuildChange::leader: held.leader = one.character; break;
        case GuildChange::disbanded: held.members.clear(); break;
        case GuildChange::motd: held.motd = one.text; break;
        case GuildChange::info: held.info = one.text; break;
        case GuildChange::public_note: it->public_note = one.text; break;
        case GuildChange::officer_note: it->officer_note = one.text; break;
        case GuildChange::rank_bank: BOOST_ERROR("there is no bank"); break;
        case GuildChange::renamed: it->name = one.text; break;
        }
    }
    return held;
}

bool same(msg::GuildMirror a, msg::GuildMirror b)
{
    std::ranges::sort(a.members, {}, &msg::GuildMember::character);
    std::ranges::sort(b.members, {}, &msg::GuildMember::character);
    return a == b;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(guilds, Guilds)

BOOST_AUTO_TEST_CASE(a_guild_is_created_joined_promoted_and_kept)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const guild = found("Les Gardiens", ana);
    BOOST_TEST(version(guild) == 1U);
    auto const fresh = as_it_is(guild).value();
    BOOST_REQUIRE(fresh.ranks.size() == 5U);
    BOOST_TEST(fresh.ranks[0].rights == right::all);
    BOOST_TEST(fresh.ranks[4].rights == right::member);
    BOOST_TEST(fresh.created_at == now);
    BOOST_REQUIRE(news.guilds.size() == 1U);
    BOOST_TEST((news.guilds[0].change == GuildChange::joined));
    BOOST_TEST(news.guilds[0].member.name == "Ana");
    BOOST_TEST(news.guilds[0].member.level == 12U);
    news = {};

    join(guild, ana, bob);
    join(guild, ana, cid);
    BOOST_TEST(rank(guild, bob) == 4);
    BOOST_TEST((run(guild, GuildOp::join, ana, bob) == GuildResult::already_in_guild));
    BOOST_TEST((run(guild, GuildOp::join, ana, 0x7000) == GuildResult::target_not_found));
    BOOST_TEST((run(guild, GuildOp::join, ana, one("Abroad", 2)) == GuildResult::target_not_found));
    // Bob is at the last rank: he takes nobody in, promotes nobody. The master takes him to the rank 1, below her own, and no further.
    BOOST_TEST((run(guild, GuildOp::join, bob, one("Dan")) == GuildResult::no_rights));
    BOOST_TEST((run(guild, GuildOp::promote, bob, cid) == GuildResult::no_rights));
    for (int i = 0; i < 3; ++i)
        BOOST_TEST((run(guild, GuildOp::promote, ana, bob) == GuildResult::ok));
    BOOST_TEST(rank(guild, bob) == 1);
    BOOST_TEST((run(guild, GuildOp::promote, ana, bob) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::motd, bob, 0, "Raid at nine") == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::info, bob, 0, "We raid") == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::public_note, bob, cid, "healer") == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::officer_note, bob, cid, "late") == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::leave, ana) == GuildResult::leader_leave));

    open();
    auto const kept = as_it_is(guild).value();
    BOOST_TEST(kept.version == 10U);
    BOOST_TEST(kept.name == "Les Gardiens");
    BOOST_TEST(kept.motd == "Raid at nine");
    BOOST_TEST(kept.info == "We raid");
    BOOST_TEST(kept.leader == ana);
    BOOST_TEST(kept.members.size() == 3U);
    BOOST_TEST(kept.members[2].public_note == "healer");
    BOOST_TEST(kept.members[2].officer_note == "late");
    BOOST_TEST(same(follow(fresh, news.guilds), kept));
    std::vector<GuildLogKind> kinds;
    for (auto const& entry : log(guild))
        kinds.push_back(entry.kind);
    using enum GuildLogKind;
    BOOST_TEST((kinds == std::vector{invited, joined, invited, joined, promoted, promoted, promoted}));
    BOOST_TEST((log(guild).back() == msg::GuildLogEntry{promoted, ana, bob, 1, log(guild).back().at}));
    BOOST_TEST(!guild_log(*db, {.realm = 2, .guild = guild})->found);

    auto const mirrors = mirrors_of(*db, {.realm = 3, .characters = {bob}, .groups = {}, .guilds = {{guild, 3}, {guild + 9, 1}}}).value();
    BOOST_TEST((mirrors.profiles.at(0) == msg::SocialProfile{bob, true, 0, 0, guild, 10}));
    BOOST_REQUIRE(mirrors.guilds.size() == 1U);
    BOOST_TEST((mirrors.guilds[0] == kept));
    BOOST_TEST((mirrors.gone_guilds == std::vector{guild + 9}));
    BOOST_TEST(mirrors_of(*db, {.realm = 3, .characters = {}, .groups = {}, .guilds = {{guild, 10}}})->guilds.empty());
}

BOOST_AUTO_TEST_CASE(why_a_guild_is_not_made)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const abroad = one("Abroad", 2);
    auto const guild = found("Les Gardiens", ana);
    news = {};
    BOOST_TEST((refused("les GARDIENS", bob) == GuildMade::name_taken));
    BOOST_TEST((refused("Other", ana) == GuildMade::leader_has_one));
    BOOST_TEST((refused("Other", 0x7000) == GuildMade::no_leader));
    BOOST_TEST((refused("Other", abroad) == GuildMade::no_leader));
    for (auto const* const name : {"", " Other", "Other ", "Ot\ther", "A name of twenty-five let."})
        BOOST_TEST((refused(name, bob) == GuildMade::name_invalid));
    BOOST_TEST(count("guild") == 1);
    BOOST_TEST(news.guilds.empty());
    BOOST_TEST((create_guild(*db, news, 2, "Les Gardiens", abroad, now)->result == GuildMade::made)); // another realm
    auto const accents = std::string{"\xC3\x89"} + std::string(23, 'e'); // 24 letters, 25 bytes
    BOOST_TEST((create_guild(*db, news, 3, accents, bob, now)->result == GuildMade::made));
    auto const list = guild_list(*db, 3, 10).value();
    BOOST_REQUIRE(list.size() == 2U);
    BOOST_TEST(list[0].name == "Les Gardiens");
    BOOST_TEST(list[0].leader == "Ana");
    BOOST_TEST(list[0].members == 1);
    BOOST_TEST(guild_list(*db, 3, 1)->size() == 1U);
    BOOST_TEST(guild_list(*db, 3, 9, "LES gardiens")->at(0).guild == guild);
    BOOST_TEST(guild_list(*db, 3, 9, "les")->empty());
}

// Two officers on the same version: one wins. Asked again, its answer forgotten: nothing is done twice.
BOOST_AUTO_TEST_CASE(two_officers_promoting_at_once_one_wins)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const guild = found("Concurrence", ana);
    join(guild, ana, bob, 3);
    join(guild, ana, cid, 3);
    join(guild, ana, dan);
    auto const before = version(guild);
    auto const first = command(guild, GuildOp::promote, bob, dan);
    auto const second = command(guild, GuildOp::promote, cid, dan);
    news = {};
    BOOST_TEST((edit(first) == msg::GuildEditResult{GuildResult::ok, before + 1}));
    BOOST_TEST((edit(second) == msg::GuildEditResult{GuildResult::version_conflict, before + 1}));
    BOOST_TEST((edit(first) == msg::GuildEditResult{GuildResult::version_conflict, before + 1}));
    BOOST_TEST(rank(guild, dan) == 3);
    BOOST_TEST(news.guilds.size() == 1U);
    BOOST_TEST(news.guilds[0].actor == bob);
    auto elsewhere = command(guild, GuildOp::motd, ana);
    elsewhere.realm = 2;
    BOOST_TEST((edit(elsewhere).result == GuildResult::not_found));
}

// Below oneself only: removed, demoted; and what each right opens.
BOOST_AUTO_TEST_CASE(what_a_rank_may_do)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const eva = one("Eva");
    auto const guild = found("Rangs", ana);
    join(guild, ana, bob, 3); // rank 1
    join(guild, ana, cid, 3); // rank 1
    join(guild, ana, dan, 1); // rank 3
    BOOST_TEST((run(guild, GuildOp::remove, bob, cid) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::remove, bob, ana) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::remove, bob, bob) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::demote, bob, cid) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::remove, bob, eva) == GuildResult::target_not_in_guild));
    BOOST_TEST((run(guild, GuildOp::remove, bob, 0x7000) == GuildResult::target_not_found));
    BOOST_TEST((run(guild, GuildOp::remove, eva, dan) == GuildResult::not_in_guild));
    BOOST_TEST((run(guild, GuildOp::promote, bob, dan) == GuildResult::ok)); // 2, just below Bob
    BOOST_TEST((run(guild, GuildOp::promote, bob, dan) == GuildResult::rank_too_high));
    BOOST_TEST((run(guild, GuildOp::demote, bob, dan) == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::demote, bob, dan) == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::demote, bob, dan) == GuildResult::rank_too_low));

    // Each right by itself, to the rank of Dan.
    struct Opens
    {
        std::uint32_t what;
        GuildOp op;
        std::uint32_t target;
    };
    auto const fay = one("Fay");
    join(guild, ana, fay);
    for (auto const& [what, op, target] : {Opens{right::invite, GuildOp::join, eva}, {right::set_motd, GuildOp::motd, 0}, {right::edit_info, GuildOp::info, 0},
             {right::edit_public_note, GuildOp::public_note, fay}, {right::edit_officer_note, GuildOp::officer_note, fay},
             {right::remove, GuildOp::remove, fay}, {right::promote, GuildOp::promote, fay}, {right::demote, GuildOp::demote, fay}})
    {
        auto rights = command(guild, GuildOp::rank_edit, ana, 0, "Initiate");
        rights.rank = 4;
        rights.rights = right::all & ~what;
        BOOST_REQUIRE((edit(rights).result == GuildResult::ok));
        BOOST_TEST((run(guild, op, dan, target) == GuildResult::no_rights));
        rights.version = version(guild);
        rights.rights = what;
        BOOST_REQUIRE((edit(rights).result == GuildResult::ok));
        BOOST_TEST((run(guild, op, dan, target) != GuildResult::no_rights));
    }
    BOOST_TEST(rank(guild, eva) == 4); // Dan took her in
    BOOST_TEST((run(guild, GuildOp::remove, bob, dan) == GuildResult::ok));
    BOOST_TEST((news.guilds.back().change == GuildChange::left));
    BOOST_TEST(news.guilds.back().actor == bob);
    BOOST_TEST(profile(dan).guild == 0U);
    BOOST_TEST((log(guild).back().kind == GuildLogKind::removed));

    // The master's alone.
    for (auto const op : {GuildOp::rank_add, GuildOp::rank_edit, GuildOp::rank_delete, GuildOp::set_leader, GuildOp::disband, GuildOp::rank_bank})
        BOOST_TEST((run(guild, op, bob, cid, "x") == GuildResult::no_rights));
    BOOST_TEST((run(guild, GuildOp::rank_bank, ana) == GuildResult::invalid));
    BOOST_TEST((run(guild, GuildOp::set_leader, ana, ana) == GuildResult::invalid));
    BOOST_TEST((run(guild, GuildOp::set_leader, ana, cid) == GuildResult::ok));
    BOOST_TEST(as_it_is(guild)->leader == cid);
    BOOST_TEST(rank(guild, cid) == 0);
    BOOST_TEST(rank(guild, ana) == 1);
    BOOST_TEST((run(guild, GuildOp::disband, ana) == GuildResult::no_rights));
    BOOST_TEST((run(guild, GuildOp::disband, cid) == GuildResult::ok));
    BOOST_TEST(count("guild_member") == 0);
}

BOOST_AUTO_TEST_CASE(texts_as_long_as_the_clients_take)
{
    auto const ana = one("Ana");
    auto const guild = found("Textes", ana);
    auto const letters = [](std::size_t many) {
        std::string out;
        for (std::size_t i = 0; i < many; ++i)
            out += "\xD0\x96"; // two bytes each
        return out;
    };
    for (auto const& [op, most, target] : {std::tuple{GuildOp::motd, 128U, 0U}, {GuildOp::info, 500U, 0U}, {GuildOp::public_note, 31U, ana},
             {GuildOp::officer_note, 31U, ana}, {GuildOp::rank_add, 15U, 0U}, {GuildOp::rank_edit, 15U, 0U}})
    {
        BOOST_TEST((run(guild, op, ana, target, letters(most + 1)) == GuildResult::invalid));
        BOOST_TEST((run(guild, op, ana, target, letters(most)) == GuildResult::ok));
    }
    auto const it = as_it_is(guild).value();
    BOOST_TEST(it.motd == letters(128));
    BOOST_TEST(it.info == letters(500));
    BOOST_TEST(it.members[0].officer_note == letters(31));
    BOOST_TEST(it.ranks[0].name == letters(15));
    BOOST_TEST(it.ranks[0].rights == right::all); // whatever is asked
    BOOST_TEST((run(guild, GuildOp::rank_edit, ana, 0, "") == GuildResult::invalid));
    BOOST_TEST((run(guild, GuildOp::motd, ana, 0, "") == GuildResult::ok));
    auto none = command(guild, GuildOp::rank_edit, ana, 0, "x");
    none.rank = 6;
    BOOST_TEST((edit(none).result == GuildResult::invalid));
}

BOOST_AUTO_TEST_CASE(ranks_and_disbanding)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const guild = found("Rangs", ana);
    BOOST_TEST((run(guild, GuildOp::rank_delete, ana) == GuildResult::ranks_locked));
    for (int i = 0; i < 5; ++i)
        BOOST_TEST((run(guild, GuildOp::rank_add, ana, 0, "Rank " + std::to_string(i)) == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::rank_add, ana, 0, "Too many") == GuildResult::ranks_locked));
    join(guild, ana, bob);
    BOOST_TEST(rank(guild, bob) == 9);
    BOOST_TEST((run(guild, GuildOp::rank_delete, ana) == GuildResult::ranks_locked)); // Bob has it
    BOOST_TEST((run(guild, GuildOp::rank_delete, bob) == GuildResult::no_rights));
    BOOST_REQUIRE((run(guild, GuildOp::leave, bob) == GuildResult::ok));
    BOOST_TEST((run(guild, GuildOp::rank_delete, ana) == GuildResult::ok));
    BOOST_TEST(as_it_is(guild)->ranks.size() == 9U);
    BOOST_TEST((run(guild, GuildOp::leave, ana) == GuildResult::ok)); // alone in it
    BOOST_TEST(!as_it_is(guild).has_value());
    BOOST_TEST((news.guilds.back().change == GuildChange::disbanded));
    for (auto const* const table : {"guild", "guild_rank", "guild_member", "guild_event"})
        BOOST_TEST(count(table) == 0);
    auto const mirror = mirrors_of(*db, {.realm = 3, .characters = {ana}, .groups = {}, .guilds = {{guild, 3}}}).value();
    BOOST_TEST(mirror.gone_guilds.size() == 1U);
    BOOST_TEST((mirror.profiles.at(0) == msg::SocialProfile{ana, true, 0, 0, 0, 0}));
    BOOST_TEST(found("Rangs", ana) > guild); // the name is free, the number is not
    BOOST_TEST(!end_guild(*db, news, 2, guild + 1).value()); // of another realm
    BOOST_TEST(end_guild(*db, news, 3, guild + 1).value());
    BOOST_TEST((news.guilds.back().change == GuildChange::disbanded));
    BOOST_TEST(!end_guild(*db, news, 3, guild + 1).value());
    BOOST_TEST(count("guild") == 0);
}

BOOST_AUTO_TEST_CASE(the_log_keeps_the_last_hundred)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const guild = found("Memoire", ana);
    join(guild, ana, bob);
    for (int i = 0; i < 51; ++i)
    {
        BOOST_REQUIRE((run(guild, GuildOp::promote, ana, bob) == GuildResult::ok));
        BOOST_REQUIRE((run(guild, GuildOp::demote, ana, bob) == GuildResult::ok));
    }
    auto const kept = log(guild);
    BOOST_REQUIRE(kept.size() == msg::max_guild_log);
    BOOST_TEST(count("guild_event") == 100);
    BOOST_TEST((kept.back().kind == GuildLogKind::demoted));
    BOOST_TEST(std::ranges::is_sorted(kept, {}, &msg::GuildLogEntry::at));
}

BOOST_AUTO_TEST_CASE(a_deleted_character_leaves_its_guild)
{
    auto const ana = one("Ana");
    auto const bob = one("Bob");
    auto const cid = one("Cid");
    auto const dan = one("Dan");
    auto const guild = found("Heritiers", ana);
    join(guild, ana, bob);
    join(guild, ana, dan, 1);
    join(guild, ana, cid, 1); // 3 like Dan, who joined before
    BOOST_REQUIRE(delete_character(*db, news, 3, bob, now).has_value());
    BOOST_TEST(profile(bob).guild == 0U);
    BOOST_TEST((log(guild).back().kind == GuildLogKind::left));

    BOOST_REQUIRE(rename_character(*db, news, 3, cid, "Cyd", rules.naming).has_value());
    BOOST_TEST((news.guilds.back().change == GuildChange::renamed));
    BOOST_TEST(news.guilds.back().text == "Cyd");
    // The master: to the highest rank, and to who joined first.
    auto const before = as_it_is(guild).value();
    news = {};
    BOOST_REQUIRE(delete_character(*db, news, 3, ana, now).has_value());
    auto const after = as_it_is(guild).value();
    BOOST_TEST(after.leader == dan);
    BOOST_TEST(rank(guild, dan) == 0);
    BOOST_TEST(after.members.size() == 2U);
    BOOST_TEST(same(follow(before, news.guilds), after));
    BOOST_TEST(news.guilds.back().actor == 0U);
    // The last one: no guild any more, its name is free.
    BOOST_REQUIRE(delete_character(*db, news, 3, dan, now).has_value());
    BOOST_TEST(as_it_is(guild)->leader == cid);
    BOOST_REQUIRE(delete_character(*db, news, 3, cid, now).has_value());
    BOOST_TEST((news.guilds.back().change == GuildChange::disbanded));
    BOOST_TEST(count("guild") == 0);
    BOOST_REQUIRE(restore_character(*db, 3, ana, rules).has_value());
    BOOST_TEST(profile(ana).guild == 0U);
    BOOST_TEST((refused("Heritiers", bob) == GuildMade::no_leader)); // deleted
    found("Heritiers", ana);
}

BOOST_AUTO_TEST_SUITE_END()
