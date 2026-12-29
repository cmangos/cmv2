// SPDX-License-Identifier: MIT
// The store service killed at any moment while groups, guilds and friends change, and characters are deleted, given back, renamed. This
// test is the social service, and the administrator. A request without an answer is asked again, the same, until there is one.
//
//   nothing lost      what was answered is on the disk, whatever fell since
//   nothing twice     a change asked again after a fall was made once: the version says how often
//   the same story    the copies, kept by what is told, are what the disk says; after a fall they are asked for again
//   nothing broken    a group has two members at least, its leader among them; a guild has its master, alone at the rank 0; nobody who
//                     is deleted is anywhere
//
// On SQLite, or the server of CM_TEST_ENGINE ("mysql", "postgresql"). CM_VAULT_KILL_RUNS: how many falls (12).
#define BOOST_TEST_MODULE cm_vault_social_kill
#include <boost/test/included/unit_test.hpp>

#include "Killed.h"
#include "Play.h"

#include "../../db/tests/Copies.h"
#include "../../db/tests/Game.h"
#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"

#include <cm/admin/Client.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/test/Ports.h>
#include <cm/store/Units.h>
#include <cm/supervise/ServiceRuntime.h>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

#include <algorithm>
#include <atomic>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <random>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;

namespace
{

constexpr std::uint32_t actors = 14;
constexpr std::uint8_t realm = 1;

struct Social : Game
{
    Social()
    {
        write_text(dir / "place", supervise::to_text(place));
        write_text(dir / "store.key", store_key.private_pem().value());
        write_text(dir / "login.print", new_key().fingerprint().to_string());
        write_text(dir / "social.print", social_key.fingerprint().to_string());
        for (std::uint32_t i = 0; i < actors; ++i)
            all.push_back(static_cast<std::uint32_t>(make(std::string{"Actor"} + static_cast<char>('a' + i), realm, 100 + i).id));
        start();
        peer.emplace(loop, social_key, link::PeerRole::social, Address{port, store_key.fingerprint(), link::Transport::automatic},
            [this](std::shared_ptr<link::Connection> const& connection) {
                ++links;
                connection->on<msg::GroupChanged>([this](msg::GroupChanged const& one) { hear(groups, one.group, one); });
                connection->on<msg::GuildChanged>([this](msg::GuildChanged const& one) { hear(guilds, one.guild, one); });
                connection->on<msg::ContactGone>([this](msg::ContactGone const&) { ++gone_told; });
            });
        peer->reconnector->start();
        BOOST_REQUIRE_MESSAGE(peer->connected(), "the store does not start: see output.txt");
    }
    ~Social()
    {
        if (killer.joinable())
            killer.join();
    }
    Social(Social const&) = delete;
    Social& operator=(Social const&) = delete;

    void start() { store = std::make_unique<Process>(dir, std::vector<std::string>{"store", dir.string(), std::to_string(port)}); }

    // --- The copies, on the loop ---

    template <class Copy, class Change>
    void hear(std::map<std::uint32_t, Copy>& held, std::uint32_t id, Change const& one)
    {
        auto& copy = held[id];
        if (one.version != copy.version + 1) // one that is new, or missed: as the social service, it is asked for
        {
            stale = true;
            return;
        }
        apply(copy, one);
        if (copy.members.empty())
            held.erase(id);
    }
    void ask_for_all()
    {
        msg::MirrorLoad wanted{.realm = realm, .characters = all, .groups = {}, .guilds = {}};
        std::uint64_t link = 0;
        msg::MirrorLoaded found;
        while (true)
        {
            link = loop.call([&] {
                stale = false;
                return links;
            });
            // Whose they are first, then what they are.
            auto const profiles = until_answered(wanted);
            msg::MirrorLoad whole{.realm = realm, .characters = {}, .groups = {}, .guilds = {}};
            std::set<std::uint32_t> of_groups;
            std::set<std::uint32_t> of_guilds;
            for (auto const& one : profiles.profiles)
            {
                if (one.group != 0 && of_groups.insert(one.group).second)
                    whole.groups.push_back({one.group, 0});
                if (one.guild != 0 && of_guilds.insert(one.guild).second)
                    whole.guilds.push_back({one.guild, 0});
            }
            found = until_answered(whole);
            if (loop.call([&] {
                    if (links != link)
                        return false; // it fell meanwhile
                    groups.clear();
                    guilds.clear();
                    for (auto& one : found.groups)
                        groups[one.group] = std::move(one);
                    for (auto& one : found.guilds)
                        guilds[one.guild] = std::move(one);
                    asked_on = link;
                    stale = false;
                    return true;
                }))
                return;
        }
    }

    // --- What is asked ---

