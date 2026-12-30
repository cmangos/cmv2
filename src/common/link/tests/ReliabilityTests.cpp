// SPDX-License-Identifier: MIT
// Reliability on top of the link: numbered durable writes (DurableOutbox, DurableInbox), keyed requests
// (Idempotent.h), commands (Command.h, store::PendingCommands), the drain (Drain.h), and the priority check of the
// receiver. Through the fault bench (FaultProxy), with fixed seeds:
//   - repeated cuts with every frame sent twice: the receiver ends in the sender's state;
//   - kill -9 of the receiving process right after an ack: the acked data is there, and nothing is lost after it
//     restarts;
//   - a command lost in a cut is replayed and executed once; a keyed request whose reply is lost is answered
//     the same way, once; a drain waits for the acks.
// The test binary is also the receiver of the kill -9 test: `<binary> --receiver <db> <key.pem> <client key> <port>`.
#define BOOST_TEST_MODULE cm_link_reliability
#define BOOST_TEST_NO_MAIN
#include <boost/test/included/unit_test.hpp>

#include <cm/link/test/FaultProxy.h>
#include "ReliabilitySupport.h"

#include <cm/link/Drain.h>
#include <cm/link/Testing.h>
#include <cm/link/msg/StoreEconomy.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/paths/Paths.h>
#include <cm/store/Counter.h>
#include <cm/store/PendingCommands.h>
#include <cm/store/Tables.h>
#include <cm/test/TempDir.h>

#include <boost/asio/executor_work_guard.hpp>

#ifndef _WIN32
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <fstream>
#include <random>
#include <set>
#include <sstream>

using namespace cm::link;
using namespace cm::link::test;
using namespace std::chrono_literals;

namespace
{

boost::asio::ip::tcp::endpoint local(std::uint16_t port)
{
    return {boost::asio::ip::make_address("127.0.0.1"), port};
}

// A directory of the test's own, removed with this object (cm/test/TempDir.h).
struct Dir : cm::test::TempDir
{
    Dir() : cm::test::TempDir{"cm_link_reliability"} {}
};

bool test_opcode(std::uint16_t opcode)
{
    return opcode >= 0xF000;
}

// What the receiver of the writes sends back: its acks and refusals.
bool answer_to_a_write(std::uint16_t opcode)
{
    return opcode == raw(Opcode::durable_ack) || opcode == raw(Opcode::write_refused);
}

// The sending side of the tests: a map with its outbox, kept connected by a Reconnector, and its model of each
// character's value (what the receiver must end with).
struct TestMap
{
    TestMap(boost::asio::io_context& io, const KeyPair& key, ClientOptions client, DurableOutbox::Options options,
            std::uint64_t seed, bool duplicate = false)
    {
        outbox = DurableOutbox::create(io.get_executor(), options);
        std::weak_ptr<bool> weak = alive;
        outbox->on_full_state([this, weak](Entity character, Epoch epoch, Seq) {
            if (weak.expired())
                return;
            ++full_states;
            write(character, epoch, true);
        });
        outbox->on_dropped([this, weak](Entity character, Epoch, WriteRefusal why, const std::string&) {
            if (!weak.expired())
                dropped.emplace_back(character, why);
        });
        Reconnector::Options reconnect;
        reconnect.client = std::move(client);
        reconnect.first_delay = 20ms;
        reconnect.max_delay = 200ms;
        reconnect.seed = seed;
        link = Reconnector::create(io.get_executor(), tls_for(key), reconnect);
        link->on_connected([this, weak, duplicate](const std::shared_ptr<Connection>& connection) {
            if (weak.expired())
                return;
            outbox->bind(connection);
            if (duplicate)
                testing::set_duplicate_filter(connection, test_opcode);
            if (on_connection)
                on_connection(connection);
            outbox->resume();
        });
        link->on_disconnected([this, weak](const Error&) {
            if (!weak.expired())
                outbox->detach();
        });
        link->start();
    }

    ~TestMap()
    {
        alive.reset(); // the link's handlers may still run (its close): they see it and do nothing
        link->stop();
    }

    TestMap(const TestMap&) = delete;
    TestMap& operator=(const TestMap&) = delete;

    // A difference with the character's new value; folded into its unsent entry when allowed.
    void write(Entity character, Epoch epoch = 1, bool full = false, bool fold = true)
    {
        auto const value = ++values[character];
        std::function<void(rprobe::Diff&)> folding;
        if (fold && !full)
            folding = [value](rprobe::Diff& unsent) { unsent.value = value; };
        auto const made = outbox->write<rprobe::Diff>(
            character, epoch,
            [character, epoch, full, value](Seq seq) { return rprobe::Diff{character, epoch, seq, full, value}; },
            std::move(folding));
        BOOST_REQUIRE(made.has_value());
    }

    void trade(Entity a, Entity b)
    {
        auto const va = ++values[a];
        auto const vb = ++values[b];
        auto const made = outbox->write_group<rprobe::Trade>({{a, 1}, {b, 1}}, [=](std::span<const Seq> seqs) {
            return rprobe::Trade{{rprobe::TradePart{a, 1, seqs[0], va}, rprobe::TradePart{b, 1, seqs[1], vb}}};
        });
        BOOST_REQUIRE(made.has_value());
    }

    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::shared_ptr<DurableOutbox> outbox;
    std::shared_ptr<Reconnector> link;
    std::function<void(const std::shared_ptr<Connection>&)> on_connection;
    std::map<Entity, std::uint64_t> values;
    std::size_t full_states = 0;
    std::vector<std::pair<Entity, WriteRefusal>> dropped;
};

void check_state(const std::filesystem::path& db, const std::map<Entity, std::uint64_t>& values)
{
    auto const rows = TestVault::read(db);
    for (auto const& [character, value] : values)
    {
        auto const row = rows.find(character);
        BOOST_REQUIRE(row != rows.end());
        BOOST_TEST(row->second.value == value, "character " << character << ": " << row->second.value
                                                            << " on disk, " << value << " sent");
    }
}

} // namespace

// ---- The receiver's helpers ----

BOOST_AUTO_TEST_SUITE(inbox)

BOOST_AUTO_TEST_CASE(classify_follows_the_contract_table)
{
    DurableMark const mark{7, 40};
    BOOST_TEST((classify(mark, 7, 41) == WriteVerdict::apply));
    BOOST_TEST((classify(mark, 7, 40) == WriteVerdict::duplicate));
    BOOST_TEST((classify(mark, 7, 1) == WriteVerdict::duplicate));
    BOOST_TEST((classify(mark, 7, 43) == WriteVerdict::gap));
    BOOST_TEST((classify(mark, 7, 43, true) == WriteVerdict::apply)); // a full state answers a gap
    BOOST_TEST((classify(mark, 7, 40, true) == WriteVerdict::duplicate));
    BOOST_TEST((classify(mark, 6, 41) == WriteVerdict::stale_epoch));
    BOOST_TEST((classify(mark, 8, 1) == WriteVerdict::newer_epoch));
    BOOST_TEST((classify(mark, 7, 0) == WriteVerdict::invalid));
    BOOST_TEST((classify(DurableMark{8, 0}, 8, 1) == WriteVerdict::apply)); // seq restarts at 1 after a grant
    BOOST_TEST((applied(mark, 41) == DurableMark{7, 41}));
}

BOOST_AUTO_TEST_CASE(a_group_is_one_verdict)
{
    std::vector<DurableMark> const known{{1, 5}, {2, 9}};
    auto verdict = [&](std::vector<Numbered> writes) { return classify_group(known, writes); };
    BOOST_TEST((verdict({{1, 1, 6}, {2, 2, 10}}).verdict == WriteVerdict::apply));
    BOOST_TEST((verdict({{1, 1, 5}, {2, 2, 9}}).verdict == WriteVerdict::duplicate));
    auto const gap = verdict({{1, 1, 6}, {2, 2, 12}});
    BOOST_TEST((gap.verdict == WriteVerdict::gap));
    BOOST_TEST(gap.index == 1u);
    BOOST_TEST((verdict({{1, 0, 6}, {2, 2, 10}}).verdict == WriteVerdict::stale_epoch));
    auto const mixed = verdict({{1, 1, 6}, {2, 2, 9}}); // half applied: impossible from a correct sender
    BOOST_TEST((mixed.verdict == WriteVerdict::invalid));
    BOOST_TEST(mixed.index == 1u);
    BOOST_TEST((classify_group(known, std::vector<Numbered>{{1, 1, 6}}).verdict == WriteVerdict::invalid));
}

