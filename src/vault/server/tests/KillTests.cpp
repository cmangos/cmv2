// SPDX-License-Identifier: MIT
// Real processes, killed at any moment: the store service, the maps, both. After each, what is on the disk is compared with what
// the maps knew:
//
//   nothing lost      what a map was told to be on the disk is there
//   nothing invented  each character is as a map wrote it, under the number that the disk says
//   nothing twice     the money of all of them together never changes, nor what they have of treasures, though it goes from one to
//                     another all the time, in trades and by mail
//   one name          an administrator renames them meanwhile: each has the last name that was confirmed, or the one that was asked,
//                     and never one that another has too
//
// On SQLite, or the server of CM_TEST_ENGINE ("mysql", "postgresql"). CM_VAULT_KILL_RUNS: how many times (12).
#define BOOST_TEST_MODULE cm_vault_kill
#include <boost/test/included/unit_test.hpp>

#include "Play.h"

#include "../../db/tests/Game.h"
#include "vault/db/Ids.h"
#include "vault/db/Items.h"

#include <cm/admin/Client.h>
#include <cm/link/test/Ports.h>
#include <cm/supervise/Process.h>
#include <cm/store/Units.h>
#include <cm/supervise/ServiceRuntime.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <thread>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using link::PeerRole;
namespace fs = std::filesystem;
namespace platform = cm::supervise::platform;

namespace
{

constexpr std::uint32_t actors = 10;
constexpr std::int64_t money_of_each = 1000;
constexpr std::uint32_t treasures_of_each = 3;
std::string const treasure_word = std::format("={}x1", treasure);

int runs()
{
    auto const* const given = std::getenv("CM_VAULT_KILL_RUNS");
    return given != nullptr ? std::max(1, std::atoi(given)) : 12;
}

void write_text(fs::path const& file, std::string const& text)
{
    std::ofstream{file, std::ios::binary} << text;
}

class Process
{
public:
    Process(fs::path const& dir, std::vector<std::string> arguments)
    {
        supervise::LaunchSpec spec;
        spec.program = CM_VAULT_PROGRAM;
        spec.arguments = std::move(arguments);
        spec.working_dir = dir;
        spec.output = dir / "output.txt";
        auto const launched = supervise::launch(spec);
        BOOST_REQUIRE_MESSAGE(launched, (launched ? std::string{} : launched.error()));
        m_process = *launched;
    }
    ~Process()
    {
        if (!m_ended)
            kill();
    }
    Process(Process const&) = delete;
    Process& operator=(Process const&) = delete;

    void kill()
    {
        platform::kill_process(m_process.pid);
        (void)ended();
    }
    // Its exit code, once it ended.
    std::optional<int> ended(std::chrono::milliseconds limit = 30s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (std::chrono::steady_clock::now() < end)
        {
            auto const seen = platform::check_process(m_process.pid, m_process.tag);
            if (seen.liveness != platform::Liveness::running)
            {
                m_ended = true;
                return seen.exit_code.value_or(-1);
            }
            std::this_thread::sleep_for(1ms);
        }
        return std::nullopt;
    }

private:
    supervise::Launched m_process;
    bool m_ended = false;
};

struct Line
{
    char what = 0;
    std::uint32_t character = 0;
    Epoch epoch = 0;
    Seq seq = 0;
    World::State state;
};

struct OnDisk
{
    Lease lease;
    World::State state;
};

// The administrator, on a thread of its own: names given at random, among fewer than are needed.
class Clerk
{
public:
    Clerk(fs::path dir, std::vector<std::uint32_t> all) : m_dir(std::move(dir)), m_all(std::move(all)), m_thread{[this] { run(); }} {}
    ~Clerk() { stop(); }
    Clerk(Clerk const&) = delete;
    Clerk& operator=(Clerk const&) = delete;
    void stop()
    {
        m_stop = true;
        if (m_thread.joinable())
            m_thread.join();
    }
    // The names that a character may have now: the last one that is sure, and all those asked since without an answer.
    std::map<std::uint32_t, std::set<std::string>> possible()
    {
        std::lock_guard const lock{m_mutex};
        return m_possible;
    }
    std::atomic<int> given{0};

private:
    void run()
    {
        std::mt19937 random{std::random_device{}()};
        while (!m_stop)
        {
            auto const character = m_all.at(random() % m_all.size());
            std::string const name{'N', 'e', static_cast<char>('a' + random() % 12)};
            bool is_new = false;
            {
                std::lock_guard const lock{m_mutex};
                if (!m_possible.contains(character))
                    m_possible[character].insert(std::string{"Actor"} + static_cast<char>('a' + (character - m_all.front())));
                is_new = m_possible[character].insert(name).second;
            }
            auto const answer = admin::ask(m_dir, admin::Service::store,
                {1, "char.rename", {{"character", std::to_string(character)}, {"name", name}, {"realm", 1}}}, 5s);
            bool const done = answer && answer->reply.result;
            bool const refused = answer && !done && answer->reply.result.error().code == admin::code::conflict; // in the world, or taken
            {
                std::lock_guard const lock{m_mutex};
                if (done)
                    m_possible[character] = {name};
                else if (refused && is_new)
                    m_possible[character].erase(name);
            }
            given += done ? 1 : 0;
            if (!done && !refused) // it fell: nobody knows
                std::this_thread::sleep_for(5ms);
        }
    }