    // Until there is an answer: `fell` says that some were lost.
    template <class T>
    typename T::Reply until_answered(T const& wanted)
    {
        auto const end = std::chrono::steady_clock::now() + 60s;
        fell = false;
        if (random() % 20 == 0) // its link falls just after, or once the store has done it, or later
            boost::asio::post(loop.io, [this, after = std::chrono::microseconds{random() % 4000}] {
                auto const cut = std::make_shared<boost::asio::steady_timer>(loop.io, after);
                cut->async_wait([this, cut](boost::system::error_code const&) {
                    if (auto const connection = peer->reconnector->connection())
                        connection->abort();
                });
            });
        while (true)
        {
            auto answer = peer->ask(wanted, 2s);
            if (answer)
                return std::move(*answer);
            fell = true;
            ++without_answer;
            BOOST_REQUIRE_MESSAGE(std::chrono::steady_clock::now() < end, "no answer: " << answer.error().message);
            std::this_thread::sleep_for(3ms);
        }
    }
    // Its code, "" when it was done.
    std::string administer(std::string const& command, boost::json::object args)
    {
        args["realm"] = realm;
        administered = true;
        auto const end = std::chrono::steady_clock::now() + 60s;
        while (true)
        {
            auto const answer = admin::ask(dir, admin::Service::store, {1, command, args}, 2s);
            if (answer && answer->reply.result)
                return {};
            if (answer && answer->reply.result.error().code != admin::code::unavailable && answer->reply.result.error().code != admin::code::internal)
                return answer->reply.result.error().code;
            BOOST_REQUIRE(std::chrono::steady_clock::now() < end);
            std::this_thread::sleep_for(3ms);
        }
    }

    std::uint32_t any() { return all[random() % all.size()]; }
    std::uint64_t key() { return ++last_key; }

    void a_group()
    {
        msg::GroupEdit edit{.key = key(), .realm = realm, .op = msg::GroupOp::create, .actor = any(), .target = any()};
        auto const own = loop.call([&]() -> std::optional<msg::GroupMirror> {
            for (auto const& [id, group] : groups)
                if (std::ranges::contains(group.members, edit.actor, &msg::GroupMember::character))
                    return group;
            return std::nullopt;
        });
        if (own)
        {
            edit.group = own->group;
            edit.version = own->version;
            edit.actor = random() % 3 != 0 ? own->leader : edit.actor;
            edit.other = own->members[random() % own->members.size()].character;
            edit.subgroup = static_cast<std::uint8_t>(random() % msg::subgroup_count);
            edit.flags = random() % 2 != 0 ? msg::group_member::main_tank : msg::group_member::main_assist;
            edit.on = random() % 3 != 0;
            edit.loot_method = static_cast<msg::LootMethod>(random() % 5);
            edit.loot_threshold = static_cast<std::uint8_t>(2 + random() % 5);
            edit.dungeon_difficulty = static_cast<std::uint8_t>(random() % 2);
            // Joining as often as all the rest: they would never be many.
            edit.op = random() % 2 != 0 ? msg::GroupOp::join : static_cast<msg::GroupOp>(2 + random() % 11);
            if (edit.op == msg::GroupOp::disband && random() % 4 != 0)
                edit.op = msg::GroupOp::raid;
            if (edit.op != msg::GroupOp::join && edit.op != msg::GroupOp::leave)
                edit.target = own->members[random() % own->members.size()].character;
        }
        auto const answer = until_answered(edit);
        done += answer.result == msg::GroupResult::ok ? 1 : 0;
        once(answer.result == msg::GroupResult::version_conflict, edit.version, answer.version, 3);
        kept(answer.result == msg::GroupResult::ok && answer.group != 0, groups_of(*db, realm, std::array{answer.group}).value(), answer.version);
    }
    void a_guild()
    {
        auto const some = loop.call([&]() -> std::optional<msg::GuildMirror> {
            if (guilds.size() < 2)
                return std::nullopt;
            return std::next(guilds.begin(), static_cast<std::ptrdiff_t>(random() % guilds.size()))->second;
        });
        if (!some)
        {
            auto const why = administer("guild.create", {{"guild", std::format("Guild {}", ++last_name)}, {"leader", std::to_string(any())}});
            done += why.empty() ? 1 : 0;
            return;
        }
        auto const& members = some->members;
        msg::GuildEdit edit{.key = key(), .realm = realm, .guild = some->guild, .version = some->version, .op = msg::GuildOp::join,
            .actor = random() % 4 != 0 ? some->leader : members[random() % members.size()].character, .target = any(), .text = {}};
        if (random() % 3 != 0)
        {
            edit.op = static_cast<msg::GuildOp>(1 + random() % 13); // all but to end it
            edit.target = members[random() % members.size()].character;
            edit.rank = static_cast<std::uint8_t>(random() % 6);
            edit.rights = static_cast<std::uint32_t>(random()) & msg::guild_right::all;
            edit.text = std::format("text {}", random() % 1000);
        }
        auto const answer = until_answered(edit);
        done += answer.result == msg::GuildResult::ok ? 1 : 0;
        once(answer.result == msg::GuildResult::version_conflict, edit.version, answer.version, 3);
        kept(answer.result == msg::GuildResult::ok, guilds_of(*db, realm, std::array{some->guild}).value(), answer.version);
    }
    void a_friend()
    {
        msg::ContactWrite const wanted{.realm = realm, .character = any(), .verb = static_cast<msg::ContactWriteVerb>(random() % 5), .contact = any(), .name = {},
            .note = std::format("note {}", random() % 100)};
        auto const answer = until_answered(wanted);
        if (answer.status != msg::ContactWriteStatus::done)
            return;
        ++done;
        friends[{wanted.character, wanted.contact}] = answer.contact.flags;
    }
    // Deleted, given back later; or another name.
    void a_character()
    {
        auto const who = any();
        if (deleted.contains(who))
        {
            (void)administer("char.restore", {{"number", who}}); // "conflict": it was done, and its answer lost
            deleted.erase(who);
        }
        else if (random() % 2 != 0)
        {
            (void)administer("char.delete", {{"character", std::to_string(who)}});
            deleted.insert(who);
            std::erase_if(friends, [&](auto const& one) { return one.first.first == who || one.first.second == who; });
        }
        else
        {
            std::string name{"Name"};
            for (auto left = ++last_name; left != 0; left /= 26)
                name += static_cast<char>('a' + left % 26);
            (void)administer("char.rename", {{"character", std::to_string(who)}, {"name", name}});
        }
        ++done;
    }

