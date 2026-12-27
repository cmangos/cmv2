// SPDX-License-Identifier: MIT
// The mail between a map process and the store:
//   0x1301-0x1307  the mail's economy actions (map → the store): keyed **and** numbered durable writes on the frame of
//                  msg/StoreEconomy.h (each carries its party, the character whose mailbox or bags it touches, and
//                  gets an EconomyReply after the commit, applied by the map only then), and the mailbox's read
//   0x1402         Notice (the store → the holder of a character): a mail arrived, or will (durable)
//   0x1707         ItemText (relay or map → the store): the text of a mail or of a written item
//
// A mail is a record of the store: its items have the mail for holder, at (0, the attachment
// index); it never disappears while it carries an item or money. Its body is a text of its own (item_text): immutable,
// its id never reused (clients cache it by id). Every refusal below changes nothing but the party's seq (it is kept
// under the key, as every economy refusal); the codes are EconomyResult's:
//   recipient_not_found  no living character of that name in the sender's realm (MailSend), or the mail's sender is
//                        gone (MailReturn)
//   mailbox_full         the recipient holds `mailbox_limit` mails already
//   item_not_found       an item is not where the map believes (ItemExpected)
//   version_conflict     the mail is not as the map shows it: not in the party's mailbox (returned, deleted, not
//                        arrived yet), or another cash on delivery or money than the map shows; a mail deleted while it
//                        still carries items or money
//   not_enough_money     the sender cannot pay money + postage, the recipient the cash on delivery
//   too_much_money       a party would go above the game's maximum
//   invalid              the request breaks the contract: a mail to its own sender, more items than `item_limit`, an
//                        item that is not the party's or not in that mail, a return of a mail that cannot be returned
//                        (not from a player, returned already)
// No game rule is in the store: the number of items in a mail (1 in 1.12.1, 12 later), the mailbox's size, the
// delivery delay, the postage and the expiry are the map's, sent with each action.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreEconomy.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_mail_subject = 128; // characters (mail.subject)
inline constexpr std::size_t max_mail_body = 8000;   // characters of a body: the wire's bound (the game's is the map's)
inline constexpr std::size_t max_mail_list = 256;    // mails in one MailListReply
inline constexpr std::size_t max_item_text = 64000;  // characters of a text (ItemTextReply)

// Who sent a mail (mail.sender_kind).
enum class MailSenderKind : std::uint8_t
{
    player,        // a character: `sender` is its GUID
    auction_house, // `sender_entry`: the auction house (world database)
    creature,      // `sender_entry`: the creature (world database)
    game_object,   // `sender_entry`: the object (world database)
    item,          // `sender_entry`: the item (world database)
    system,        // the store itself: an administrator, a mass mail
};

// --- 0x1301-0x1307: the mail's actions ------------------------------------------------------------------------------

// map → the store (dwk, in the sender's sequence): a new mail. The money and the items leave the sender into the mail,
// the postage is destroyed; the cash on delivery is paid later, by the recipient, when it takes an item. Reply
// (EconomyReply): `record` the mail id; the sender's change (money, items_removed). The recipient's holder gets its
// Notices (stored in the same transaction): mail_pending at once if the mail is on its way, new_mail when it arrives.
struct MailSend
{
    static constexpr Opcode opcode{0x1301};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    EconomyParty sender;
    std::string recipient; // a character's name in the sender's realm, as typed (the store normalises it)
    std::string subject;
    std::string body;      // empty: no body
    std::uint16_t stationery = 41;
    std::uint32_t money = 0;   // into the mail
    std::uint32_t cod = 0;     // cash on delivery
    std::uint32_t postage = 0; // destroyed
    std::vector<ItemExpected> items; // the sender's, where the map believes; attachment index = rank in this list
    std::uint8_t item_limit = 0;     // the game's: items allowed in one mail (from the map, never a constant)
    std::uint16_t mailbox_limit = 0; // the game's: mails a mailbox may hold; 0: no limit
    std::uint32_t deliver_in = 0;    // seconds before it arrives (the game's delay); 0: at once
    std::uint32_t expire_in = 0;     // seconds it stays once arrived (the game's)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.sender);
        io.string(self.recipient, max_name_bytes);
        gen::wire::text(io, self.subject, max_mail_subject);
        gen::wire::text(io, self.body, max_mail_body);
        io.u16(self.stationery);
        io.u32(self.money, 0, max_money);
        io.u32(self.cod, 0, max_money);
        io.u32(self.postage, 0, max_money);
        io.list(self.items, max_economy_items);
        io.u8(self.item_limit);
        io.u16(self.mailbox_limit);
        io.u32(self.deliver_in);
        io.u32(self.expire_in);
    }
    friend bool operator==(MailSend const&, MailSend const&) = default;
};