BOOST_AUTO_TEST_CASE(acks_are_cumulative_per_sender_and_split_at_the_limit)
{
    std::vector<std::pair<std::uint64_t, msg::DurableAck>> sent;
    DurableAckBatcher acks{[&](std::uint64_t sender, msg::DurableAck ack) { sent.emplace_back(sender, ack); }};
    acks.add(1, {10, 7, 3});
    acks.add(1, {10, 7, 5});
    acks.add(1, {10, 7, 4}); // older: the highest stays
    acks.add(2, {10, 7, 9});
    acks.add(1, {11, 3, 1});
    BOOST_TEST(acks.pending() == 3u);
    acks.flush();
    BOOST_REQUIRE_EQUAL(sent.size(), 2u);
    BOOST_TEST(sent[0].first == 1u);
    BOOST_TEST((sent[0].second.entries == std::vector<msg::DurableAckEntry>{{10, 7, 5}, {11, 3, 1}}));
    BOOST_TEST((sent[1].second.entries == std::vector<msg::DurableAckEntry>{{10, 7, 9}}));
    BOOST_TEST(acks.pending() == 0u);

    sent.clear();
    for (std::uint32_t character = 1; character <= limits::durable_acks + 10; ++character)
        acks.add(3, {character, 1, 1});
    acks.flush();
    BOOST_REQUIRE_EQUAL(sent.size(), 2u);
    BOOST_TEST(sent[0].second.entries.size() == limits::durable_acks);
    BOOST_TEST(sent[1].second.entries.size() == 10u);
    BOOST_TEST(encode(sent[0].second).has_value()); // within the message's limit
}

BOOST_AUTO_TEST_CASE(a_posted_flush_sends_one_ack_per_burst)
{
    std::vector<cm::move_only_function<void()>> posted;
    std::size_t messages = 0;
    DurableAckBatcher acks{[&](std::uint64_t, msg::DurableAck) { ++messages; },
                           [&](cm::move_only_function<void()> call) { posted.push_back(std::move(call)); }};
    for (std::uint32_t i = 1; i <= 50; ++i)
        acks.add(1, {i, 1, i});
    BOOST_REQUIRE_EQUAL(posted.size(), 1u); // one flush for the burst
    posted.front()();
    BOOST_TEST(messages == 1u);
    acks.add(1, {1, 1, 2});
    BOOST_TEST(posted.size() == 2u);
}

BOOST_AUTO_TEST_SUITE_END()

// ---- Keyed results and executed commands, without a network ----

BOOST_AUTO_TEST_SUITE(memories)

BOOST_AUTO_TEST_CASE(keys_increase_and_start_at_the_clock)
{
    IdempotencyKeys keys;
    auto const before = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    auto previous = keys.next();
    BOOST_TEST(previous >= before);
    for (int i = 0; i < 10'000; ++i)
    {
        auto const key = keys.next();
        BOOST_TEST_REQUIRE(key > previous);
        previous = key;
    }
}

BOOST_AUTO_TEST_CASE(executed_commands_are_acked_again_and_forgotten_after_their_time)
{
    auto now = std::chrono::steady_clock::now();
    ExecutedCommands executed{{.keep = 10min, .now = [&] { return now; }}};
    BOOST_TEST((executed.begin(1, 42).start == CommandStart::run));
    BOOST_TEST((executed.begin(1, 42).start == CommandStart::running));
    BOOST_TEST((executed.begin(2, 42).start == CommandStart::run)); // another sender's id space
    executed.finish(1, msg::CommandAck{42, CommandResult::not_loaded, 3, 4, "x"});
    auto const again = executed.begin(1, 42);
    BOOST_TEST((again.start == CommandStart::done));
    BOOST_TEST((again.ack == msg::CommandAck{42, CommandResult::not_loaded, 3, 4, "x"}));
    executed.abandon(2, 42);
    BOOST_TEST((executed.begin(2, 42).start == CommandStart::run));
    now += 11min;
    BOOST_TEST((executed.begin(1, 42).start == CommandStart::run));
}

BOOST_AUTO_TEST_SUITE_END()

// ---- Through the network ----

BOOST_AUTO_TEST_SUITE(durable)

// Random cuts while writing; every message sent twice both ways (writes and acks). The receiver ends in
// exactly the sender's state; each write applied once.
BOOST_AUTO_TEST_CASE(repeated_cuts_with_every_frame_sent_twice_end_in_the_same_state)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 20);
    TestVault vault{db, io};
    BOOST_REQUIRE(vault.ok());
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        vault.serve(connection);
        testing::set_duplicate_filter(connection, answer_to_a_write);
    };
    server.listen();
    FaultProxy proxy{io, local(server.port())};
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key, proxy.port()), {.window = 16}, 11, true};

    std::mt19937_64 random{2026};
    auto const roll = [&](std::uint64_t below) { return random() % below; };
    for (int round = 0; round < 200; ++round)
    {
        for (int i = 0; i < 6; ++i)
            map.write(static_cast<Entity>(1 + roll(20)), 1, false, roll(2) == 0);
        if (roll(5) == 0)
        {
            auto const a = static_cast<Entity>(1 + roll(20));
            auto const b = static_cast<Entity>(1 + (a + roll(18)) % 20);
            if (a != b)
                map.trade(a, b);
        }
        if (roll(12) == 0)
            proxy.cut_all();
        run_for(io, std::chrono::milliseconds{2 + roll(8)});
    }
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty(); }, 30s));
    auto const stats = map.outbox->stats();
    BOOST_TEST_MESSAGE("written " << stats.written << ", folded " << stats.folded << ", sent " << stats.sent
                                  << ", re-sent " << stats.resent << ", acked " << stats.acked << ", stale acks "
                                  << stats.stale_acks << "; receiver: applied " << vault.applied << ", duplicates "
                                  << vault.duplicates << ", reconnections " << map.link->stats().reconnections
                                  << ", ack p99 " << stats.ack_ms_p99 << " ms");
    BOOST_TEST(map.link->stats().reconnections > 3u);
    BOOST_TEST(stats.resent > 0u);
    BOOST_TEST(stats.folded > 0u);
    BOOST_TEST(vault.duplicates > 0u);
    // Every ack came twice, but those a cut stopped: the second one finds nothing left to do.
    BOOST_TEST(stats.stale_acks > stats.acked / 4);
    BOOST_TEST(vault.gaps == 0u);
    BOOST_TEST(map.full_states == 0u);
    BOOST_TEST(map.dropped.empty());
    // Exactly the sender's state, in the receiver's memory and on disk (everything acked is committed).
    for (auto const& [character, value] : map.values)
        BOOST_TEST(vault.memory().at(character).value == value);
    check_state(db, map.values);
}

// A write lost on a link that stays up (a bug, a dropped message) is a gap: the receiver refuses what follows, the
// outbox asks the application for a full state, and the receiver ends right.
BOOST_AUTO_TEST_CASE(a_gap_brings_a_full_state)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 3);
    TestVault vault{db, io};
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    int diffs = 0;
    TestMap map{io, key, server.client_options(key), {}, 12};
    map.on_connection = [&](const std::shared_ptr<Connection>& connection) {
        testing::set_send_filter(connection, [&](std::uint16_t opcode) {
            return opcode == raw(rprobe::Diff::opcode) && ++diffs == 3; // the third difference is lost
        });
    };
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    run_for(io, 30ms);
    for (int i = 0; i < 6; ++i)
        map.write(1, 1, false, false);
    map.write(2);
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty() && map.full_states == 1; }, 10s));
    BOOST_TEST(map.outbox->stats().gaps == 1u);
    BOOST_TEST(vault.gaps >= 1u);
    BOOST_TEST(map.dropped.empty());
    BOOST_TEST(vault.memory().at(1).value == map.values[1]);
    BOOST_TEST(vault.memory().at(2).value == map.values[2]);
    // The numbering went on after the full state.
    auto const leases = map.outbox->leases();
    BOOST_REQUIRE(!leases.empty());
    BOOST_TEST(leases.front().entity == 1u);
    BOOST_TEST(leases.front().last_acked == leases.front().last_sent);
    BOOST_TEST(leases.front().last_acked == vault.memory().at(1).last_seq);
}

