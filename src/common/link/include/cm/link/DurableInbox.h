// SPDX-License-Identifier: MIT
// The receiver's side of numbered durable writes: helpers for a service
// (the store) that keeps, for each entity, its epoch and the last seq it applied **in the entity's own row**, written
// in the same transaction as the data. The library keeps no state of its own here: the application's row is the
// truth, so a restart loses nothing.
//
//     // A CharacterWrite arrives from map process `sender` (on the logic thread, against the state in memory, which
//     // runs ahead of the disk by the jobs not yet committed):
//     switch (classify(DurableMark{row.epoch, row.last_seq}, write.epoch, write.seq, write.full_state))
//     {
//     case WriteVerdict::apply:        // the holder check (not_holder) and the content check (invalid) are the
//         row.last_seq = write.seq;    // application's; then a writer job: data + "last_seq = seq" in one
//         writer.post({.body = ..., .done = [=](JobResult r) { if (r.status) acks.add(sender, {guid, epoch, seq}); }});
//         break;
//     case WriteVerdict::duplicate:    // ack again, once what applied it is durable (a job posted now commits after
//         ...acks.add(sender, ...)     // it), never apply twice
//     case WriteVerdict::gap:          // WriteRefused{gap, last_applied = row.last_seq}: the map sends a full state
//     case WriteVerdict::stale_epoch:  // WriteRefused{stale_epoch}: definitive
//     case WriteVerdict::newer_epoch:  // the state announcing that epoch is on its way: apply nothing, ack nothing
//     case WriteVerdict::invalid:      // seq 0: WriteRefused{invalid}
//     }
//
//     // The acks: a DurableAckBatcher gathers them per sender (cumulative per entity and epoch) and sends one
//     // DurableAck per sender when the logic thread gets to its flush, posted when the first ack of a burst arrived:
//     DurableAckBatcher acks{[&](std::uint64_t sender, msg::DurableAck ack) { links[sender]->notify(ack); },
//                            logic_executor};
//
// A write about several entities (CharacterWrites: a trade) is one transaction: classify_group() gives one verdict
// for the whole message.
#pragma once

#include <cm/bytes/Function.h>
#include <cm/link/Durable.h>
#include <cm/link/msg/Control.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::link
{

// What the receiver keeps for an entity, in the entity's row.
struct DurableMark
{
    Epoch epoch = 0;      // the epoch of the current lease
    Seq last_applied = 0; // the last seq applied under it (0 after a grant)

    bool operator==(const DurableMark&) const = default;
};

enum class WriteVerdict : std::uint8_t
{
    apply,        // seq = last + 1 (a full state: any seq above last): apply, ack after the commit
    duplicate,    // seq <= last: apply nothing, ack again once the commit that applied it is durable
    gap,          // seq > last + 1, not a full state: WriteRefused{gap, last_applied}
    stale_epoch,  // an epoch older than the current one: WriteRefused{stale_epoch} (definitive)
    newer_epoch,  // an epoch newer than known: the state announcing it is on its way; apply nothing, ack nothing
    invalid,      // seq 0; or a group partly applied (impossible from a correct sender): WriteRefused{invalid}
};

[[nodiscard]] std::string_view to_string(WriteVerdict verdict) noexcept;

// The verdict on one numbered write. `full_state`: the write carries the entity's whole state (the answer to a gap).
[[nodiscard]] WriteVerdict classify(DurableMark known, Epoch epoch, Seq seq, bool full_state = false) noexcept;

// The mark after applying `seq` (the application writes it in the same transaction as the data).
[[nodiscard]] constexpr DurableMark applied(DurableMark known, Seq seq) noexcept
{
    return DurableMark{known.epoch, seq};
}

// The verdict on a write about several entities, one transaction: `apply` only if every part applies; `duplicate`
// only if every part is a duplicate; otherwise the first part that is neither (`index`), or `invalid` for a mix of
// applied and duplicate parts. `known[i]` is the mark of `writes[i].entity`; `full_state` may be empty (none).
struct GroupVerdict
{
    WriteVerdict verdict = WriteVerdict::apply;
    std::size_t index = 0; // the part the verdict is about (gap, stale_epoch, newer_epoch, invalid)
};

[[nodiscard]] GroupVerdict classify_group(std::span<const DurableMark> known, std::span<const Numbered> writes,
                                          std::span<const bool> full_state = {}) noexcept;

// Gathers the durable acks of a receiver per sender: cumulative per (entity, epoch), the highest seq wins. Thread
// safe. With a `post` function, the first add() of a burst posts one flush(): the acks of one commit, whose callbacks
// the writer hands out together, leave as one DurableAck per sender (a commit's acks may still be split, or merged
// with the next commit's, when the logic thread interleaves: each entry is cumulative, so either is harmless).
// Without it, the application calls flush() itself. A DurableAck carries at most limits::durable_acks entries; more
// are split into several messages.
class DurableAckBatcher
{
public:
    using Send = std::function<void(std::uint64_t sender, msg::DurableAck ack)>;
    using Post = std::function<void(cm::move_only_function<void()>)>; // the same signature as store::Executor

    explicit DurableAckBatcher(Send send, Post post = {});

    DurableAckBatcher(const DurableAckBatcher&) = delete;
    DurableAckBatcher& operator=(const DurableAckBatcher&) = delete;

    void add(std::uint64_t sender, Numbered write);
    // Sends what is gathered: per sender, its entries sorted by entity. Never inside the lock.
    void flush();
    // What flush() would send, taken out without sending.
    [[nodiscard]] std::vector<std::pair<std::uint64_t, msg::DurableAck>> take();
    [[nodiscard]] std::size_t pending() const;
    [[nodiscard]] std::uint64_t messages_sent() const;

private:
    Send m_send;
    Post m_post;
    mutable std::mutex m_mutex;
    // sender → (entity, epoch) → highest seq.
    std::map<std::uint64_t, std::map<std::pair<Entity, Epoch>, Seq>> m_acks;
    std::size_t m_pending = 0;
    bool m_flush_posted = false;
    std::uint64_t m_messages = 0;
};

} // namespace cm::link