    fs::path m_dir;
    std::vector<std::uint32_t> m_all;
    std::mutex m_mutex;
    std::map<std::uint32_t, std::set<std::string>> m_possible;
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};

struct Bench : Game
{
    Bench()
    {
        write_text(dir / "place", supervise::to_text(place));
        write_text(dir / "port", std::to_string(port));
        write_text(dir / "store.key", store_key.private_pem().value());
        write_text(dir / "login.print", login_key.fingerprint().to_string());
        for (std::uint32_t i = 0; i < actors; ++i)
        {
            auto wanted_one = wanted(std::string{"Actor"} + static_cast<char>('a' + i), 1, 100 + i);
            wanted_one.xp = 0;
            wanted_one.money = money_of_each;
            wanted_one.looks.race = 1;
            all.push_back(static_cast<std::uint32_t>(create_character(*db, wanted_one, rules, now).value().id));
            // As a map would.
            constexpr MapOf maker{.process = 1, .realm = 1, .expansion = link::Expansion::classic};
            auto const numbers = reserve_ids(*db, maker.process, msg::ReserveKind::item, treasures_of_each, now).value();
            msg::WriteEntry made{all.back(), take(*db, 1, all.back(), maker.process, now).value().value(), 1, {}};
            for (std::uint32_t j = 0; j < treasures_of_each; ++j)
                made.difference.changes.item.put.push_back({.slot = static_cast<std::int16_t>(23 + j),
                    .item_id = static_cast<std::int64_t>(numbers.first + j), .entry = treasure, .creator_id = {}, .gift_creator_id = {}, .text_id = {},
                    .duration_s = {}, .played_time_s = {}});
            made.difference.release = true;
            BOOST_REQUIRE((save(*db, maker, {&made, 1}, {}, now).value().front().verdict == Verdict::applied));
        }
        for (auto const& [character, there] : disk())
            made_as[character] = there.state;
        start_store();
        login.emplace(loop, login_key, Address{port, store_key.fingerprint(), link::Transport::automatic});
        for (auto& map : maps)
            start_map(map);
        clerk.emplace(dir, all);
    }

    struct Map
    {
        std::uint64_t id = 0;
        link::KeyPair key;
        std::unique_ptr<Process> process;
    };

    void start_store() { store = std::make_unique<Process>(dir, std::vector<std::string>{"store", dir.string(), std::to_string(port)}); }
    void start_map(Map& map)
    {
        map.id = ++last_id;
        map.key = new_key();
        journals.push_back(map.id);
        write_text(dir / std::format("map-{}.key", map.id), map.key.private_pem().value());
        map.process = std::make_unique<Process>(dir, std::vector<std::string>{"map", dir.string(), std::to_string(map.id)});
        std::vector<msg::RegistryPeer> known;
        for (auto const& one : maps)
            if (one.id != 0)
                known.push_back(Login::process(one.id, PeerRole::map, 1, one.key));
        login->know(std::move(known));
    }
    // Any of them to any map, from wherever it is; one at least, however slow this machine is, and then what `until` asks for.
    void give_some(std::chrono::milliseconds during, std::function<bool()> const& until = [] { return true; })
    {
        auto const begin = std::chrono::steady_clock::now();
        auto const before = given;
        while (std::chrono::steady_clock::now() < begin + during ||
            ((given == before || !until()) && std::chrono::steady_clock::now() < begin + 40s))
        {
            auto const at = random() % all.size();
            auto const& map = maps.at(random() % maps.size());
            if (auto const epoch = login->give(all[at], 100 + static_cast<std::uint32_t>(at), map.id, 1, 300ms))
            {
                std::ofstream{dir / std::format("map-{}.orders", map.id), std::ios::binary | std::ios::app}
                    << std::format("take {} {}\n", all[at], *epoch);
                ++given;
            }
        }
    }