// Release() called right after the final write, then a gap that drops that write: the entity stays in the outbox
// until its full state is written, and that full state goes on with the numbering (seq 1 again would be acked as a
// duplicate by the receiver, never applied). The entity leaves once the full state is acked.
BOOST_AUTO_TEST_CASE(a_released_entity_whose_final_write_a_gap_drops_keeps_its_numbering)
{
    boost::asio::io_context io;
    auto const outbox = DurableOutbox::create(io.get_executor(), {});
    std::vector<std::pair<Entity, Epoch>> wanted;
    outbox->on_full_state([&](Entity entity, Epoch epoch, Seq) { wanted.emplace_back(entity, epoch); });
    auto const diff = [](bool full, std::uint64_t value) {
        return std::function<rprobe::Diff(Seq)>{[full, value](Seq seq) { return rprobe::Diff{1, 3, seq, full, value}; }};
    };
    BOOST_REQUIRE(outbox->write<rprobe::Diff>(1, 3, diff(false, 10)) == Seq{1});
    BOOST_REQUIRE(outbox->write<rprobe::Diff>(1, 3, diff(false, 11)) == Seq{2}); // the final write (release)
    outbox->release(1);
    // The receiver applied #1, and refuses #2 as a gap (it waited for a full state, say).
    outbox->refused(msg::WriteRefused{1, 3, 2, WriteRefusal::gap, 1, {}});
    BOOST_REQUIRE_EQUAL(wanted.size(), 1u);
    BOOST_TEST(outbox->pending(1) == 0u);
    auto leases = outbox->leases();
    BOOST_REQUIRE_EQUAL(leases.size(), 1u); // still held: its full state is owed
    BOOST_TEST(leases.front().entity == 1u);
    BOOST_TEST(leases.front().last_acked == 1u);
    // The full state (with release again) takes the next seq, never 1.
    auto const full = outbox->write<rprobe::Diff>(1, 3, diff(true, 11));
    BOOST_REQUIRE(full.has_value());
    BOOST_TEST(*full == 3u);
    outbox->acknowledge(msg::DurableAck{{msg::DurableAckEntry{1, 3, 3}}});
    BOOST_TEST(outbox->empty());
    BOOST_TEST(outbox->leases().empty()); // released: it left with its last entry
}

// A write under an older epoch is refused for good: the application is told, the character's writes dropped,
// the others go on.
BOOST_AUTO_TEST_CASE(a_stale_epoch_is_definitive)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 2);
    TestVault vault{db, io};
    vault.set_epoch(1, 2); // character 1 was taken elsewhere
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key), {}, 13};
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    for (int i = 0; i < 3; ++i)
    {
        map.write(1, 1, false, false);
        map.write(2, 1, false, false);
    }
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty(); }, 10s));
    BOOST_REQUIRE_EQUAL(map.dropped.size(), 1u); // told once, though three writes were refused
    BOOST_TEST(map.dropped.front().first == 1u);
    BOOST_TEST((map.dropped.front().second == WriteRefusal::stale_epoch));
    BOOST_TEST(map.outbox->stats().epoch_refusals == 1u);
    BOOST_TEST(vault.memory().at(1).value == 0u);
    BOOST_TEST(vault.memory().at(2).value == map.values[2]);
    BOOST_TEST(map.outbox->pending(1) == 0u);
    // A new lease (a newer epoch) starts again at seq 1.
    auto const fresh = map.outbox->write<rprobe::Diff>(1, 2, [](Seq seq) { return rprobe::Diff{1, 2, seq, false, 9}; });
    BOOST_REQUIRE(fresh.has_value());
    BOOST_TEST(*fresh == 1u);
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty(); }, 10s));
    BOOST_TEST(vault.memory().at(1).value == 9u);
}

// Three trades of 1 on their way: with 2, with 3, with 4. The one with 3 is refused because of 3: that one is lost for 1, and what it
// wrote after it; the one before stands, though nothing says yet that it is written. Undone too, it would be there twice.
BOOST_AUTO_TEST_CASE(what_is_lost_is_told_from_its_first_write)
{
    boost::asio::io_context io;
    auto const outbox = DurableOutbox::create(io.get_executor());
    std::map<Entity, Seq> from;
    outbox->on_full_state([&](Entity entity, Epoch, Seq first) { BOOST_TEST(from.emplace(entity, first).second); });
    std::vector<Entity> dropped;
    outbox->on_dropped([&](Entity entity, Epoch, WriteRefusal, std::string const&) { dropped.push_back(entity); });
    auto const trade = [&](Entity a, Entity b) {
        auto const made = outbox->write_group<rprobe::Trade>({{a, 1}, {b, 1}}, [&](std::span<const Seq> seqs) {
            return rprobe::Trade{{rprobe::TradePart{a, 1, seqs[0], 0}, rprobe::TradePart{b, 1, seqs[1], 0}}};
        });
        BOOST_REQUIRE(made.has_value());
    };
    trade(1, 2);
    trade(1, 3);
    trade(4, 1);
    trade(4, 5);
    outbox->refused(msg::WriteRefused{3, 1, 1, WriteRefusal::not_holder, 0, {}});
    BOOST_TEST((dropped == std::vector<Entity>{3}));
    BOOST_TEST((from == std::map<Entity, Seq>{{1, 2}, {4, 1}, {5, 1}}));
    BOOST_TEST(outbox->pending(1) == 1u);
    BOOST_TEST(outbox->pending(2) == 1u);

    // A refusal that loses the later of its writes first, then an earlier one: from the earlier one.
    from.clear();
    auto const other = DurableOutbox::create(io.get_executor());
    other->on_full_state([&](Entity entity, Epoch, Seq first) { BOOST_TEST(from.emplace(entity, first).second); });
    auto const with = [&](std::vector<Held> held) {
        auto const made = other->write_group<rprobe::Trade>(held, [&](std::span<const Seq> seqs) {
            rprobe::Trade out;
            for (std::size_t i = 0; i < held.size(); ++i)
                out.parts.push_back({held[i].entity, 1, seqs[i], 0});
            return out;
        });
        BOOST_REQUIRE(made.has_value());
    };
    with({{1, 1}, {2, 1}});         // 1#1 2#1
    with({{3, 1}, {2, 1}});         // 3#1 2#2
    with({{3, 1}, {1, 1}, {4, 1}}); // 3#2 1#2 4#1
    with({{4, 1}, {2, 1}});         // 4#2 2#3
    other->refused(msg::WriteRefused{4, 1, 1, WriteRefusal::gap, 0, {}});
    BOOST_TEST((from == std::map<Entity, Seq>{{1, 2}, {2, 3}, {3, 2}, {4, 1}}));
    from.clear();
    other->refused(msg::WriteRefused{3, 1, 1, WriteRefusal::not_holder, 0, {}});
    BOOST_TEST((from == std::map<Entity, Seq>{{2, 2}}));

    // One part of a trade is acked: it was taken. The other is not asked for anything when the first one goes.
    from.clear();
    auto const third = DurableOutbox::create(io.get_executor());
    third->on_full_state([&](Entity entity, Epoch, Seq first) { from.emplace(entity, first); });
    BOOST_REQUIRE(third->write_group<rprobe::Trade>({{1, 1}, {2, 1}}, [](std::span<const Seq> seqs) {
        return rprobe::Trade{{rprobe::TradePart{1, 1, seqs[0], 0}, rprobe::TradePart{2, 1, seqs[1], 0}}};
    }).has_value());
    third->acknowledge(msg::DurableAck{{{2, 1, 1}}});
    third->drop(2);
    BOOST_TEST(from.empty());
    BOOST_TEST(third->empty());
}