// One mail as the mailbox shows it.
struct MailEntry
{
    std::uint64_t mail = 0;
    MailSenderKind sender_kind = MailSenderKind::player;
    std::uint32_t sender = 0;       // player: its GUID
    std::int32_t sender_entry = 0;  // a creature, an object, an auction house (world database); 0: none
    std::string subject;
    std::uint64_t text = 0;         // the body's text id (ItemText); 0: no body
    std::uint16_t stationery = 41;
    std::int32_t mail_template = 0; // world database; 0: none
    std::uint32_t money = 0;
    std::uint32_t cod = 0;
    bool read = false;
    bool returned = false;
    bool copied = false;            // its text was made into an item
    bool cod_payment = false;       // the payment of a cash on delivery
    std::uint32_t expire_in = 0;    // seconds left
    gen::ItemRows items;            // at their place in the mail: container 0, slot = the attachment index

    static void fields(auto& self, auto& io)
    {
        io.u64(self.mail);
        io.enumeration(self.sender_kind, MailSenderKind::system);
        io.u32(self.sender);
        io.i32(self.sender_entry);
        gen::wire::text(io, self.subject, max_mail_subject);
        io.u64(self.text);
        io.u16(self.stationery);
        io.i32(self.mail_template);
        io.u32(self.money);
        io.u32(self.cod);
        io.boolean(self.read);
        io.boolean(self.returned);
        io.boolean(self.copied);
        io.boolean(self.cod_payment);
        io.u32(self.expire_in);
        io.object(self.items);
        io.require(self.items.item.size() <= max_economy_items);
    }
    friend bool operator==(MailEntry const&, MailEntry const&) = default;
};

enum class MailListResult : std::uint8_t
{
    ok,
    not_found,   // no such character
    not_holder,  // definitive: this process does not hold it at this epoch
    stale_epoch, // definitive
};

struct MailListReply
{
    MailListResult result = MailListResult::ok;
    std::vector<MailEntry> mails; // arrived, oldest first, at most `limit`
    std::uint32_t total = 0;      // mails arrived (the list may stop at `limit`)
    std::uint32_t later = 0;      // mails on their way (not arrived yet)
    std::uint32_t next_in = 0;    // seconds until the next one arrives, when `later`

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, MailListResult::stale_epoch);
        io.list(self.mails, max_mail_list);
        io.u32(self.total);
        io.u32(self.later);
        io.u32(self.next_in);
    }
    friend bool operator==(MailListReply const&, MailListReply const&) = default;
};

// map → the store (read): the mailbox, when the player opens it (never at login: the image carries its summary).
// Served after the character's last write is committed, only to its holder at that epoch. When the store cannot read,
// the error `unavailable` (retry).
struct MailList
{
    static constexpr Opcode opcode{0x1302};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = MailListReply;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint16_t limit = 50; // the game's: mails shown at once

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u16(self.limit, 1, static_cast<std::uint16_t>(max_mail_list));
    }
    friend bool operator==(MailList const&, MailList const&) = default;
};

// map → the store (dwk, in the receiver's sequence): an item of a mail into the receiver's bags. With a cash on
// delivery: the receiver pays it and a payment mail carries it to the mail's sender, in the same transaction; the mail
// is then free of it. Reply: the receiver's change (money, items_added with their rows at their place).
struct MailTakeItem
{
    static constexpr Opcode opcode{0x1303};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty receiver;
    std::uint64_t mail = 0;
    ItemExpected item;           // where it is: (mail, the mail id, 0, the attachment index)
    ItemLocation to;             // its place on the receiver
    std::uint32_t cod = 0;       // the cash on delivery the map shows and the player accepts (the mail's, or refused)
    std::uint32_t expire_in = 0; // the payment mail's (the game's)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.receiver);
        io.u64(self.mail);
        io.object(self.item);
        io.object(self.to);
        io.u32(self.cod, 0, max_money);
        io.u32(self.expire_in);
    }
    friend bool operator==(MailTakeItem const&, MailTakeItem const&) = default;
};

// map → the store (dwk, in the receiver's sequence): the money of a mail. Reply: the receiver's new money.
struct MailTakeMoney
{
    static constexpr Opcode opcode{0x1304};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty receiver;
    std::uint64_t mail = 0;
    std::uint32_t money = 0; // the mail's money as the map shows it (another: version_conflict)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.receiver);
        io.u64(self.mail);
        io.u32(self.money, 1, max_money);
    }
    friend bool operator==(MailTakeMoney const&, MailTakeMoney const&) = default;
};

