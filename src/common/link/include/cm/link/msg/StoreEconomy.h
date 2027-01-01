// SPDX-License-Identifier: MIT
// The economy between a map process and the store:
//   0x13xx  economy actions: keyed **and** numbered durable writes, answered after the commit, applied by the map
//           only on the answer. This header holds what every action carries (its parties, its preconditions)
//           and the reply every action gets (EconomyReply); the actions come with their domains, each a message of
//           its range that embeds these records: mail 0x1301- (msg/StoreMail.h), auction house 0x1310-,
//           guild bank 0x1320- and charters 0x1330-,
//           msg/StoreGuildBank.h.
//   0x14xx  orders, "apply to the character": scripts in the game side's format
//          . ApplyOrder (the store → the holder, a command), OrderCreate (map → the store, keyed).
// A trade between two characters of one map is not here: it is one CharacterWrites (msg/StoreMap.h), which never
// waits for the centre; the store checks its conservation the same way.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_economy_parties = 16; // characters of the sender in one action (as CharacterWrites)
// Bounds of the wire only: the game's own limits (items in a mail: 1 in 1.12.1, 12 later) differ by version and come
// from the map, never from the store.
inline constexpr std::size_t max_economy_items = 64;   // items an action names

// --- 0x13xx: what every economy action carries --------------------------------------------------------------------

// A character of the sending map that the action touches: the action takes its place in the character's sequence and
// always consumes its seq, even when refused. Its pending difference left before the
// action ("flush, then act"): seq = the last seq sent + 1, and no difference of it leaves until the reply.
struct EconomyParty
{
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 1;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq, 1, 0xFFFFFFFF);
    }
    friend bool operator==(EconomyParty const&, EconomyParty const&) = default;
};

// A precondition: the item is where the map believes, with this stack count. Otherwise the action is refused
// (`item_not_found`) and changes nothing but the parties' seqs.
struct ItemExpected
{
    std::uint64_t item = 0; // durable id
    ItemLocation location{};
    std::uint32_t count = 1;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.item, 1, 0x7FFFFFFFFFFFFFFE);
        io.object(self.location);
        io.u32(self.count, 1, 0xFFFFFFFF);
    }
    friend bool operator==(ItemExpected const&, ItemExpected const&) = default;
};

// The outcome of an economy action. One closed list for every family: each uses the codes that apply to it.
enum class EconomyResult : std::uint8_t
{
    ok,
    not_enough_money,    // a party cannot pay what the action debits
    too_much_money,      // a party would go above the game's maximum
    item_not_found,      // an item is not where the map believes (or not with that count)
    slot_taken,          // the place an item goes to is not free
    recipient_not_found, // mail: no such character in the realm
    mailbox_full,
    no_rights,           // guild bank: the rank may not
    limit_reached,       // a daily withdrawal limit, a number of auctions...
    version_conflict,    // the record (an auction, a guild bank tab) changed since the map read it
    unavailable,         // the store cannot write now, or the same key is still in flight: retry with the same key
    stale_epoch,         // definitive: the map drops the character without saving it
    gap,                 // a party's seq does not follow its last applied (`last_applied`): not definitive
    not_holder,          // definitive
    invalid,             // definitive: the action breaks the contract (conservation, an item of someone else...)
    name_taken,          // charter: the name is a guild's or another charter's in the realm
    already_signed,      // charter: this account signed it already
    too_few_signatures,  // charter: fewer eligible signers than the map's minimum
    wrong_side,          // mail: the recipient is not of a race the sender may write to
    other_account,       // mail: what is in it may go to the characters of the sender's own account alone
};

// What the map applies to one of its characters once the action succeeded: absolute values, as a difference.
struct PartyChange
{
    std::uint32_t character = limits::min_character;
    std::uint32_t money = 0;                  // the new money
    gen::ItemRows items_added;                // whole rows with their children, now the character's
    std::vector<std::uint64_t> items_removed; // durable ids, no longer the character's

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.money);
        io.object(self.items_added);
        io.require(self.items_added.item.size() <= max_economy_items);
        io.list(self.items_removed, max_economy_items);
    }
    friend bool operator==(PartyChange const&, PartyChange const&) = default;
};