// The receiver does not ack (a slow disk): at most W writes in flight, the rest unsent and folded per
// character; memory stays bounded; everything arrives once the acks come.
BOOST_AUTO_TEST_CASE(the_window_bounds_what_is_in_flight_and_folds_the_rest)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 10);
    TestVault vault{db, io};
    vault.hold_acks(true);
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key), {.window = 4}, 14};
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    for (int i = 0; i < 1000; ++i)
        map.write(static_cast<Entity>(1 + i % 10));
    run_for(io, 100ms);
    auto stats = map.outbox->stats();
    BOOST_TEST(stats.in_flight == 4u);
    BOOST_TEST(stats.entries <= 4u + 10u); // W in flight, one unsent entry per character
    BOOST_TEST(stats.folded >= 1000u - 14u);
    BOOST_TEST(stats.written == 14u);
    BOOST_TEST(stats.oldest.has_value());
    vault.hold_acks(false);
    BOOST_REQUIRE(run_until(io, [&] {
        if (!map.outbox->empty())
            vault.hold_acks(false); // acks of the next window
        return map.outbox->empty();
    }, 10s));
    for (auto const& [character, value] : map.values)
        BOOST_TEST(vault.memory().at(character).value == value);
    BOOST_TEST(map.outbox->stats().written == 14u);
}

// The receiver says nothing (it cannot write now) and the link stays up: a character's writes go again by themselves, in order,
// until they are answered; once they are, nothing goes twice.
BOOST_AUTO_TEST_CASE(a_write_without_an_answer_goes_again)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 2);
    TestVault vault{db, io};
    vault.deaf = 7; // the four writes, then three of those that went again
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key), {.resend_after = 100ms, .resend_most = 200ms}, 21};
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    for (int i = 0; i < 3; ++i)
        map.write(1, 1, false, false);
    map.write(2, 1, false, false);
    map.outbox->release(2); // its last write: nothing follows it that would tell of a gap
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty(); }, 10s));
    BOOST_TEST(map.link->connections() == 1u);
    BOOST_TEST(map.dropped.empty());
    BOOST_TEST(vault.memory().at(1).value == map.values[1]);
    BOOST_TEST(vault.memory().at(2).value == map.values[2]);
    check_state(db, map.values);
}

// Answered in time: once is enough, even when the character writes all the time, for longer than an answer may take.
BOOST_AUTO_TEST_CASE(a_write_answered_in_time_goes_once)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 2);
    TestVault vault{db, io};
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key), {.resend_after = 2s, .resend_most = 4s}, 21}; // the answer waits for the disk
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    auto const until = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < until)
    {
        map.write(1, 1, false, false);
        run_for(io, 20ms);
    }
    BOOST_REQUIRE(run_until(io, [&] { return map.outbox->empty(); }, 10s));
    BOOST_TEST(map.outbox->stats().resent == 0u);
    check_state(db, map.values);
}

// It waits for the hour when it would send a write again: not once there is no link any more. A process that stops ends with its last work.
BOOST_AUTO_TEST_CASE(nothing_is_waited_for_without_a_link)
{
    boost::asio::io_context io;
    boost::asio::io_context own; // the map's
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 1);
    TestVault vault{db, io};
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    TestMap map{own, key, server.client_options(key), {.resend_after = 60s, .resend_most = 60s}, 21};
    auto const both = [&](std::function<bool()> const& done) {
        auto const until = std::chrono::steady_clock::now() + 20s;
        while (!done() && std::chrono::steady_clock::now() < until)
        {
            run_for(io, 5ms);
            own.restart();
            own.run_for(5ms);
        }
        return done();
    };
    BOOST_REQUIRE(both([&] { return map.link->connection() != nullptr; }));
    map.write(1);
    BOOST_REQUIRE(both([&] { return map.outbox->empty(); }));
    map.outbox->detach();
    map.link->stop();
    BOOST_TEST(both([&] { return own.stopped(); }), "something still waits");
}

// Contract §3: a keyed action in a character's sequence (an economy action). Its reply is lost once: re-sent with the
// same key, executed once; the character's later difference leaves only after the reply, another character's at once.
BOOST_AUTO_TEST_CASE(a_keyed_action_holds_its_character_and_is_executed_once)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 2);
    TestVault vault{db, io};
    TestServer server{io};
    int replies = 0;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        vault.serve(connection);
        testing::set_send_filter(connection, [&](std::uint16_t opcode) {
            return opcode == raw(rprobe::Spend::opcode) && ++replies == 1; // the first reply is lost
        });
    };
    server.listen();
    auto const key = new_key();
    TestMap map{io, key, server.client_options(key), {.request_timeout = 300ms}, 15};
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    IdempotencyKeys keys;
    std::optional<cm::expected<rprobe::Spent, Error>> outcome;
    auto const spend_key = keys.next();
    auto const seqs = map.outbox->request<rprobe::Spend>(
        {{1, 1}},
        [spend_key](std::span<const Seq> seq) { return rprobe::Spend{spend_key, 1, 1, seq[0], 500}; },
        [&](cm::expected<rprobe::Spent, Error> reply) { outcome = std::move(reply); });
    BOOST_REQUIRE(seqs.has_value());
    map.values[1] = 500;
    map.write(1); // waits for the action's reply
    map.write(2); // leaves at once
    BOOST_REQUIRE(run_until(io, [&] { return outcome.has_value() && map.outbox->empty(); }, 10s));
    BOOST_REQUIRE(outcome->has_value());
    BOOST_TEST((**outcome).result == 0u);
    BOOST_TEST(vault.spends_run == 1u);
    BOOST_TEST(replies >= 2); // more when the disk is slow to answer: asked again, never run again
    BOOST_TEST(map.outbox->stats().resent >= 1u);
    // Arrival order at the receiver: character 2's difference before the action's retry; character 1's after it.
    auto const position = [&](std::uint32_t character, std::uint32_t seq) {
        return std::ranges::find(vault.arrivals, std::pair{character, seq}) - vault.arrivals.begin();
    };
    BOOST_TEST(position(1, 1) < position(2, 1));
    BOOST_TEST(position(1, 2) > position(2, 1));
    BOOST_TEST(vault.memory().at(1).value == 501u);
}

// Contract §3 (campaign of 2026-12-17): a keyed action refused for its numbering (a gap: the difference before it was
// lost) did not take its seq. It never counts as acknowledged: the character's acked seq stays at what the receiver
// applied, the write behind the action is dropped without leaving, and a full state follows at once, as for a refused
// write. (The outbox once acked any final reply: a map trusting its ack took a refused action for applied.)
BOOST_AUTO_TEST_CASE(a_keyed_action_refused_by_a_gap_is_never_acknowledged)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 2);
    TestVault vault{db, io};
    TestServer server{io};
    server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
    server.listen();
    auto const key = new_key();
    int diffs = 0;
    TestMap map{io, key, server.client_options(key), {}, 16};
    map.on_connection = [&](const std::shared_ptr<Connection>& connection) {
        testing::set_send_filter(connection, [&](std::uint16_t opcode) {
            return opcode == raw(rprobe::Diff::opcode) && ++diffs == 1; // the first difference is lost
        });
    };
    BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr; }));
    run_for(io, 30ms);
    map.write(1, 1, false, false); // seq 1, lost
    IdempotencyKeys keys;
    auto const spend_key = keys.next();
    std::optional<cm::expected<rprobe::Spent, Error>> outcome;
    std::optional<OutboxLease> at_reply;
    auto const seqs = map.outbox->request<rprobe::Spend>(
        {{1, 1}}, [spend_key](std::span<const Seq> seq) { return rprobe::Spend{spend_key, 1, 1, seq[0], 500}; },
        [&](cm::expected<rprobe::Spent, Error> reply) {
            outcome = std::move(reply);
            for (auto const& lease : map.outbox->leases())
                if (lease.entity == 1)
                    at_reply = lease;
        });
    BOOST_REQUIRE(seqs.has_value());
    BOOST_TEST(seqs->front() == 2u);
    map.write(1, 1, false, false); // seq 3: waits for the action's reply
    BOOST_REQUIRE(run_until(io, [&] { return outcome.has_value() && map.outbox->empty(); }, 10s));
    BOOST_REQUIRE(outcome->has_value());
    BOOST_TEST((**outcome).result == 1u); // the reply still reaches the application
    BOOST_REQUIRE(at_reply.has_value());
    BOOST_TEST(at_reply->last_acked == 0u); // never acknowledged
    BOOST_TEST(vault.spends_run == 0u);
    BOOST_TEST(map.full_states == 1u);
    auto const stats = map.outbox->stats();
    BOOST_TEST(stats.requests_refused == 1u);
    BOOST_TEST(stats.gaps == 1u);
    // Seq 3 was dropped with the action, never sent: the full state (seq 4) came next.
    BOOST_TEST((std::ranges::find(vault.arrivals, std::pair{1u, 3u}) == vault.arrivals.end()));
    BOOST_TEST((std::ranges::find(vault.arrivals, std::pair{1u, 4u}) != vault.arrivals.end()));
    BOOST_TEST(vault.gaps == 0u);
    BOOST_TEST(vault.memory().at(1).value == map.values[1]);
    BOOST_TEST(vault.memory().at(1).last_seq == 4u);
}

