// SPDX-License-Identifier: MIT
// What the reliability tests share: test messages (0xF01x: tests only) shaped like the real ones (a difference with
// absolute values, a trade, a keyed action in a character's sequence, a keyed creation, a command), and TestVault, a
// small receiver on lib/store's Writer that keeps (epoch, last seq, value) per character in the character's row, in
// the same transaction, the way the store does.
#pragma once

#include "Support.h"

#include <cm/bytes/Function.h>
#include <cm/link/Command.h>
#include <cm/link/DurableInbox.h>
#include <cm/link/DurableOutbox.h>
#include <cm/link/Idempotent.h>
#include <cm/store/Database.h>
#include <cm/store/Writer.h>

#include <boost/asio/post.hpp>

#include <filesystem>
#include <map>
#include <memory>

namespace cm::link::test
{

namespace rprobe
{

// A difference: the absolute value of a character's counter, numbered.
struct Diff
{
    static constexpr Opcode opcode{0xF010};
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::uint32_t character = 1;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    bool full_state = false;
    std::uint64_t value = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.boolean(self.full_state);
        io.u64(self.value);
    }
    bool operator==(const Diff&) const = default;
};

struct TradePart
{
    std::uint32_t character = 1;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    std::uint64_t value = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.u64(self.value);
    }
    bool operator==(const TradePart&) const = default;
};

// Several characters, one transaction.
struct Trade
{
    static constexpr Opcode opcode{0xF011};
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::vector<TradePart> parts;

    static void fields(auto& self, auto& io) { io.list(self.parts, 8); }
    bool operator==(const Trade&) const = default;
};

struct Created
{
    std::uint64_t id = 0;

    static void fields(auto& self, auto& io) { io.u64(self.id); }
    bool operator==(const Created&) const = default;
};

// A keyed creation (an account): answered with the id it got.
struct Create
{
    static constexpr Opcode opcode{0xF012};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = Created;

    std::uint64_t key = 0;
    std::string name;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key);
        io.string(self.name, limits::name);
    }
    bool operator==(const Create&) const = default;
};

struct Spent
{
    std::uint8_t result = 0; // 0 ok, 1 gap, 2 stale epoch, 3 not committed
    std::uint32_t last_applied = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.result);
        io.u32(self.last_applied);
    }
    bool operator==(const Spent&) const = default;
};

// What became of the action's seq (DurableOutbox::request): only `ok` took it.
inline OutboxVerdict outbox_verdict(const Spent& spent)
{
    switch (spent.result)
    {
    case 0: return OutboxVerdict::took();
    case 1: return OutboxVerdict::gap(0, spent.last_applied);
    case 2: return OutboxVerdict::dropped(0, WriteRefusal::stale_epoch);
    default: return OutboxVerdict::refused(); // not committed
    }
}

// A keyed action in a character's sequence (an economy action): sets the value, answered after the commit.
struct Spend
{
    static constexpr Opcode opcode{0xF013};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = Spent;

    std::uint64_t key = 0;
    std::uint32_t character = 1;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    std::uint64_t value = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.u64(self.value);
    }
    bool operator==(const Spend&) const = default;
};

// A command.
struct Kick
{
    static constexpr Opcode opcode{0xF014};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint32_t account = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u32(self.account);
    }
    bool operator==(const Kick&) const = default;
};

// Priority probes: the opcodes of Diff and Create, sent at P0 (a peer built from another lib/link).
struct DiffAtP0
{
    static constexpr Opcode opcode{0xF010};
    static constexpr MessageClass message_class = MessageClass::command;

    Diff diff;

    static void fields(auto& self, auto& io) { Diff::fields(self.diff, io); }
    bool operator==(const DiffAtP0&) const = default;
};

struct CreateAtP0
{
    static constexpr Opcode opcode{0xF012};
    static constexpr MessageClass message_class = MessageClass::command;
    using Reply = Created;

    Create create;

    static void fields(auto& self, auto& io) { Create::fields(self.create, io); }
    bool operator==(const CreateAtP0&) const = default;
};

} // namespace rprobe