// map → the store (dwk, in the receiver's sequence): the mail marked read.
struct MailRead
{
    static constexpr Opcode opcode{0x1305};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty receiver;
    std::uint64_t mail = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.receiver);
        io.u64(self.mail);
    }
    friend bool operator==(MailRead const&, MailRead const&) = default;
};

// map → the store (dwk, in the receiver's sequence): the mail back to its sender, with what it still carries (items,
// money; the cash on delivery cancelled), as a new arrival in the sender's mailbox. Only a player's mail never returned
// before. The sender's holder, if any, gets a Notice.
struct MailReturn
{
    static constexpr Opcode opcode{0x1306};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty receiver;
    std::uint64_t mail = 0;
    std::uint32_t expire_in = 0; // the returned mail's (the game's)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.receiver);
        io.u64(self.mail);
        io.u32(self.expire_in);
    }
    friend bool operator==(MailReturn const&, MailReturn const&) = default;
};

// map → the store (dwk, in the receiver's sequence): the mail deleted; only once it carries neither item nor money.
// Its text stays (an item may name it); a sweep purges it once unnamed.
struct MailDelete
{
    static constexpr Opcode opcode{0x1307};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty receiver;
    std::uint64_t mail = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.receiver);
        io.u64(self.mail);
    }
    friend bool operator==(MailDelete const&, MailDelete const&) = default;
};

// --- 0x1402: notices ------------------------------------------------------------------------------------------------

enum class NoticeKind : std::uint8_t
{
    new_mail,     // a mail arrived: `record` the mail, `from` its sender (a character; 0: none)
    mail_pending, // a mail is on its way: it arrives in `delay` seconds
    // The auction house (msg/StoreAuction.h): `record` the auction, `amount` and `entry` (its item's), `from`
    // the other character (0: none). Each comes with the new_mail of the mail it causes.
    auction_outbid,  // another bid (`amount`, by `from`) passed this character's: its bid comes back by mail
    auction_won,     // this character won the auction at `amount`: the item comes by mail
    auction_sold,    // this character's auction sold at `amount` (to `from`): the money comes by mail
    auction_expired, // this character's auction ended unsold: the item comes back by mail
    guild_changed, // the character's guild is `record` (0: none) at rank `detail` now; `version` orders them
    group_changed, // the character's group is `record` (0: none), changed (members, leader, loot rules, raid,
                       // subgroups, difficulty); `version` orders them
};

// the store → the map holding the character (command): something for the player, after its commit. Durable:
// stored in the transaction of its cause, given to the character's holder until one acknowledges it `done` (after the
// commit, after each load, at each StoreHello, at a mail's arrival, every 3 s); `stale`: given again to the holder of
// the moment (the same one 3 s later: the command may overtake its image). Without a holder: after the next load. The
// command id is drawn per delivery; the map applies a notice as news (idempotent).
struct Notice
{
    static constexpr Opcode opcode{0x1402};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    NoticeKind kind = NoticeKind::new_mail;
    std::uint64_t record = 0;
    std::uint32_t from = 0;
    std::uint32_t delay = 0;
    // guild_changed: the order of the character's guild notices (a later one has a higher version: an older one that
    // comes after it, a retry, is ignored), and the rank.
    std::uint64_t version = 0;
    std::uint32_t detail = 0;
    std::uint32_t amount = 0; // an auction's: the bid or the price
    std::int32_t entry = 0;   // an auction's: its item's entry (world database)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.enumeration(self.kind, NoticeKind::group_changed);
        io.u64(self.record);
        io.u32(self.from);
        io.u32(self.delay);
        io.u64(self.version);
        io.u32(self.detail);
        io.u32(self.amount, 0, max_money);
        io.i32(self.entry);
    }
    friend bool operator==(Notice const&, Notice const&) = default;
};

// --- 0x1707: texts --------------------------------------------------------------------------------------------------

struct ItemTextReply
{
    bool found = false; // false: no such text in the asker's realm
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.found);
        gen::wire::text(io, self.text, max_item_text);
    }
    friend bool operator==(ItemTextReply const&, ItemTextReply const&) = default;
};

// relay or map → the store (read): a text by its id (immutable, never reused: the client caches it). Served from
// the store's cache, filled on demand.
struct ItemText
{
    static constexpr Opcode opcode{0x1707};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = ItemTextReply;

    std::uint64_t text = 0;

    static void fields(auto& self, auto& io) { io.u64(self.text, 1, 0xFFFFFFFF); }
    friend bool operator==(ItemText const&, ItemText const&) = default;
};

// The family, for Registry.h.
using StoreMailFamily = TypeList<MailSend, MailEntry, MailListReply, MailList, MailTakeItem, MailTakeMoney, MailRead,
    MailReturn, MailDelete, Notice, ItemTextReply, ItemText>;

} // namespace msg

} // namespace cm::link