// What the replies the outbox carries say about their seqs: only an applied action, or one refused for a
// precondition after its numbering, takes them.
BOOST_AUTO_TEST_CASE(the_replies_of_economy_actions_and_handovers_say_what_became_of_their_seqs)
{
    using Kind = OutboxVerdict::Kind;
    auto const economy = [](msg::EconomyResult result, std::uint32_t culprit = 0, std::uint32_t last = 0) {
        return msg::outbox_verdict(msg::EconomyReply{result, culprit, last, 0, {}, {}});
    };
    BOOST_TEST((economy(msg::EconomyResult::ok).kind == Kind::took));
    BOOST_TEST((economy(msg::EconomyResult::not_enough_money).kind == Kind::took));
    BOOST_TEST((economy(msg::EconomyResult::invalid).kind == Kind::took)); // a rule of the economy, after the numbering
    BOOST_TEST((economy(msg::EconomyResult::unavailable).kind == Kind::retry));
    auto const gap = economy(msg::EconomyResult::gap, 7, 41);
    BOOST_TEST((gap.kind == Kind::gap));
    BOOST_TEST(gap.entity == 7u);
    BOOST_TEST(gap.last_applied == 41u);
    auto const quarantined = economy(msg::EconomyResult::invalid, 7);
    BOOST_TEST((quarantined.kind == Kind::dropped));
    BOOST_TEST((quarantined.reason == WriteRefusal::invalid));
    BOOST_TEST((economy(msg::EconomyResult::stale_epoch, 7).reason == WriteRefusal::stale_epoch));
    BOOST_TEST((economy(msg::EconomyResult::not_holder, 7).kind == Kind::dropped));

    auto const handover = [](msg::HandoverResult result) {
        return msg::outbox_verdict(msg::HandoverDone{result, 0, 12, {}});
    };
    BOOST_TEST((handover(msg::HandoverResult::done).kind == Kind::took));
    BOOST_TEST((handover(msg::HandoverResult::gap).kind == Kind::gap));
    BOOST_TEST(handover(msg::HandoverResult::gap).last_applied == 12u);
    BOOST_TEST((handover(msg::HandoverResult::not_holder).kind == Kind::dropped));
    BOOST_TEST((handover(msg::HandoverResult::invalid).reason == WriteRefusal::invalid));
    BOOST_TEST((handover(msg::HandoverResult::unavailable).kind == Kind::refused));
    BOOST_TEST((handover(msg::HandoverResult::wrong_realm).kind == Kind::refused));
    BOOST_TEST((handover(msg::HandoverResult::unknown_destination).kind == Kind::refused));
}

BOOST_AUTO_TEST_SUITE_END()

// ---- kill -9 of the receiver ----

#ifndef _WIN32