    // What they all said, for a failure.
    std::string said() const
    {
        std::ifstream in{dir / "output.txt", std::ios::binary};
        return {std::istreambuf_iterator<char>{in}, {}};
    }
    // All that the maps wrote down, whole lines only.
    std::vector<Line> journal() const
    {
        std::vector<Line> out;
        for (auto const id : journals)
        {
            std::ifstream in{dir / std::format("map-{}.journal", id), std::ios::binary};
            std::string const text{std::istreambuf_iterator<char>{in}, {}};
            std::istringstream lines{text.substr(0, text.rfind('\n') + 1)};
            Line one;
            while (lines >> one.what >> one.character >> one.epoch >> one.seq >> one.state.xp >> one.state.money >> one.state.items)
                out.push_back(one);
        }
        return out;
    }
    // At one moment.
    std::map<std::uint32_t, OnDisk> disk()
    {
        auto const at_once = db->begin_read();
        BOOST_REQUIRE(at_once.has_value());
        in_the_mail = 0;
        BOOST_REQUIRE(store::each_row(db->query("SELECT money FROM mail"), [&](store::Statement const& row) { in_the_mail += row.int64(0); }).has_value());
        std::map<std::uint32_t, OnDisk> out;
        for (auto const one : all)
        {
            auto const read = find_character(*db, 1, one).value();
            out[one] = {find_lease(*db, one).value(), {read.xp, read.money, words_of(read_items(*db, {HolderKind::character, one, 1})->item)}};
        }
        return out;
    }

    void compare(std::string const& after)
    {
        // The disk first: what the maps write down later about it can only be more.
        auto const there = disk();
        auto const lines = journal();
        std::int64_t money = in_the_mail;
        BOOST_TEST_CONTEXT(after)
        {
            for (auto const& [character, now_there] : there)
            {
                money += now_there.state.money;
                // Nothing since it was given: as an earlier map left it, or as it was made.
                bool const fresh = now_there.lease.last_seq == 0 || now_there.lease.epoch == 1;
                bool written = fresh && now_there.state == made_as.at(character);
                BOOST_TEST(!now_there.lease.set_aside);
                for (auto const& line : lines)
                {
                    bool const this_one = fresh ? line.epoch < now_there.lease.epoch
                                                : line.epoch == now_there.lease.epoch && line.seq == now_there.lease.last_seq;
                    written = written || (line.what == 'W' && line.character == character && this_one && line.state == now_there.state);
                }
                BOOST_TEST(written, std::format("{} is as nobody wrote it: epoch {}, write {}, xp {}, money {}, items {}", character,
                                        now_there.lease.epoch, now_there.lease.last_seq, now_there.state.xp, now_there.state.money, now_there.state.items));
            }
        }
        BOOST_TEST(money == money_of_each * actors, after << ": " << money);
        auto const treasures = db->scalar_int64("SELECT count(*) FROM item WHERE entry = ? AND item_id <= ?", treasure, treasures_of_each * actors);
        BOOST_TEST(treasures.value().value_or(0) == treasures_of_each * actors, after);
    }
    // How many were sent.
    std::int64_t letters() { return db->scalar_int64("SELECT next_value FROM high_mark WHERE kind = ?", IdKind::mail).value().value_or(1) - 1; }
    // Things were found, and somebody has a treasure that he was not made with.
    bool things_went_round(std::vector<Line> const& lines) const
    {
        return std::ranges::any_of(lines, [](Line const& one) { return one.state.items.contains("=25x"); }) &&
            std::ranges::any_of(lines, [this](Line const& one) {
                std::istringstream words{one.state.items};
                for (std::string word; std::getline(words, word, ',');)
                    if (word.ends_with(treasure_word) && !("," + made_as.at(one.character).items).contains("," + word.substr(0, word.find(':') + 1)))
                        return true;
                return false;
            });
    }
    // What was confirmed before, which `heard` holds, is on the disk.
    void nothing_lost(std::vector<Line> const& heard, std::string const& after)
    {
        auto const there = disk();
        for (auto const& line : heard)
        {
            if (line.what != 'C')
                continue;
            auto const& now_there = there.at(line.character);
            bool const kept = now_there.state.xp >= line.state.xp && now_there.lease.epoch >= line.epoch &&
                (now_there.lease.epoch > line.epoch || now_there.lease.last_seq >= line.seq);
            BOOST_TEST(kept, std::format("{}: write {} of {} (epoch {}, xp {}) was confirmed; the disk has {} (epoch {}, xp {})", after, line.seq,
                                 line.character, line.epoch, line.state.xp, now_there.lease.last_seq, now_there.lease.epoch, now_there.state.xp));
        }
    }