// A receiver of numbered writes on lib/store: table entity(id, epoch, last_seq, value); the state in memory runs ahead
// of the disk by the jobs not committed, like the store's. Single-threaded: everything runs on `io`'s thread.
class TestVault
{
public:
    struct Row
    {
        std::uint64_t epoch = 1;
        std::uint32_t last_seq = 0;
        std::uint64_t value = 0;
        bool operator==(const Row&) const = default;
    };

    // A new database with `characters` rows (1..characters) under `epoch`.
    static void create(const std::filesystem::path& path, std::uint32_t characters, std::uint64_t epoch = 1)
    {
        auto db = cm::store::Database::open(path);
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE(db->execute_script("CREATE TABLE entity (id INTEGER PRIMARY KEY, epoch INTEGER NOT NULL, "
                                         "last_seq INTEGER NOT NULL, value INTEGER NOT NULL) STRICT")
                          .has_value());
        for (std::uint32_t id = 1; id <= characters; ++id)
            BOOST_REQUIRE(db->exec("INSERT INTO entity (id, epoch, last_seq, value) VALUES (?1, ?2, 0, 0)", id,
                                   static_cast<std::int64_t>(epoch))
                              .has_value());
    }

    static std::map<std::uint32_t, Row> read(const std::filesystem::path& path)
    {
        std::map<std::uint32_t, Row> rows;
        auto db = cm::store::Database::open(path, {.create = false});
        if (!db)
            return rows;
        auto statement = db->query("SELECT id, epoch, last_seq, value FROM entity");
        if (!statement)
            return rows;
        while (true)
        {
            auto const row = statement->next();
            if (!row || !*row)
                break;
            rows[static_cast<std::uint32_t>(statement->int64(0))] =
                Row{static_cast<std::uint64_t>(statement->int64(1)), static_cast<std::uint32_t>(statement->int64(2)),
                    static_cast<std::uint64_t>(statement->int64(3))};
        }
        return rows;
    }

    TestVault(const std::filesystem::path& path, boost::asio::io_context& io, cm::store::WriterOptions options = {})
        : m_io(io), m_rows(read(path)),
          m_acks([this](std::uint64_t sender, msg::DurableAck ack) { send_ack(sender, std::move(ack)); },
                 [this](cm::move_only_function<void()> call) { post(std::move(call)); })
    {
        auto writer = cm::store::Writer::open(path, options);
        if (writer)
            m_writer = std::move(*writer);
    }

    ~TestVault()
    {
        if (m_writer)
            m_writer->stop();
        m_alive.reset();
    }

    TestVault(const TestVault&) = delete;
    TestVault& operator=(const TestVault&) = delete;

    [[nodiscard]] bool ok() const { return m_writer != nullptr; }

    void serve(const std::shared_ptr<Connection>& connection)
    {
        auto const sender = connection->peer().id;
        m_links[sender] = connection;
        std::weak_ptr<bool> alive = m_alive;
        connection->on<rprobe::Diff>([this, sender, alive](rprobe::Diff diff) {
            if (!alive.expired())
                on_diff(sender, diff);
        });
        connection->on<rprobe::Trade>([this, sender, alive](rprobe::Trade trade) {
            if (!alive.expired())
                on_trade(sender, trade);
        });
        connection->on<rprobe::Spend>([this, sender, alive](rprobe::Spend spend, Responder<rprobe::Spend> reply) {
            if (!alive.expired())
                on_spend(sender, spend, std::move(reply));
        });
    }

    // Acks wait while held (a slow disk seen from the sender).
    void hold_acks(bool held)
    {
        m_hold = held;
        if (held)
            return;
        auto waiting = std::move(m_held);
        m_held.clear();
        for (auto& [sender, ack] : waiting)
            send_ack(sender, std::move(ack));
    }

    std::map<std::uint32_t, Row> const& memory() const { return m_rows; }
    // A new lease elsewhere: the epoch moves on and the numbering starts again, in memory and on disk.
    void set_epoch(std::uint32_t character, std::uint64_t epoch)
    {
        m_rows[character].epoch = epoch;
        m_rows[character].last_seq = 0;
        Job job;
        job.body = [character, epoch](Db& db) -> cm::expected<void, StoreError> {
            return db.exec("UPDATE entity SET epoch = ?1, last_seq = 0 WHERE id = ?2",
                           static_cast<std::int64_t>(epoch), character)
                .transform([](int) {});
        };
        (void)m_writer->post(std::move(job));
    }