namespace
{

// The receiver process: a TestVault behind a Listener on 127.0.0.1:<port>; prints its port, then serves for ever.
int run_receiver(int argc, char* argv[])
{
    if (argc != 6)
        return 2;
    std::ifstream pem_file{argv[3]};
    std::stringstream pem;
    pem << pem_file.rdbuf();
    auto key = KeyPair::from_pem(pem.str());
    auto client = Fingerprint::parse(argv[4]);
    if (!key || !client)
        return 3;
    auto tls = make_tls_context(*key);
    if (!tls)
        return 4;
    boost::asio::io_context io;
    auto authority = std::make_shared<MemoryAuthority>();
    authority->pin(*client, PeerRole::map, "map");
    TestVault vault{argv[2], io};
    if (!vault.ok())
        return 5;
    ServerOptions options;
    options.name = "receiver";
    options.role = PeerRole::store;
    options.timing = fast_timing();
    auto const port = static_cast<std::uint16_t>(std::stoul(argv[5]));
    auto listener = Listener::listen(io.get_executor(), *tls, local(port), authority, options,
                                     [&](std::shared_ptr<Connection> connection) { vault.serve(connection); });
    if (!listener)
        return 6;
    std::printf("%u\n", static_cast<unsigned>((*listener)->local_endpoint().port()));
    std::fflush(stdout);
    auto guard = boost::asio::make_work_guard(io);
    io.run();
    return 0;
}

struct Receiver
{
    pid_t pid = -1;
    std::uint16_t port = 0;
};

Receiver start_receiver(const std::filesystem::path& db, const std::filesystem::path& pem,
                        const Fingerprint& client, std::uint16_t port)
{
    auto const exe = cm::paths::executable().string();
    std::vector<std::string> args{exe, "--receiver", db.string(), pem.string(), client.to_string(),
                                  std::to_string(port)};
    std::vector<char*> argv;
    for (auto& arg : args)
        argv.push_back(arg.data());
    argv.push_back(nullptr);
    int fds[2];
    BOOST_REQUIRE(::pipe(fds) == 0);
    auto const pid = ::fork();
    BOOST_REQUIRE(pid >= 0);
    if (pid == 0)
    {
        ::dup2(fds[1], 1);
        ::close(fds[0]);
        ::close(fds[1]);
        ::execv(exe.c_str(), argv.data());
        ::_exit(127);
    }
    ::close(fds[1]);
    std::string line;
    pollfd poll_fd{fds[0], POLLIN, 0};
    while (line.find('\n') == std::string::npos)
    {
        BOOST_REQUIRE_MESSAGE(::poll(&poll_fd, 1, 10'000) == 1, "the receiver did not start");
        char buffer[32];
        auto const n = ::read(fds[0], buffer, sizeof(buffer));
        BOOST_REQUIRE(n > 0);
        line.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(fds[0]); // it prints nothing else
    return Receiver{pid, static_cast<std::uint16_t>(std::stoul(line))};
}

void kill_receiver(Receiver& receiver)
{
    if (receiver.pid <= 0)
        return;
    ::kill(receiver.pid, SIGKILL);
    int status = 0;
    ::waitpid(receiver.pid, &status, 0);
    receiver.pid = -1;
}

} // namespace

BOOST_AUTO_TEST_SUITE(crash)

// The receiving process is killed (-9) right after the sender got an ack, five times, under a stream of writes.
// Every acked write is on disk each time; after each restart the outbox re-sends the rest; at the end the receiver
// holds exactly the sender's state.
BOOST_AUTO_TEST_CASE(kill_9_of_the_receiver_right_after_an_ack_loses_nothing)
{
    Dir dir;
    auto const db = dir.path() / "vault.db";
    TestVault::create(db, 16);
    auto const server_key = new_key();
    auto const pem = dir.path() / "server.pem";
    {
        std::ofstream out{pem};
        out << *server_key.private_pem();
    }
    auto const client_key = new_key();
    auto receiver = start_receiver(db, pem, client_key.fingerprint(), 0);
    auto const port = receiver.port;

    boost::asio::io_context io;
    auto outbox = DurableOutbox::create(io.get_executor(), {.window = 32});
    std::map<std::pair<Entity, Seq>, std::uint64_t> history; // what each seq carried
    std::map<Entity, std::uint64_t> values;
    std::map<Entity, Seq> acked;
    bool kill_armed = false;
    bool killed = false;
    std::size_t acks_seen = 0;
    ClientOptions client;
    client.host = "127.0.0.1";
    client.port = port;
    client.server_key = server_key.fingerprint();
    client.software = "reliability test map";
    client.timing = fast_timing();
    Reconnector::Options reconnect{.client = client, .first_delay = 20ms, .max_delay = 100ms, .seed = 99};
    auto link = Reconnector::create(io.get_executor(), tls_for(client_key), reconnect);
    link->on_connected([&](const std::shared_ptr<Connection>& connection) {
        connection->on<msg::DurableAck>([&](msg::DurableAck ack) {
            outbox->acknowledge(ack);
            for (auto const& entry : ack.entries)
                acked[entry.character] = std::max(acked[entry.character], entry.seq);
            ++acks_seen;
            if (kill_armed) // right after an ack
            {
                kill_receiver(receiver);
                kill_armed = false;
                killed = true;
            }
        });
        connection->on<msg::WriteRefused>([&](msg::WriteRefused refusal) { outbox->refused(refusal); });
        connection->on_writable([&](Priority priority) { outbox->writable(priority); });
        outbox->attach(connection);
        outbox->resume();
    });
    link->on_disconnected([&](const Error&) { outbox->detach(); });
    link->start();

    std::mt19937_64 random{4242};
    auto const write = [&] {
        auto const character = static_cast<Entity>(1 + random() % 16);
        auto const value = ++values[character];
        auto const made = outbox->write<rprobe::Diff>(
            character, 1,
            [&, character, value](Seq seq) {
                history[{character, seq}] = value;
                return rprobe::Diff{character, 1, seq, false, value};
            },
            [&, character, value](rprobe::Diff& unsent) {
                unsent.value = value;
                history[{character, unsent.seq}] = value;
            });
        BOOST_REQUIRE(made.has_value());
    };

    for (int kill = 0; kill < 5; ++kill)
    {
        auto const start = acks_seen;
        BOOST_REQUIRE(run_until(io, [&] {
            if (killed)
                return true;
            for (int i = 0; i < 4; ++i)
                write();
            if (acks_seen > start + 10)
                kill_armed = true;
            return false;
        }, 20s));
        killed = false;
        kill_armed = false;
        // Everything acked is on disk, with the value its seq carried.
        auto const rows = TestVault::read(db);
        for (auto const& [character, seq] : acked)
        {
            auto const& row = rows.at(character);
            BOOST_TEST(row.last_seq >= seq, "character " << character << ": acked up to " << seq << ", on disk "
                                                          << row.last_seq);
            if (row.last_seq > 0)
                BOOST_TEST(row.value == history.at({character, row.last_seq}));
        }
        receiver = start_receiver(db, pem, client_key.fingerprint(), port);
    }
    for (int i = 0; i < 16; ++i) // the last restart has something to receive
        write();
    BOOST_REQUIRE(run_until(io, [&] { return outbox->empty(); }, 20s));
    kill_receiver(receiver);
    check_state(db, values);
    auto const stats = outbox->stats();
    BOOST_TEST_MESSAGE("written " << stats.written << ", acked " << stats.acked << ", re-sent " << stats.resent
                                  << ", reconnections " << link->stats().reconnections);
    BOOST_TEST(link->stats().reconnections >= 5u);
    BOOST_TEST(stats.resent > 0u);
    link->stop();
    run_for(io, 50ms);
}

BOOST_AUTO_TEST_SUITE_END()

#endif

// ---- Keyed requests ----

BOOST_AUTO_TEST_SUITE(keyed)

// A creation whose reply is lost: the client retries with the same key and gets the same id; created once. Every
// request also arrives twice (the copy joins the run, or gets the stored result).
BOOST_AUTO_TEST_CASE(a_keyed_request_whose_reply_is_lost_is_answered_the_same_way_once)
{
    boost::asio::io_context io;
    TestServer server{io};
    KeyedResults<rprobe::Create> results;
    std::uint64_t next_id = 100;
    int executions = 0;
    int replies = 0;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        auto const sender = connection->peer().id;
        connection->on<rprobe::Create>([&, sender](rprobe::Create create, Responder<rprobe::Create> reply) {
            if (results.begin(sender, create.key, std::move(reply)) != KeyStart::run)
                return;
            ++executions;
            auto const id = ++next_id;
            // "After the commit": a little later.
            auto timer = std::make_shared<boost::asio::steady_timer>(io, 20ms);
            timer->async_wait([&, timer, sender, key = create.key, id](const boost::system::error_code&) {
                results.finish(sender, key, rprobe::Created{id});
            });
        });
        testing::set_send_filter(connection, [&](std::uint16_t opcode) {
            return opcode == raw(rprobe::Create::opcode) && ++replies <= 2; // the first answers are lost
        });
    };
    server.listen();
    auto const key = new_key();
    auto client = connect_once(io, tls_for(key), server.client_options(key),
                               [](const std::shared_ptr<Connection>& connection) {
                                   testing::set_duplicate_filter(connection, test_opcode);
                               });
    BOOST_REQUIRE(client.has_value());
    IdempotencyKeys keys;
    std::optional<cm::expected<rprobe::Created, Error>> outcome;
    int calls = 0;
    call_until_final<rprobe::Create>(
        io.get_executor(), [&] { return *client; }, rprobe::Create{keys.next(), "maria"},
        [&](cm::expected<rprobe::Created, Error> result) {
            ++calls;
            outcome = std::move(result);
        },
        {.attempt_timeout = 150ms, .retry_delay = 50ms});
    BOOST_REQUIRE(run_until(io, [&] { return outcome.has_value(); }, 10s));
    run_for(io, 200ms);
    BOOST_REQUIRE(outcome->has_value());
    BOOST_TEST((**outcome).id == 101u);
    BOOST_TEST(executions == 1);
    BOOST_TEST(calls == 1);
    auto const stats = results.stats();
    BOOST_TEST(stats.stored == 1u);
    BOOST_TEST(stats.joined + stats.answered >= 2u);
    (*client)->close();
    run_for(io, 60ms);
}

BOOST_AUTO_TEST_CASE(only_final_results_are_kept)
{
    boost::asio::io_context io;
    TestServer server{io};
    KeyedResults<rprobe::Create> results;
    int executions = 0;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        auto const sender = connection->peer().id;
        connection->on<rprobe::Create>([&, sender](rprobe::Create create, Responder<rprobe::Create> reply) {
            if (results.begin(sender, create.key, std::move(reply)) != KeyStart::run)
                return;
            ++executions;
            if (executions == 1) // busy (a reply the application marks temporary)
                return results.finish(sender, create.key, rprobe::Created{0}, false);
            if (executions == 2) // unavailable: never stored
                return results.finish(sender, create.key, cm::unexpected(Error{Errc::unavailable, "later", 30ms}));
            results.finish(sender, create.key, rprobe::Created{7});
        });
    };
    server.listen();
    auto const key = new_key();
    auto client = connect_once(io, tls_for(key), server.client_options(key));
    BOOST_REQUIRE(client.has_value());
    std::optional<cm::expected<rprobe::Created, Error>> outcome;
    call_until_final<rprobe::Create>(
        io.get_executor(), [&] { return *client; }, rprobe::Create{5, "x"},
        [&](cm::expected<rprobe::Created, Error> result) { outcome = std::move(result); },
        {.retry_delay = 10ms}, [](const rprobe::Created& created) { return created.id != 0; });
    BOOST_REQUIRE(run_until(io, [&] { return outcome.has_value(); }, 5s));
    BOOST_REQUIRE(outcome->has_value());
    BOOST_TEST((**outcome).id == 7u);
    BOOST_TEST(executions == 3);
    // A final error is kept like a reply.
    KeyedResults<rprobe::Create> refusals;
    auto const responder = Responder<rprobe::Create>{std::weak_ptr<Connection>{}, 1};
    BOOST_TEST((refusals.begin(1, 9, responder) == KeyStart::run));
    refusals.finish(1, 9, cm::unexpected(Error{Errc::refused, "name taken"}));
    BOOST_TEST((refusals.begin(1, 9, responder) == KeyStart::answered));
    BOOST_REQUIRE(refusals.find(1, 9).has_value());
    BOOST_TEST((refusals.find(1, 9)->error().code == Errc::refused));
    (*client)->close();
    run_for(io, 60ms);
}

BOOST_AUTO_TEST_CASE(results_are_kept_ten_minutes)
{
    auto now = std::chrono::steady_clock::now();
    KeyedResults<rprobe::Create> results{{.keep = 10min, .max_results = 2, .now = [&] { return now; }}};
    Responder<rprobe::Create> const nobody{std::weak_ptr<Connection>{}, 1};
    for (std::uint64_t key = 1; key <= 3; ++key)
    {
        BOOST_TEST((results.begin(1, key, nobody) == KeyStart::run));
        results.finish(1, key, rprobe::Created{key});
    }
    BOOST_TEST(!results.find(1, 1).has_value()); // the oldest went first (max_results)
    BOOST_TEST(results.stats().evicted == 1u);
    BOOST_TEST((results.begin(1, 2, nobody) == KeyStart::answered));
    now += 9min;
    BOOST_TEST(results.find(1, 3).has_value());
    now += 2min;
    BOOST_TEST(!results.find(1, 3).has_value());
    BOOST_TEST((results.begin(1, 3, nobody) == KeyStart::run));
    results.restore(2, 1, rprobe::Created{1}, 5min);
    now += 6min;
    BOOST_TEST(!results.find(2, 1).has_value()); // kept 10 min from when it was decided
}

BOOST_AUTO_TEST_SUITE_END()

// ---- Commands ----

BOOST_AUTO_TEST_SUITE(commands)

// The receiver of commands, on the client side of a link: executes each command once, acks it, acks a replay again.
struct Kicked
{
    void serve(const std::shared_ptr<Connection>& connection)
    {
        std::weak_ptr<Connection> weak = connection;
        connection->on<rprobe::Kick>([this, weak](rprobe::Kick kick) {
            auto link = weak.lock();
            if (!link)
                return;
            auto const begin = executed.begin(link->peer().id, kick.command_id);
            if (begin.start == CommandStart::done)
            {
                ++acked_again;
                (void)link->notify(begin.ack);
                return;
            }
            if (begin.start == CommandStart::running)
                return;
            accounts.push_back(kick.account);
            msg::CommandAck ack{kick.command_id, CommandResult::done, 0, kick.account, {}};
            executed.finish(link->peer().id, ack);
            (void)link->notify(ack);
        });
    }
    ExecutedCommands executed;
    std::vector<std::uint32_t> accounts;
    int acked_again = 0;
};

// A command lost in a cut is replayed after the reconnection and executed once; a copy of it is acked again.
BOOST_AUTO_TEST_CASE(a_command_lost_in_a_cut_is_replayed_and_executed_once)
{
    boost::asio::io_context io;
    TestServer server{io};
    auto commands = CommandSender::create(io.get_executor(), {.replay_after = 5s}); // the reconnection replays
    std::vector<std::shared_ptr<Connection>> links;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        links.push_back(connection);
        commands->bind(connection->peer().id, connection);
        testing::set_duplicate_filter(connection, test_opcode);
    };
    server.listen();
    FaultProxy proxy{io, local(server.port())};
    auto const key = new_key();
    Kicked relay;
    Reconnector::Options options;
    options.client = server.client_options(key, proxy.port());
    options.first_delay = 20ms;
    options.seed = 5;
    auto link = Reconnector::create(io.get_executor(), tls_for(key), options);
    link->on_connected([&](const std::shared_ptr<Connection>& connection) { relay.serve(connection); });
    link->start();
    BOOST_REQUIRE(run_until(io, [&] { return links.size() == 1 && link->connection() != nullptr; }));
    auto const target = links.front()->peer().id;