    // With nobody at work on the disk.
    void names_are_whole(std::string const& after)
    {
        std::set<std::string> on_disk;
        std::map<std::uint32_t, std::string> names;
        for (auto const one : all)
            on_disk.insert(names[one] = find_character(*db, 1, one).value().name);
        auto const may_be = clerk->possible();
        BOOST_TEST(on_disk.size() == all.size(), after);
        BOOST_TEST(count("character_name") == actors, after);
        for (auto const& [character, set] : may_be)
        {
            BOOST_TEST(set.contains(names[character]), after << ": " << character << " is named " << names[character]);
            BOOST_TEST(find_character(*db, 1, names[character]).value().id == character, after);
        }
    }

    std::uint16_t port = link::test::pick_port();
    link::KeyPair store_key = new_key();
    link::KeyPair login_key = new_key();
    std::vector<std::uint32_t> all;
    std::map<std::uint32_t, World::State> made_as;
    std::int64_t in_the_mail = 0; // the last time that the disk was looked at
    Loop loop;
    std::unique_ptr<Process> store;
    std::optional<Login> login;
    std::optional<Clerk> clerk;
    std::array<Map, 2> maps;
    std::vector<std::uint64_t> journals;
    std::uint64_t last_id = 100;
    std::mt19937 random{std::random_device{}()};
    std::size_t given = 0;
};

} // namespace

BOOST_FIXTURE_TEST_CASE(nothing_lost_nothing_twice, Bench)
{
    BOOST_REQUIRE_MESSAGE(login->peer.connected(), "the store does not start: see output.txt");
    for (int run = 0; run < runs(); ++run)
    {
        give_some(std::chrono::milliseconds{100 + random() % 400});
        auto const what = random() % 10;
        bool const of_store = what < 5 || what == 9;
        bool const of_map = what >= 5;
        auto& victim = maps.at(random() % maps.size());
        auto const after = std::format("run {}, {}", run, of_store && of_map ? "both killed" : of_store ? "the store killed" : "a map killed");
        auto const fallen = victim.id;
        if (of_map)
            victim.process->kill();
        if (of_store)
            store->kill();
        compare(after);
        nothing_lost(journal(), after);
        if (of_store)
        {
            names_are_whole(after);
            start_store();
        }
        if (of_map)
        {
            BOOST_REQUIRE(login->dead(fallen));
            compare(after + ", its characters freed");
            for (auto const& [character, lease_and_state] : disk())
                BOOST_TEST(lease_and_state.lease.process != fallen);
            start_map(victim);
        }
        BOOST_REQUIRE(login->peer.connected());
    }

    // All leave, and end well.
    // Something must have happened to each kind of thing, however slow this machine is.
    give_some(500ms, [this] {
        auto const so_far = journal();
        return clerk->given > 0 && std::ranges::count(so_far, 'C', &Line::what) > runs() && letters() > runs() && things_went_round(so_far);
    });
    clerk->stop();
    names_are_whole("at the end");
    write_text(dir / "stop-maps", "");
    for (auto& map : maps)
    {
        auto const code = map.process->ended().value_or(-1);
        BOOST_TEST(code == 0, code << ": " << said());
    }
    write_text(dir / "stop-store", "");
    auto const code_of_store = store->ended().value_or(-1);
    BOOST_TEST(code_of_store == 0, code_of_store << ": " << said());
    compare("at the end");
    auto const lines = journal();
    nothing_lost(lines, "at the end");
    auto const how_many = [this](std::string_view sql) { return db->scalar_int64(sql).value().value_or(0); };
    BOOST_TEST_MESSAGE(std::format("{} times: {} characters given, {} writes, {} confirmations read, {} names; {} letters: {} are left, {} of "
                                   "them sent back, with {} items",
        runs(), given, std::ranges::count(lines, 'W', &Line::what), std::ranges::count(lines, 'C', &Line::what), clerk->given.load(), letters(),
        count("mail"), how_many("SELECT count(*) FROM mail WHERE is_returned = 1"), how_many("SELECT count(*) FROM item WHERE holder_kind = 2")));
    BOOST_TEST(letters() > runs());
    BOOST_TEST(given >= static_cast<std::size_t>(runs()));
    BOOST_TEST(clerk->given > 0);
    BOOST_TEST(things_went_round(lines));
    BOOST_TEST(std::ranges::count(lines, 'C', &Line::what) > runs());
}
