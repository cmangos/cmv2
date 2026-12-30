// SPDX-License-Identifier: MIT
// Players that trade all the time, on real maps with a real store, each a process that is killed at any moment. After each, on the disk:
//
//   nothing lost, nothing twice   the money of all of them together, each item, its enchantment, its charges: what they began with
//   for the two or for neither    each exchange is written for both, or for none
//   as it was exchanged           what each has is what the map said of its last exchange, to the slot of each item
//   what is kept is kept          an exchange said to be complete is there
//
// On SQLite, or the server of CM_TEST_ENGINE ("mysql", "postgresql"). CM_VAULT_KILL_RUNS: how many times (12).
#define BOOST_TEST_MODULE map_trade_kill
#include <boost/test/included/unit_test.hpp>

#include "vault/db/tests/Game.h"
#include "vault/server/tests/Killed.h"
#include "vault/server/tests/Play.h"

#include "map/tests/TradeWords.h"
#include "vault/db/Ids.h"
#include "vault/db/Items.h"

#include <cm/link/test/Ports.h>
#include <cm/supervise/ServiceRuntime.h>

#include <random>
#include <set>
#include <sstream>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using link::PeerRole;
using map::test::Word;

namespace
{

constexpr std::uint32_t players_of_each = 5;
constexpr std::int64_t money_of_each = 1000;
constexpr int treasures_of_each = 4;
constexpr int herbs_of_each = 3; // stacks, of 9

struct Exchange
{
    char what = 0; // W: sent, K: said to be kept
    Word a;
    Word b;
};

struct Now // on the disk
{
    std::uint64_t epoch = 0;
    std::int64_t xp = 0;
    std::int64_t money = 0;
    std::string items;
};

struct Bench : Game
{
    struct Map
    {
        std::uint8_t realm = 0;
        std::uint64_t id = 0;
        link::Fingerprint key;
        std::vector<std::uint32_t> players{};
        std::unique_ptr<Process> process{};
    };

    Bench()
    {
        write_text(dir / "place", supervise::to_text(place));
        write_text(dir / "port", std::to_string(port));
        write_text(dir / "store.key", store_key.private_pem().value());
        write_text(dir / "login.print", login_key.fingerprint().to_string());
        for (auto& map : maps)
            for (std::uint32_t i = 0; i < players_of_each; ++i)
                map.players.push_back(make_player(map.realm, i));
        start_store();
        login.emplace(loop, login_key, Address{port, store_key.fingerprint(), link::Transport::automatic});
        for (auto& map : maps)
            start_map(map);
    }

    std::uint32_t make_player(std::uint8_t realm, std::uint32_t i)
    {
        auto one = wanted(std::string{"Trader"} + static_cast<char>('a' + i), realm, 100 * realm + i);
        one.xp = 0;
        one.money = money_of_each;
        one.looks.race = 1;
        one.looks.class_id = 1;
        auto const character = static_cast<std::uint32_t>(create_character(*db, one, rules, now).value().id);
        accounts[character] = 100 * realm + i;
        MapOf const maker{.process = 1, .realm = realm, .expansion = static_cast<link::Expansion>(realm - 1)};
        auto id = static_cast<std::int64_t>(reserve_ids(*db, maker.process, msg::ReserveKind::item, treasures_of_each + herbs_of_each, now).value().first);
        msg::WriteEntry made{character, take(*db, realm, character, maker.process, now).value().value(), 1, {}};
        auto& changes = made.difference.changes;
        for (int j = 0; j < treasures_of_each + herbs_of_each; ++j, ++id)
        {
            bool const is_treasure = j < treasures_of_each;
            gen::ItemRow row;
            row.item_id = id;
            row.slot = static_cast<std::int16_t>(23 + j);
            row.entry = is_treasure ? map::test::trade_treasure : map::test::trade_herb;
            row.stack_count = is_treasure ? 1 : 9;
            row.durability = is_treasure ? 30 : 0;
            changes.item.put.push_back(row);
            if (!is_treasure)
                continue;
            changes.item_enchantment.replaced.push_back({id});
            changes.item_enchantment.rows.push_back({.item_id = id, .enchant_slot = 0, .enchantment_id = 1900, .duration_ms = 0, .charges = 0});
            changes.item_spell_charge.replaced.push_back({id});
            changes.item_spell_charge.rows.push_back({.item_id = id, .spell_index = 0, .charges = -2});
        }
        made.difference.release = true;
        auto const saved = save(*db, news, maker, {&made, 1}, {}, now).value().front();
        BOOST_REQUIRE_MESSAGE((saved.verdict == Verdict::applied), saved.why);
        return character;
    }