    // Lost: the proxy holds it, then the link is cut.
    proxy.freeze(FaultProxy::Direction::to_client, true);
    std::vector<std::optional<msg::CommandAck>> acks;
    auto const id = commands->send(target, rprobe::Kick{0, 12}, [&](std::optional<msg::CommandAck> ack) {
        acks.push_back(ack);
    });
    run_for(io, 50ms);
    BOOST_TEST(relay.accounts.empty());
    proxy.cut_all();
    proxy.freeze(FaultProxy::Direction::to_client, false);
    BOOST_REQUIRE(run_until(io, [&] { return !acks.empty(); }, 10s));
    run_for(io, 100ms);
    BOOST_TEST(links.size() >= 2u);
    BOOST_TEST((relay.accounts == std::vector<std::uint32_t>{12}));
    BOOST_REQUIRE_EQUAL(acks.size(), 1u);
    BOOST_REQUIRE(acks.front().has_value());
    BOOST_TEST(acks.front()->command_id == id);
    BOOST_TEST(acks.front()->value == 12u);
    BOOST_TEST(relay.acked_again >= 1); // the copy
    auto const stats = commands->stats();
    BOOST_TEST(stats.replayed >= 1u);
    BOOST_TEST(stats.stale_acks >= 1u);
    BOOST_TEST(commands->pending() == 0u);
    commands->stop();
    link->stop();
    run_for(io, 60ms);
}

// Without an ack in time (the receiver lost it without a cut), the command is replayed; the receiver's confirmed
// death drops what is pending.
BOOST_AUTO_TEST_CASE(a_command_is_replayed_until_acked_and_dropped_at_the_receivers_death)
{
    boost::asio::io_context io;
    TestServer server{io};
    auto commands = CommandSender::create(io.get_executor(), {.replay_after = 50ms});
    std::shared_ptr<Connection> accepted;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        accepted = connection;
        commands->bind(connection->peer().id, connection);
        int sent = 0;
        testing::set_send_filter(connection, [sent](std::uint16_t opcode) mutable {
            return opcode == raw(rprobe::Kick::opcode) && ++sent <= 2; // two sends lost
        });
    };
    server.listen();
    auto const key = new_key();
    Kicked relay;
    auto client = connect_once(io, tls_for(key), server.client_options(key),
                               [&](const std::shared_ptr<Connection>& connection) { relay.serve(connection); });
    BOOST_REQUIRE(client.has_value());
    BOOST_REQUIRE(run_until(io, [&] { return accepted != nullptr; }));
    int acked = 0;
    commands->send(accepted->peer().id, rprobe::Kick{0, 3}, [&](std::optional<msg::CommandAck> ack) {
        acked += ack ? 1 : 0;
    });
    BOOST_REQUIRE(run_until(io, [&] { return acked == 1; }, 5s));
    BOOST_TEST(relay.accounts.size() == 1u);
    BOOST_TEST(commands->stats().replayed >= 2u);

    // A target that never comes back: its death is confirmed.
    std::optional<std::optional<msg::CommandAck>> last;
    commands->send(999, rprobe::Kick{0, 4}, [&](std::optional<msg::CommandAck> ack) { last = ack; });
    BOOST_TEST(commands->pending(999) == 1u);
    commands->dead(999);
    BOOST_REQUIRE(last.has_value());
    BOOST_TEST(!last->has_value());
    BOOST_TEST(commands->pending() == 0u);
    commands->stop();
    (*client)->close();
    run_for(io, 60ms);
}

// A ban and its kick in one transaction; the sender restarts before sending it (its memory is lost);
// the kick is read back from the box and goes out; acked, it leaves the box.
BOOST_AUTO_TEST_CASE(a_command_stored_with_its_cause_goes_out_after_a_restart)
{
    boost::asio::io_context io;
    Dir dir;
    auto const db = dir.path() / "login.db";
    {
        auto made = cm::store::Database::open(db);
        BOOST_REQUIRE(made.has_value());
        cm::store::Model const model{.tables = {cm::store::counter_table(), cm::store::PendingCommands::table(),
                                                cm::store::table("ban", {cm::store::integer("account").primary_key()})},
                                     .indexes = {cm::store::PendingCommands::index()}};
        BOOST_REQUIRE(made->execute_script(cm::store::create_sql(cm::store::Engine::sqlite, model)).has_value());
    }
    TestServer server{io};
    std::shared_ptr<Connection> relay_link;
    server.on_accept = [&](std::shared_ptr<Connection> connection) { relay_link = connection; };
    server.listen();
    auto const key = new_key();
    Kicked relay;
    auto client = connect_once(io, tls_for(key), server.client_options(key),
                               [&](const std::shared_ptr<Connection>& connection) { relay.serve(connection); });
    BOOST_REQUIRE(client.has_value());
    BOOST_REQUIRE(run_until(io, [&] { return relay_link != nullptr; }));
    auto const target = relay_link->peer().id;

    // The ban and its command, one job; the program dies before sending it.
    {
        auto writer = cm::store::Writer::open(db);
        BOOST_REQUIRE(writer.has_value());
        auto const payload = *encode(rprobe::Kick{0, 12});
        cm::store::Job job;
        job.body = [payload, target](cm::store::Database& data) -> cm::expected<void, cm::store::Error> {
            if (auto banned = data.exec("INSERT INTO ban (account) VALUES (12)"); !banned)
                return cm::unexpected(banned.error());
            return cm::store::PendingCommands::add_counted(data, target, raw(rprobe::Kick::opcode), payload, 1).transform(
                [](std::uint64_t) {});
        };
        BOOST_REQUIRE((*writer)->wait_committed((*writer)->post(std::move(job)), 5s));
        (*writer)->stop();
    }

    // The restart: the box is read back and replayed.
    auto writer = cm::store::Writer::open(db);
    BOOST_REQUIRE(writer.has_value());
    auto commands = CommandSender::create(io.get_executor());
    commands->bind(target, relay_link);
    {
        auto data = cm::store::Database::open(db, {.create = false, .read_only = true});
        BOOST_REQUIRE(data.has_value());
        auto const rows = cm::store::PendingCommands::load(*data);
        BOOST_REQUIRE(rows.has_value());
        BOOST_REQUIRE_EQUAL(rows->size(), 1u);
        for (auto const& row : *rows)
            BOOST_TEST(resend_stored<rprobe::Kick>(*commands, row.target, row.id, row.opcode, row.payload,
                                                   [&, id = row.id](std::optional<msg::CommandAck> ack) {
                                                       if (ack)
                                                           cm::store::PendingCommands::post_remove(**writer, id);
                                                   }));
        BOOST_TEST(!resend_stored<rprobe::Kick>(*commands, target, 77, 0xF0FF, rows->front().payload));
    }
    BOOST_REQUIRE(run_until(io, [&] { return relay.accounts.size() == 1 && commands->pending() == 0; }, 5s));
    BOOST_TEST(relay.accounts.front() == 12u);
    BOOST_REQUIRE((*writer)->wait_committed((*writer)->stats().posted, 5s));
    (*writer)->stop();
    auto data = cm::store::Database::open(db, {.create = false, .read_only = true});
    BOOST_REQUIRE(data.has_value());
    BOOST_TEST(cm::store::PendingCommands::load(*data)->empty());
    commands->stop();
    (*client)->close();
    run_for(io, 60ms);
}