    // --- What must be ---

    // Nobody else changes anything: a version that moved is the first try, whose answer was lost. Once, then.
    void once(bool conflict, std::uint64_t asked, std::uint64_t now_, std::uint64_t most)
    {
        if (!conflict)
            return;
        ++lost_answers;
        BOOST_TEST(fell);
        BOOST_TEST(now_ > asked);
        BOOST_TEST(now_ <= asked + most);
    }
    template <class Found>
    void kept(bool answered_ok, Found const& found, std::uint64_t version)
    {
        if (answered_ok && !found.empty())
            BOOST_TEST(found.begin()->second.version == version);
    }
    // What an administrator does is told by another way than his answer: a little later, maybe.
    void wait_for_what_he_did()
    {
        auto const end = std::chrono::steady_clock::now() + 10s;
        while (std::chrono::steady_clock::now() < end)
        {
            if (loop.call([&] { return stale || links != asked_on; }))
                ask_for_all();
            auto const versions = [&](char const* what) {
                std::map<std::uint32_t, std::uint64_t> out;
                BOOST_REQUIRE(store::each_row(db->query(what), [&](store::Statement const& row) { out[static_cast<std::uint32_t>(row.int64(0))] = from_db(row.int64(1)); }).has_value());
                return out;
            };
            auto const of_groups = versions("SELECT party_id, row_version FROM party");
            auto const of_guilds = versions("SELECT guild_id, row_version FROM guild");
            auto const same = [](auto const& held, auto const& there) {
                return held.size() == there.size() &&
                    std::ranges::all_of(held, [&](auto const& one) { return there.contains(one.first) && there.at(one.first) == one.second.version; });
            };
            if (loop.call([&] { return same(groups, of_groups) && same(guilds, of_guilds); }))
                return;
            std::this_thread::sleep_for(1ms);
        }
    }
    void compare(std::string const& after)
    {
        if (std::exchange(administered, false))
            wait_for_what_he_did();
        if (loop.call([&] { return stale || links != asked_on; }))
            ask_for_all();
        auto const [held_groups, held_guilds] = loop.call([&] { return std::pair{groups, guilds}; });
        auto const ids_of = [&](char const* what) {
            std::vector<std::uint32_t> out;
            BOOST_REQUIRE(store::each_row(db->query(what), [&](store::Statement const& row) { out.push_back(static_cast<std::uint32_t>(row.int64(0))); }).has_value());
            return out;
        };
        BOOST_TEST_CONTEXT(after)
        {
            auto const there = groups_of(*db, realm, ids_of("SELECT party_id FROM party")).value();
            BOOST_TEST((there == held_groups), "the groups are not as they were told");
            for (auto const& [id, group] : there)
            {
                BOOST_TEST(group.members.size() >= 2U);
                BOOST_TEST(group.members.size() <= (group.raid ? msg::raid_size : msg::party_size));
                BOOST_TEST(std::ranges::contains(group.members, group.leader, &msg::GroupMember::character));
                BOOST_TEST((group.looter == 0 || std::ranges::contains(group.members, group.looter, &msg::GroupMember::character)));
                for (std::uint8_t i = 0; i < msg::subgroup_count; ++i)
                    BOOST_TEST(std::ranges::count(group.members, i, &msg::GroupMember::subgroup) <= 5);
            }
            auto the_guilds = guilds_of(*db, realm, ids_of("SELECT guild_id FROM guild")).value();
            BOOST_TEST(the_guilds.size() == held_guilds.size());
            for (auto& [id, guild] : the_guilds)
            {
                BOOST_TEST(std::ranges::count(guild.members, 0, &msg::GuildMember::rank) == 1);
                BOOST_TEST(guild.members.front().character == guild.leader);
                BOOST_TEST((guild.ranks.size() >= msg::min_guild_ranks && guild.ranks.size() <= msg::max_guild_rank_count));
                auto held = held_guilds.contains(id) ? held_guilds.at(id) : msg::GuildMirror{};
                std::ranges::sort(held.members, {}, &msg::GuildMember::character);
                std::ranges::sort(guild.members, {}, &msg::GuildMember::character);
                BOOST_TEST((held == guild), "guild " << id << " is not as it was told");
            }
            for (char const* const table : {"party_member", "guild_member", "character_contact"})
                BOOST_TEST(db->scalar_int64(std::format("SELECT count(*) FROM {} t JOIN character_identity i ON i.character_id = t.character_id WHERE "
                                                        "i.deleted_at IS NOT NULL", table)).value().value_or(-1) == 0, table);
            std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint8_t> on_disk;
            BOOST_REQUIRE(store::each_row(db->query("SELECT character_id, contact_id, is_friend + 2 * is_ignored FROM character_contact"),
                [&](store::Statement const& row) {
                    on_disk[{static_cast<std::uint32_t>(row.int64(0)), static_cast<std::uint32_t>(row.int64(1))}] = static_cast<std::uint8_t>(row.int64(2));
                }).has_value());
            std::erase_if(friends, [](auto const& one) { return one.second == 0; });
            BOOST_TEST((on_disk == friends), "the friends are not as they were answered");
        }
    }
    void something()
    {
        auto const what = random() % 100;
        if (what < 45)
            a_group();
        else if (what < 80)
            a_guild();
        else if (what < 92)
            a_friend();
        else
            a_character();
    }