    void start_store() { store = std::make_unique<Process>(dir, std::vector<std::string>{"store", dir.string(), std::to_string(port)}); }
    void start_map(Map& map)
    {
        map.id = ++last_id;
        journals.push_back(map.id);
        map.process = std::make_unique<Process>(dir, std::vector<std::string>{dir.string(), std::to_string(map.id), std::to_string(map.realm - 1)}, CM_TRADE_PROGRAM);
        auto const print = dir / std::format("map-{}.print", map.id);
        for (auto const end = std::chrono::steady_clock::now() + 30s; !fs::exists(print) && std::chrono::steady_clock::now() < end;)
            std::this_thread::sleep_for(2ms);
        std::ifstream in{print, std::ios::binary};
        map.key = link::Fingerprint::parse(std::string{std::istreambuf_iterator<char>{in}, {}}).value();
        std::vector<msg::RegistryPeer> known;
        for (auto const& one : maps)
            if (one.id != 0)
                known.push_back({one.id, PeerRole::map, one.realm, "map" + std::to_string(one.id), one.key.digest()});
        login->know(std::move(known));
    }
    void give(Map& map, std::uint32_t character, std::chrono::milliseconds within)
    {
        if (auto const epoch = login->give(character, accounts.at(character), map.id, map.realm, within))
        {
            std::ofstream{dir / std::format("map-{}.orders", map.id), std::ios::binary | std::ios::app} << std::format("take {} {}\n", character, *epoch);
        }
    }
    // They play; those who left come back.
    void play(std::chrono::milliseconds during)
    {
        auto const end = std::chrono::steady_clock::now() + during;
        while (std::chrono::steady_clock::now() < end)
            for (auto& map : maps)
            {
                auto const character = map.players.at(random() % map.players.size());
                if (login->holder(character, map.realm).process != map.id)
                    give(map, character, 200ms);
                std::this_thread::sleep_for(3ms);
            }
    }

    // What they said, for a failure.
    std::string said() const
    {
        std::string out;
        for (auto const& name : {std::string{"output.txt"}, std::format("map-{}.log", last_id)})
        {
            std::ifstream in{dir / name, std::ios::binary};
            out += std::string{std::istreambuf_iterator<char>{in}, {}};
        }
        return out.size() > 6000 ? out.substr(out.size() - 6000) : out;
    }
    std::vector<Exchange> journal() const
    {
        std::vector<Exchange> out;
        for (auto const id : journals)
        {
            std::ifstream in{dir / std::format("map-{}.journal", id), std::ios::binary};
            std::string const text{std::istreambuf_iterator<char>{in}, {}};
            std::istringstream lines{text.substr(0, text.rfind('\n') + 1)};
            for (Exchange one; lines >> one.what >> one.a >> one.b;)
                out.push_back(one);
        }
        return out;
    }