BOOST_AUTO_TEST_SUITE_END()

// ---- The drain ----

BOOST_AUTO_TEST_SUITE(drain)

// The service drains: the map's outbox empties (acks delayed 150 ms), the map answers, the service may restart.
// Then the same with acks that never come: the map answers at its own timeout.
BOOST_AUTO_TEST_CASE(a_drain_waits_for_the_acks_then_the_peer_answers)
{
    for (bool const acks_come : {true, false})
    {
        boost::asio::io_context io;
        Dir dir;
        auto const db = dir.path() / "vault.db";
        TestVault::create(db, 4);
        TestVault vault{db, io};
        vault.hold_acks(true);
        TestServer server{io};
        server.on_accept = [&](std::shared_ptr<Connection> connection) { vault.serve(connection); };
        server.listen();
        auto const key = new_key();
        std::optional<bool> answered;
        TestMap map{io, key, server.client_options(key), {}, 16};
        map.on_connection = [&](const std::shared_ptr<Connection>& connection) {
            answer_drains(connection, {drain_source(map.outbox)}, acks_come ? 5s : 200ms,
                          [&](bool drained) { answered = drained; });
        };
        BOOST_REQUIRE(run_until(io, [&] { return map.link->connection() != nullptr && !server.accepted.empty(); }));
        for (Entity character = 1; character <= 4; ++character)
            map.write(character);
        run_for(io, 50ms);
        BOOST_TEST(!map.outbox->empty());

        std::optional<std::size_t> not_drained;
        auto const start = std::chrono::steady_clock::now();
        drain_peers(io.get_executor(), server.accepted, 3s, [&](std::size_t left) { not_drained = left; });
        BOOST_REQUIRE(run_until(io, [&] { return server.accepted.front()->draining(); }));
        if (acks_come)
        {
            run_for(io, 150ms);
            BOOST_TEST(!not_drained.has_value()); // still waiting for the map
            vault.hold_acks(false);
        }
        BOOST_REQUIRE(run_until(io, [&] { return not_drained.has_value(); }, 5s));
        auto const took = std::chrono::steady_clock::now() - start;
        BOOST_TEST(*not_drained == 0u);
        BOOST_REQUIRE(answered.has_value());
        BOOST_TEST(*answered == acks_come);
        BOOST_TEST(map.outbox->empty() == acks_come);
        BOOST_TEST(took < 2s);
        BOOST_TEST(map.link->connection()->peer_draining());
        // The service restarts: Goodbye{restart}.
        server.accepted.front()->goodbye(GoodbyeReason::restart);
        run_for(io, 50ms);
    }
}

BOOST_AUTO_TEST_SUITE_END()

// ---- The receiver checks priorities ----

BOOST_AUTO_TEST_SUITE(priorities)

BOOST_AUTO_TEST_CASE(a_message_at_the_wrong_priority_is_refused)
{
    boost::asio::io_context io;
    TestServer server{io};
    std::size_t diffs = 0;
    std::optional<Error> server_closed;
    server.on_accept = [&](std::shared_ptr<Connection> connection) {
        connection->on<rprobe::Diff>([&](rprobe::Diff) { ++diffs; });
        connection->on<rprobe::Create>([weak = std::weak_ptr<Connection>{connection}](
                                           rprobe::Create create, Responder<rprobe::Create> reply) {
            if (create.name == "wrong reply") // answers at P0: the reply of a P1 request
            {
                (void)Responder<rprobe::CreateAtP0>{weak, reply.request_id()}.reply(rprobe::Created{1});
                return;
            }
            (void)reply.reply(rprobe::Created{2});
        });
        connection->on_close([&](const Error& error) { server_closed = error; });
    };
    server.listen();
    auto const key = new_key();
    std::optional<Error> client_closed;
    auto client = connect_once(io, tls_for(key), server.client_options(key),
                               [&](const std::shared_ptr<Connection>& connection) {
                                   connection->on_close([&](const Error& error) { client_closed = error; });
                               });
    BOOST_REQUIRE(client.has_value());
    auto const link = *client;

    // A request at the wrong priority: an error reply `protocol`; the link stays.
    std::optional<cm::expected<rprobe::Created, Error>> wrong;
    link->request(rprobe::CreateAtP0{rprobe::Create{1, "x"}}, [&](cm::expected<rprobe::Created, Error> reply) {
        wrong = std::move(reply);
    });
    BOOST_REQUIRE(run_until(io, [&] { return wrong.has_value(); }));
    BOOST_REQUIRE(!wrong->has_value());
    BOOST_TEST((wrong->error().code == Errc::protocol));
    BOOST_TEST(wrong->error().message.find("P0") != std::string::npos);

    // A reply at another priority than its request's: `protocol` for the requester.
    std::optional<cm::expected<rprobe::Created, Error>> reply;
    link->request(rprobe::Create{2, "wrong reply"}, [&](cm::expected<rprobe::Created, Error> r) { reply = r; });
    BOOST_REQUIRE(run_until(io, [&] { return reply.has_value(); }));
    BOOST_REQUIRE(!reply->has_value());
    BOOST_TEST((reply->error().code == Errc::protocol));

    // The right ones pass.
    std::optional<cm::expected<rprobe::Created, Error>> right;
    link->request(rprobe::Create{3, "y"}, [&](cm::expected<rprobe::Created, Error> r) { right = r; });
    BOOST_REQUIRE(run_until(io, [&] { return right.has_value(); }));
    BOOST_TEST(right->has_value());
    BOOST_REQUIRE(link->notify(rprobe::Diff{1, 1, 1, false, 1}).has_value());
    BOOST_REQUIRE(run_until(io, [&] { return diffs == 1; }));
    BOOST_TEST(link->is_open());

    // A notification at the wrong priority: Error{protocol}, the link is closed.
    BOOST_REQUIRE(link->notify(rprobe::DiffAtP0{rprobe::Diff{1, 1, 2, false, 2}}).has_value());
    BOOST_REQUIRE(run_until(io, [&] { return client_closed.has_value() && server_closed.has_value(); }));
    BOOST_TEST((client_closed->code == Errc::protocol));
    BOOST_TEST(diffs == 1u);
}

BOOST_AUTO_TEST_SUITE_END()

int main(int argc, char* argv[])
{
#ifndef _WIN32
    if (argc >= 2 && std::string_view{argv[1]} == "--receiver")
        return run_receiver(argc, argv);
#endif
    return boost::unit_test::unit_test_main([](int, char**) -> boost::unit_test::test_suite* { return nullptr; }, argc, argv);
}