    std::uint64_t applied = 0;
    std::uint64_t duplicates = 0;
    std::uint64_t gaps = 0;
    std::uint64_t refused = 0;
    std::uint64_t spends_run = 0;
    std::uint64_t acks_sent = 0;
    std::size_t deaf = 0; // this many differences get no answer: what cannot be written now
    std::vector<std::pair<std::uint32_t, std::uint32_t>> arrivals; // (character, seq) of Diff and Spend, in order

private:
    using Job = cm::store::Job;
    using Db = cm::store::Database;
    using StoreError = cm::store::Error;

    // Callbacks that reach the io after the vault is gone are dropped.
    void post(cm::move_only_function<void()> call)
    {
        auto shared = std::make_shared<cm::move_only_function<void()>>(std::move(call));
        boost::asio::post(m_io, [shared, alive = std::weak_ptr<bool>{m_alive}] {
            if (!alive.expired())
                (*shared)();
        });
    }

    cm::store::Executor executor()
    {
        return [this](cm::move_only_function<void()> call) { post(std::move(call)); };
    }

    void send_ack(std::uint64_t sender, msg::DurableAck ack)
    {
        if (m_hold)
        {
            m_held.emplace_back(sender, std::move(ack));
            return;
        }
        if (auto link = m_links[sender].lock())
            if (link->notify(ack))
                ++acks_sent;
    }

    void refuse(std::uint64_t sender, std::uint32_t character, std::uint64_t epoch, std::uint32_t seq,
                WriteRefusal reason, std::uint32_t last)
    {
        ++refused;
        if (auto link = m_links[sender].lock())
            (void)link->notify(msg::WriteRefused{character, epoch, seq, reason, last, "test"});
    }

    // A job that sets rows, guarded by their previous seq, then acks.
    void apply(std::uint64_t sender, std::vector<rprobe::TradePart> parts, std::vector<std::uint32_t> previous,
               cm::move_only_function<void(bool)> then = {})
    {
        Job job;
        job.body = [parts, previous](Db& db) -> cm::expected<void, StoreError> {
            for (std::size_t i = 0; i < parts.size(); ++i)
            {
                auto const changed = db.exec(
                    "UPDATE entity SET last_seq = ?1, value = ?2 WHERE id = ?3 AND epoch = ?4 AND last_seq = ?5",
                    parts[i].seq, static_cast<std::int64_t>(parts[i].value), parts[i].character,
                    static_cast<std::int64_t>(parts[i].epoch), previous[i]);
                if (!changed)
                    return cm::unexpected(changed.error());
                if (*changed != 1)
                    return cm::unexpected(StoreError{cm::store::ErrorKind::constraint, 0, "the guard failed"});
            }
            return {};
        };
        job.done = [this, sender, parts, then = std::move(then)](cm::store::JobResult result) mutable {
            if (result.status)
                for (auto const& part : parts)
                    m_acks.add(sender, Numbered{part.character, part.epoch, part.seq});
            if (then)
                then(result.status.has_value());
        };
        job.executor = executor();
        job.bytes = 64;
        (void)m_writer->post(std::move(job));
    }

    // Acked again once what applied them is durable: a job posted now commits after it.
    void ack_again(std::uint64_t sender, std::vector<Numbered> writes)
    {
        Job job;
        job.body = [](Db&) -> cm::expected<void, StoreError> { return {}; };
        job.done = [this, sender, writes](cm::store::JobResult result) {
            if (result.status)
                for (auto const& write : writes)
                    m_acks.add(sender, write);
        };
        job.executor = executor();
        (void)m_writer->post(std::move(job));
    }