    void compare(std::string const& after)
    {
        auto const said = journal(); // first: what it says is kept was on the disk by then
        std::map<std::uint32_t, Now> disk;
        {
            auto const at_once = db->begin_read();
            BOOST_REQUIRE(at_once.has_value());
            for (auto const& map : maps)
            {
                std::int64_t money = 0;
                std::int64_t herbs = 0;
                std::set<std::int64_t> treasures;
                for (auto const character : map.players)
                {
                    auto const read = find_character(*db, map.realm, character).value();
                    auto const lease = find_lease(*db, character).value();
                    BOOST_TEST(!lease.set_aside, after);
                    gen::CharacterRows rows;
                    auto const items = read_items(*db, {HolderKind::character, character, map.realm}).value();
                    rows.item = items.item;
                    rows.item_enchantment = items.item_enchantment;
                    rows.item_spell_charge = items.item_spell_charge;
                    disk[character] = {lease.epoch, read.xp, read.money, map::test::words_of(rows)};
                    money += read.money;
                    std::set<std::int16_t> slots;
                    for (auto const& row : rows.item)
                    {
                        BOOST_TEST(slots.insert(row.slot).second, after);
                        if (row.entry == map::test::trade_herb)
                            herbs += row.stack_count;
                        else
                            BOOST_TEST(treasures.insert(row.item_id).second, after);
                    }
                    BOOST_TEST(static_cast<std::size_t>(std::ranges::count(rows.item, map::test::trade_treasure, &gen::ItemRow::entry)) == rows.item_enchantment.size(), after);
                    BOOST_TEST(rows.item_enchantment.size() == rows.item_spell_charge.size(), after);
                }
                BOOST_TEST(money == money_of_each * players_of_each, after << ": realm " << int{map.realm} << " has " << money);
                BOOST_TEST(herbs == 9 * herbs_of_each * players_of_each, after << ": realm " << int{map.realm} << " has " << herbs << " herbs");
                BOOST_TEST(treasures.size() == std::size_t{treasures_of_each * players_of_each}, after);
            }
        }
        auto const written = journal(); // now: what was sent is said before it is
        std::map<std::uint32_t, bool> as_said;
        for (auto const& one : written)
        {
            for (auto const* const word : {&one.a, &one.b})
            {
                auto const& there = disk.at(word->character);
                if (one.what == 'W' && word->xp == there.xp && word->epoch <= there.epoch)
                    as_said[word->character] = as_said[word->character] || (word->money == there.money && word->items == there.items);
            }
            if (disk.at(one.a.character).epoch == one.a.epoch && disk.at(one.b.character).epoch == one.b.epoch)
            {
                ++compared;
                BOOST_TEST((disk.at(one.a.character).xp >= one.a.xp) == (disk.at(one.b.character).xp >= one.b.xp),
                    after << ": written for one alone: " << one.a.text() << " and " << one.b.text());
            }
        }
        for (auto const& [character, is] : as_said)
            BOOST_TEST(is, after << ": " << character << " has " << disk.at(character).money << " " << disk.at(character).items << ", as nobody said");
        for (auto const& one : said)
            if (one.what == 'K')
                for (auto const* const word : {&one.a, &one.b})
                    BOOST_TEST(disk.at(word->character).xp >= word->xp, after << ": it was said to be kept: " << word->text());
    }

    // The exchanges that were said to be complete.
    std::size_t kept() const { return static_cast<std::size_t>(std::ranges::count(journal(), 'K', &Exchange::what)); }

    std::map<std::uint32_t, std::uint32_t> accounts;
    std::uint16_t port = link::test::pick_port();
    link::KeyPair store_key = new_key();
    link::KeyPair login_key = new_key();
    Loop loop;
    std::unique_ptr<Process> store;
    std::optional<Login> login;
    std::array<Map, 3> maps{Map{.realm = 1, .key = {}}, Map{.realm = 2, .key = {}}, Map{.realm = 3, .key = {}}};
    std::vector<std::uint64_t> journals;
    std::uint64_t last_id = 100;
    std::mt19937 random{std::random_device{}()};
    std::size_t compared = 0;
};

} // namespace

BOOST_FIXTURE_TEST_CASE(for_the_two_or_for_neither, Bench)
{
    BOOST_REQUIRE_MESSAGE(login->peer.connected(), "the store does not start: see output.txt");
    std::size_t lost = 0; // sent, and never on the disk: the falls cut some
    for (int run = 0; run < runs(); ++run)
    {
        // Enough to fall among, however slow the machine is now: each run has its share.
        auto const enough = kept() + 6;
        play(std::chrono::milliseconds{150 + random() % 350});
        for (int more = 0; more < 100 && kept() < enough; ++more)
            play(std::chrono::milliseconds{100 + random() % 200});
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
        if (of_store)
            start_store();
        if (of_map)
        {
            BOOST_REQUIRE(login->dead(fallen));
            compare(after + ", its characters freed");
            start_map(victim);
        }
        BOOST_REQUIRE(login->peer.connected());
    }
    play(1s);
    write_text(dir / "stop-maps", "");
    for (auto& map : maps)
        BOOST_TEST(map.process->ended().value_or(-1) == 0);
    write_text(dir / "stop-store", "");
    BOOST_TEST(store->ended().value_or(-1) == 0);
    compare("at the end");
    auto const lines = journal();
    auto const sent = static_cast<std::size_t>(std::ranges::count(lines, 'W', &Exchange::what));
    auto const kept = this->kept();
    lost = sent - kept;
    BOOST_TEST_MESSAGE(std::format("{} times: {} exchanges sent, {} said to be complete, {} cut or not said; {} looked at on both sides", runs(), sent, kept, lost, compared));
    BOOST_TEST(kept > static_cast<std::size_t>(runs()) * 5, said());
}