// The reply of every economy action, sent after the commit; kept 10 minutes under the action's key and given again
// to a retry. A refusal for a precondition is kept too: it consumed the parties' seqs.
struct EconomyReply
{
    EconomyResult result = EconomyResult::unavailable;
    std::uint32_t culprit = 0;      // the party a numbering refusal is about; 0: none
    std::uint32_t last_applied = 0; // gap: the culprit's last seq applied
    std::uint64_t record = 0;       // ok: the record the action created (a mail, an auction); 0: none
    std::vector<PartyChange> changes{}; // ok: per party, what to apply
    std::string detail{};               // invalid: what was refused

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, EconomyResult::other_account);
        io.u32(self.culprit);
        io.u32(self.last_applied);
        io.u64(self.record);
        io.list(self.changes, max_economy_parties);
        io.string(self.detail, limits::text);
    }
    friend bool operator==(EconomyReply const&, EconomyReply const&) = default;
};

// What the reply says about the parties' seqs (DurableOutbox::request): applied or
// refused for a precondition (`invalid` without a culprit included: a rule of the economy, its result stored), the
// seqs are taken; a numbering refusal is about `culprit`; `unavailable` is sent again with the same key.
[[nodiscard]] inline OutboxVerdict outbox_verdict(EconomyReply const& reply)
{
    switch (reply.result)
    {
    case EconomyResult::unavailable: return OutboxVerdict::retry();
    case EconomyResult::gap: return OutboxVerdict::gap(reply.culprit, reply.last_applied);
    case EconomyResult::stale_epoch:
        return OutboxVerdict::dropped(reply.culprit, WriteRefusal::stale_epoch, reply.detail);
    case EconomyResult::not_holder: return OutboxVerdict::dropped(reply.culprit, WriteRefusal::not_holder, reply.detail);
    case EconomyResult::invalid:
        if (reply.culprit != 0) // a party named twice, or quarantined: before its numbering
            return OutboxVerdict::dropped(reply.culprit, WriteRefusal::invalid, reply.detail);
        return OutboxVerdict::took();
    default: return OutboxVerdict::took();
    }
}

// --- 0x14xx: orders ------------------------------------------------------------------------------------------------

// the store → the map holding the character (command): a change decided at the centre, a script (PendingOrder).
// Acknowledged on receipt (CommandAck `done`; `stale` for an epoch the map no longer holds: the
// order stays pending and comes in the next load); **done** when a CharacterWrite lists the order id in `orders_done`,
// the difference that carries its effects. Re-sent every 3 s until acknowledged, and after each StoreWelcome
// while still pending. The map runs a script once per order id; the items it creates come from its own id reserve.
struct ApplyOrder
{
    static constexpr Opcode opcode{0x1401};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    PendingOrder order;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.object(self.order);
    }
    friend bool operator==(ApplyOrder const&, ApplyOrder const&) = default;
};

enum class OrderResult : std::uint8_t
{
    sent,        // the character is held: its holder runs it (ApplyOrder), the order is pending until then
    pending,     // the character is free: it comes with its next load
    not_found,   // no such character, or deleted
    wrong_realm, // another realm's character
    unavailable, // the store cannot write now: retry with the same key
};

struct OrderCreateResult
{
    OrderResult result = OrderResult::unavailable;
    std::uint64_t order = 0; // the order id (sent, pending)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, OrderResult::unavailable);
        io.u64(self.order);
    }
    friend bool operator==(OrderCreateResult const&, OrderCreateResult const&) = default;
};

// map → the store (keyed durable write): an order for **another** character than the sender's own writes can reach (a
// GM command in the world, `.tele Maria`; a reward sent to someone): a script in the game side's format, stored as it
// comes (the store does not read it), with its description. Never written on the character by the store: its holder
// runs it, or the map that loads it next.
struct OrderCreate
{
    static constexpr Opcode opcode{0x1403};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = OrderCreateResult;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint32_t character = limits::min_character;
    std::string description;          // what it does, in words (the administration); up to 255 characters
    std::vector<std::uint8_t> script; // the game side's script: 1 to 4 096 bytes

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u32(self.character, limits::min_character, limits::max_character);
        gen::wire::text(io, self.description, max_order_description);
        io.blob(self.script, max_order_script);
        io.require(!self.script.empty());
    }
    friend bool operator==(OrderCreate const&, OrderCreate const&) = default;
};

// The families, for Registry.h.
using StoreEconomyFamily = TypeList<EconomyParty, ItemExpected, PartyChange, EconomyReply>;
using StoreOrderFamily = TypeList<ApplyOrder, OrderCreateResult, OrderCreate>;

} // namespace msg

} // namespace cm::link