    void on_diff(std::uint64_t sender, const rprobe::Diff& diff)
    {
        arrivals.emplace_back(diff.character, diff.seq);
        if (deaf != 0)
        {
            --deaf;
            return;
        }
        auto& row = m_rows[diff.character];
        switch (classify(DurableMark{row.epoch, row.last_seq}, diff.epoch, diff.seq, diff.full_state))
        {
        case WriteVerdict::apply:
        {
            auto const previous = row.last_seq;
            row.last_seq = diff.seq;
            row.value = diff.value;
            ++applied;
            apply(sender, {rprobe::TradePart{diff.character, diff.epoch, diff.seq, diff.value}}, {previous});
            break;
        }
        case WriteVerdict::duplicate:
            ++duplicates;
            ack_again(sender, {Numbered{diff.character, diff.epoch, diff.seq}});
            break;
        case WriteVerdict::gap:
            ++gaps;
            refuse(sender, diff.character, diff.epoch, diff.seq, WriteRefusal::gap, row.last_seq);
            break;
        case WriteVerdict::stale_epoch:
            refuse(sender, diff.character, diff.epoch, diff.seq, WriteRefusal::stale_epoch, 0);
            break;
        case WriteVerdict::newer_epoch: break;
        case WriteVerdict::invalid:
            refuse(sender, diff.character, diff.epoch, diff.seq, WriteRefusal::invalid, 0);
            break;
        }
    }

    void on_trade(std::uint64_t sender, const rprobe::Trade& trade)
    {
        std::vector<DurableMark> known;
        std::vector<Numbered> writes;
        for (auto const& part : trade.parts)
        {
            auto const& row = m_rows[part.character];
            known.push_back(DurableMark{row.epoch, row.last_seq});
            writes.push_back(Numbered{part.character, part.epoch, part.seq});
        }
        auto const verdict = classify_group(known, writes);
        switch (verdict.verdict)
        {
        case WriteVerdict::apply:
        {
            std::vector<std::uint32_t> previous;
            for (auto const& part : trade.parts)
            {
                auto& row = m_rows[part.character];
                previous.push_back(row.last_seq);
                row.last_seq = part.seq;
                row.value = part.value;
            }
            ++applied;
            apply(sender, trade.parts, previous);
            break;
        }
        case WriteVerdict::duplicate:
            ++duplicates;
            ack_again(sender, writes);
            break;
        case WriteVerdict::newer_epoch: break;
        default:
        {
            auto const& part = trade.parts[verdict.index];
            auto const reason = verdict.verdict == WriteVerdict::gap           ? WriteRefusal::gap
                                : verdict.verdict == WriteVerdict::stale_epoch ? WriteRefusal::stale_epoch
                                                                               : WriteRefusal::invalid;
            if (reason == WriteRefusal::gap)
                ++gaps;
            refuse(sender, part.character, part.epoch, part.seq, reason, m_rows[part.character].last_seq);
        }
        }
    }

    void on_spend(std::uint64_t sender, const rprobe::Spend& spend, Responder<rprobe::Spend> reply)
    {
        if (m_spends.begin(sender, spend.key, std::move(reply)) != KeyStart::run)
            return;
        arrivals.emplace_back(spend.character, spend.seq);
        auto& row = m_rows[spend.character];
        auto const finish = [this, sender, key = spend.key](rprobe::Spent spent) {
            m_spends.finish(sender, key, spent);
        };
        switch (classify(DurableMark{row.epoch, row.last_seq}, spend.epoch, spend.seq))
        {
        case WriteVerdict::apply:
        {
            ++spends_run;
            auto const previous = row.last_seq;
            row.last_seq = spend.seq;
            row.value = spend.value;
            apply(sender, {rprobe::TradePart{spend.character, spend.epoch, spend.seq, spend.value}}, {previous},
                  [finish, seq = spend.seq](bool committed) {
                      finish(rprobe::Spent{committed ? std::uint8_t{0} : std::uint8_t{3}, seq});
                  });
            break;
        }
        case WriteVerdict::duplicate: finish(rprobe::Spent{0, row.last_seq}); break;
        case WriteVerdict::gap: finish(rprobe::Spent{1, row.last_seq}); break;
        default: finish(rprobe::Spent{2, 0}); break;
        }
    }

    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    boost::asio::io_context& m_io;
    std::unique_ptr<cm::store::Writer> m_writer;
    std::map<std::uint32_t, Row> m_rows;
    std::map<std::uint64_t, std::weak_ptr<Connection>> m_links;
    DurableAckBatcher m_acks;
    KeyedResults<rprobe::Spend> m_spends;
    bool m_hold = false;
    std::vector<std::pair<std::uint64_t, msg::DurableAck>> m_held;
};

} // namespace cm::link::test