    std::uint16_t port = link::test::pick_port();
    link::KeyPair store_key = new_key();
    link::KeyPair social_key = new_key();
    std::vector<std::uint32_t> all;
    Loop loop;
    std::unique_ptr<Process> store;
    std::optional<Peer> peer;
    std::thread killer;
    // On the loop.
    std::map<std::uint32_t, msg::GroupMirror> groups;
    std::map<std::uint32_t, msg::GuildMirror> guilds;
    std::uint64_t links = 0;
    std::uint64_t asked_on = 0;
    bool stale = false;
    std::atomic<int> gone_told{0};
    // What the test knows.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint8_t> friends;
    std::set<std::uint32_t> deleted;
    std::uint64_t last_key = 0;
    std::uint64_t last_name = 0;
    int done = 0;
    int lost_answers = 0;
    int without_answer = 0;
    bool fell = false;
    bool administered = false;
    std::mt19937 random{std::random_device{}()};
};

} // namespace

BOOST_FIXTURE_TEST_CASE(nothing_lost_nothing_twice, Social)
{
    int asked = 0;
    for (int run = 0; run < runs(); ++run)
    {
        std::atomic<bool> killed{false};
        std::string not_started; // its own until it is joined
        auto const when = std::chrono::milliseconds{50 + random() % 300};
        killer = std::thread{[&] {
            std::this_thread::sleep_for(when);
            store->kill();
            try
            {
                start();
            }
            catch (std::exception const& error)
            {
                not_started = error.what();
            }
            killed = true;
        }};
        auto const until = done + 5;
        while (!killed || done < until)
        {
            something();
            ++asked;
            compare(std::format("run {}, request {}", run, asked));
        }
        killer.join();
        BOOST_REQUIRE_MESSAGE(not_started.empty(), not_started);
    }
    write_text(dir / "stop-store", "");
    BOOST_TEST(store->ended().value_or(-1) == 0);
    BOOST_TEST_MESSAGE(std::format("{} falls: {} requests, {} done, {} without an answer, {} of them done all the same; {} groups and {} guilds made, {} are left; {} times somebody was gone",
        runs(), asked, done, without_answer, lost_answers, db->scalar_int64("SELECT next_value - 1 FROM high_mark WHERE kind = 7").value().value_or(0),
        db->scalar_int64("SELECT next_value - 1 FROM high_mark WHERE kind = 5").value().value_or(0), count("party") + count("guild"), gone_told.load()));
}
