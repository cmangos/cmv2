// SPDX-License-Identifier: MIT
// The guild bank and the charters between a map process and the store:
//   0x1320-0x1326  the guild bank (map → the store): its economy actions, keyed **and** numbered durable writes on the
//                  frame of msg/StoreEconomy.h (each carries its party, the member whose bags or money it touches, and
//                  gets an EconomyReply after the commit, applied by the map only then), and two reads: a tab as
//                  the member may see it (which also tells the store the map shows that bank), the bank's log
//   0x1520         the bank changed (the store → the maps that show it): after each commit, numbered per guild
//   0x1330-0x1333  the charters (map → the store): buy, sign, turn in (economy actions), and the charter as it stands
//
// The guild bank: the guild's money and its tabs, each tab holding items (their holder is the
// guild bank, their container the tab, their slot the tab's). **The rules are decided in the store's transaction**, on
// the disk as it stands: the member's rank (the master's, rank 0, may everything, without limit), the rank's rights
// on the tab (guild_bank_right) and in the guild (guild_right::bank_withdraw_money, bank_repair), and what the member
// may still take today (money, and items per tab: a rank's allowance, restored 24 hours after the first withdrawal of
// the window, as the original servers do). Two maps that take the same slot or beyond an allowance at the same moment:
// the second is refused (`item_not_found`, `limit_reached`), whatever their order. The game's own numbers (slots per
// tab, tabs a guild may buy, a tab's price, a repair's cost) are the map's: the store keeps them as given.
//   items    moves between the member's bags and the bank, or inside the bank (1 to 4: a swap is two): out of a tab
//            needs `view` on it and a withdrawal of today's allowance (one per item; a move inside one tab takes none);
//            into a tab needs `deposit` on it; a whole stack moves (a split or a merge is a later step)
//   money    deposit (any member), withdraw (guild_right::bank_withdraw_money and the allowance), repair (the cost
//            the map computed, paid by the guild: guild_right::bank_repair and the allowance; destroyed, a sink)
//   tab      buy the next tab (the master; its price a sink); edit a tab's name and icon (the master) or text (`edit_text`)
// Each action writes its line in the bank's log (guild_bank_event, the newest 25 per tab and for the money kept) and
// the economy log; once committed, the maps that show the bank get GuildBankChanged and read the tabs again.
//
// The charters: a charter is an item of its carrier, and its id is the petition's key.
//   buy      the map sells the charter: the new item (from the map's own id reserve) into the buyer's bags, its price
//            a sink, its name claimed in the realm's names (a guild's or another charter's: `name_taken`)
//   sign     one signature per account (`already_signed`); the rules of who may sign (faction, already in a guild, the
//            same realm) are the map's
//   turn in  the guild created from the charter, in **one** transaction: the owner its master, the signers not in a
//            guild members, the charter destroyed and its name handed to the guild; fewer eligible signers than the
//            map's minimum: `too_few_signatures`, nothing written. Arena teams (petition kind 2) are bought and signed
//            the same way; their turn in comes with the arena teams: refused `invalid` until then
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreEconomy.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

// Bounds of the wire only (the game's: 6 tabs of 98 slots in 2.4.3 and 3.3.5a; no bank in 1.12.1).
inline constexpr std::size_t max_bank_tabs = 16;
inline constexpr std::uint16_t max_bank_slots = 256;
inline constexpr std::size_t max_bank_moves = 4;
inline constexpr std::size_t max_bank_log = 100;          // entries one GuildBankLog gives
inline constexpr std::uint8_t bank_money_log = 100;        // the "tab" of the money's log
inline constexpr std::uint8_t bank_no_tab = 0xFF;          // GuildBankQuery: the summary only
inline constexpr std::uint32_t bank_unlimited = 0xFFFFFFFF; // an allowance without limit (the master's)
inline constexpr std::size_t max_bank_tab_name_bytes = 64;  // 16 characters
inline constexpr std::size_t max_bank_tab_icon_bytes = 100;
inline constexpr std::size_t max_bank_tab_text_bytes = 2000; // 500 characters
inline constexpr std::size_t max_charter_signers = 0xFF;

// A rank's rights on one tab: neutral bits, the relay renders its client's.
namespace guild_bank_right
{
inline constexpr std::uint8_t view = 0x01;      // sees the tab and takes from it (within its allowance)
inline constexpr std::uint8_t deposit = 0x02;   // puts items into it
inline constexpr std::uint8_t edit_text = 0x04; // writes the tab's text
inline constexpr std::uint8_t all = 0x07;
} // namespace guild_bank_right

// --- 0x1320-0x1326: the guild bank ---------------------------------------------------------------------------------

// One item that moves: from where the map believes (the party's bags or its guild's bank: kind guild_bank, owner the
// guild, container the tab), to a free place of the party's bags or of that bank.
struct GuildBankMove
{
    ItemExpected item;
    ItemLocation to;

    static void fields(auto& self, auto& io)
    {
        io.object(self.item);
        io.object(self.to);
    }
    friend bool operator==(GuildBankMove const&, GuildBankMove const&) = default;
};

// map → the store (dwk, in the member's sequence): items in and out of the bank, or inside it. Reply: the member's
// items that came (whole rows) and went.
struct GuildBankItems
{
    static constexpr Opcode opcode{0x1320};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    EconomyParty party;    // the member
    std::uint32_t guild = 1;
    std::vector<GuildBankMove> moves;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.list(self.moves, max_bank_moves);
        io.require(!self.moves.empty());
    }
    friend bool operator==(GuildBankItems const&, GuildBankItems const&) = default;
};

enum class GuildBankMoneyOp : std::uint8_t
{
    deposit,  // the member's money into the bank
    withdraw, // the bank's money to the member
    repair,   // the bank pays the member's repair (destroyed: the map repairs on the reply)
};

// map → the store (dwk, in the member's sequence). Reply: the member's new money (a repair: unchanged).
struct GuildBankMoney
{
    static constexpr Opcode opcode{0x1321};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    std::uint32_t guild = 1;
    GuildBankMoneyOp op = GuildBankMoneyOp::deposit;
    std::uint32_t amount = 1;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.enumeration(self.op, GuildBankMoneyOp::repair);
        io.u32(self.amount, 1, max_money);
    }
    friend bool operator==(GuildBankMoney const&, GuildBankMoney const&) = default;
};

// map → the store (dwk, in the master's sequence): the next tab, `tab` being the number of tabs the map shows (another
// purchase came first: `version_conflict`); its price (the game's) destroyed. Every rank but the master's has no right
// on it until the master gives them (GuildEdit rank_bank_tab).
struct GuildBankBuyTab
{
    static constexpr Opcode opcode{0x1322};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    std::uint32_t guild = 1;
    std::uint8_t tab = 0;
    std::uint32_t price = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u8(self.tab, 0, static_cast<std::uint8_t>(max_bank_tabs - 1));
        io.u32(self.price, 0, max_money);
    }
    friend bool operator==(GuildBankBuyTab const&, GuildBankBuyTab const&) = default;
};

// map → the store (dwk, in the member's sequence): a tab's name and icon (the master), or its text (`edit_text`).
struct GuildBankTabEdit
{
    static constexpr Opcode opcode{0x1323};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    std::uint32_t guild = 1;
    std::uint8_t tab = 0;
    bool text_only = false; // the text; else the name and the icon
    std::string name;
    std::string icon;
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u8(self.tab, 0, static_cast<std::uint8_t>(max_bank_tabs - 1));
        io.boolean(self.text_only);
        io.string(self.name, max_bank_tab_name_bytes);
        io.string(self.icon, max_bank_tab_icon_bytes);
        io.string(self.text, max_bank_tab_text_bytes);
    }
    friend bool operator==(GuildBankTabEdit const&, GuildBankTabEdit const&) = default;
};

enum class GuildBankResult : std::uint8_t
{
    ok,
    not_found,   // no such character, or no such guild on its realm
    not_member,  // the character is not a member of that guild
    no_rights,   // the tab asked is not one the member may view (the summary still comes)
    not_holder,  // definitive: this process does not hold it at this epoch
    stale_epoch, // definitive
};

struct GuildBankTab
{
    std::string name;
    std::string icon;

    static void fields(auto& self, auto& io)
    {
        io.string(self.name, max_bank_tab_name_bytes);
        io.string(self.icon, max_bank_tab_icon_bytes);
    }
    friend bool operator==(GuildBankTab const&, GuildBankTab const&) = default;
};

// The bank as one member sees it: the summary, and the tab asked.
struct GuildBankView
{
    GuildBankResult result = GuildBankResult::ok;
    std::uint64_t version = 0;          // the bank's (GuildBankChanged numbers the next)
    std::uint32_t money = 0;            // the guild's
    std::vector<GuildBankTab> tabs;     // by index
    std::uint32_t money_left = 0;       // what the member may still withdraw today (bank_unlimited: no limit)
    std::uint8_t tab = bank_no_tab;     // the tab asked
    std::uint8_t rights = 0;            // the member's on it (guild_bank_right)
    std::uint32_t slots_left = 0;       // the items it may still take from it today
    std::string text;                   // its text
    gen::ItemRows items;                // its items with their children (container: the tab)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, GuildBankResult::stale_epoch);
        io.u64(self.version);
        io.u32(self.money, 0, max_money);
        io.list(self.tabs, max_bank_tabs);
        io.u32(self.money_left);
        io.u8(self.tab);
        io.u8(self.rights, 0, guild_bank_right::all);
        io.u32(self.slots_left);
        io.string(self.text, max_bank_tab_text_bytes);
        io.object(self.items);
        io.require(self.items.item.size() <= max_bank_slots);
    }
    friend bool operator==(GuildBankView const&, GuildBankView const&) = default;
};

// map → the store (read): the bank of the character's guild as the member may see it, read after the character's last
// write is committed; only for its holder at that epoch. From then on the map's link gets every GuildBankChanged of
// that guild (the bank is open there), until GuildBankClose or the link's end.
struct GuildBankQuery
{
    static constexpr Opcode opcode{0x1324};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = GuildBankView;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t guild = 1;
    std::uint8_t tab = bank_no_tab;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u8(self.tab);
    }
    friend bool operator==(GuildBankQuery const&, GuildBankQuery const&) = default;
};

// map → the store (state): none of its players shows that bank any more.
struct GuildBankClose
{
    static constexpr Opcode opcode{0x1325};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint32_t guild = 1;

    static void fields(auto& self, auto& io) { io.u32(self.guild, 1, 0xFFFFFFFF); }
    friend bool operator==(GuildBankClose const&, GuildBankClose const&) = default;
};

// One line of the bank's log (guild_bank_event): what the game shows.
enum class GuildBankEvent : std::uint8_t
{
    deposit_item = 1,
    withdraw_item = 2,
    move_item = 3, // from `tab` to `dest_tab`
    deposit_money = 4,
    withdraw_money = 5,
    repair = 6,
    buy_tab = 7,
};

struct GuildBankLogEntry
{
    GuildBankEvent event = GuildBankEvent::deposit_item;
    std::uint32_t actor = 0;
    std::int32_t entry = 0;   // the item's (world database); 0: money
    std::uint32_t amount = 0; // the stack's count, or the money
    std::uint8_t dest_tab = 0;
    std::int64_t at = 0;      // Unix seconds

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.event, GuildBankEvent::buy_tab);
        io.u32(self.actor, 0, limits::max_character);
        io.i32(self.entry);
        io.u32(self.amount);
        io.u8(self.dest_tab);
        io.i64(self.at);
    }
    friend bool operator==(GuildBankLogEntry const&, GuildBankLogEntry const&) = default;
};

struct GuildBankLog
{
    GuildBankResult result = GuildBankResult::ok;
    std::vector<GuildBankLogEntry> entries; // the newest last

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, GuildBankResult::stale_epoch);
        io.list(self.entries, max_bank_log);
    }
    friend bool operator==(GuildBankLog const&, GuildBankLog const&) = default;
};

// map → the store (read): the log of a tab (bank_money_log: the money's), for a member who may view it (the money's:
// any member).
struct GuildBankLogQuery
{
    static constexpr Opcode opcode{0x1326};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = GuildBankLog;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t guild = 1;
    std::uint8_t tab = bank_money_log;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u8(self.tab);
    }
    friend bool operator==(GuildBankLogQuery const&, GuildBankLogQuery const&) = default;
};

// the store → the map links that show the bank (state): one committed change. `version` is the bank's after it: the
// one held plus one applies; older is ignored; a gap makes the map read the bank again. The maps read the tabs named
// again (GuildBankQuery) for those of their players who show them.
struct GuildBankChanged
{
    static constexpr Opcode opcode{0x1520};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint32_t guild = 1;
    std::uint64_t version = 1;
    std::uint32_t money = 0;
    std::uint8_t tab_count = 0;
    std::vector<std::uint8_t> tabs; // the tabs whose items or texts changed

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.u32(self.money, 0, max_money);
        io.u8(self.tab_count, 0, static_cast<std::uint8_t>(max_bank_tabs));
        io.list(self.tabs, max_bank_tabs);
    }
    friend bool operator==(GuildBankChanged const&, GuildBankChanged const&) = default;
};

// --- 0x1330-0x1333: the charters -----------------------------------------------------------------------------------

enum class CharterKind : std::uint8_t
{
    guild = 1,
    arena_team = 2, // turned in with the arena teams
};

// map → the store (dwk, in the buyer's sequence): a charter sold. `charter`: its one item row, new, from the map's id
// reserve, at a free place of the buyer's bags. Reply: `record` the charter (its item id); the buyer's change (money −
// price, the charter added).
struct CharterBuy
{
    static constexpr Opcode opcode{0x1330};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    CharterKind kind = CharterKind::guild;
    std::uint8_t team_type = 0; // arena: players per side; guild: 0
    std::string name;
    std::uint32_t price = 0;
    gen::ItemRows charter;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.enumeration(self.kind, CharterKind::arena_team);
        io.u8(self.team_type);
        io.string(self.name, max_name_bytes * 2);
        io.u32(self.price, 0, max_money);
        io.object(self.charter);
        io.require(!self.charter.item.empty()); // exactly one, plain: the store refuses anything else `invalid`
    }
    friend bool operator==(CharterBuy const&, CharterBuy const&) = default;
};

// map → the store (dwk, in the signer's sequence): a signature. The map checked the game's rules (the owner offered
// it, the faction, the signer in no guild); the store keeps one signature per account and never the owner's own.
struct CharterSign
{
    static constexpr Opcode opcode{0x1331};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    std::uint64_t charter = 1;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.u64(self.charter, 1, 0x7FFFFFFFFFFFFFFE);
    }
    friend bool operator==(CharterSign const&, CharterSign const&) = default;
};

// map → the store (dwk, in the owner's sequence): the charter turned in. Reply: `record` the guild created; the owner's
// change (the charter removed). The members' guild and rank come as for any guild (Notice guild_changed).
struct CharterTurnIn
{
    static constexpr Opcode opcode{0x1332};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty party;
    ItemExpected charter;          // the owner's, where the map believes
    std::uint8_t signatures = 0;   // the game's minimum of eligible signers

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.party);
        io.object(self.charter);
        io.u8(self.signatures);
    }
    friend bool operator==(CharterTurnIn const&, CharterTurnIn const&) = default;
};

struct CharterSigner
{
    std::uint32_t character = limits::min_character;
    std::uint32_t account = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.account);
    }
    friend bool operator==(CharterSigner const&, CharterSigner const&) = default;
};

struct CharterView
{
    bool found = false;
    std::uint64_t charter = 0;
    std::uint32_t owner = 0;
    CharterKind kind = CharterKind::guild;
    std::uint8_t team_type = 0;
    std::string name;
    std::vector<CharterSigner> signers; // in the order they signed

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.found);
        io.u64(self.charter);
        io.u32(self.owner, 0, limits::max_character);
        io.enumeration(self.kind, CharterKind::arena_team);
        io.u8(self.team_type);
        io.string(self.name, max_name_bytes * 2);
        io.list(self.signers, max_charter_signers);
    }
    friend bool operator==(CharterView const&, CharterView const&) = default;
};

// map → the store (read): a charter of the map's realm as it stands (after what is posted before it is committed).
struct CharterShow
{
    static constexpr Opcode opcode{0x1333};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = CharterView;

    std::uint64_t charter = 1;

    static void fields(auto& self, auto& io) { io.u64(self.charter, 1, 0x7FFFFFFFFFFFFFFE); }
    friend bool operator==(CharterShow const&, CharterShow const&) = default;
};

// The family, for Registry.h.
using StoreGuildBankFamily = TypeList<GuildBankMove, GuildBankItems, GuildBankMoney, GuildBankBuyTab, GuildBankTabEdit,
    GuildBankTab, GuildBankView, GuildBankQuery, GuildBankClose, GuildBankLogEntry, GuildBankLog, GuildBankLogQuery,
    GuildBankChanged, CharterBuy, CharterSign, CharterTurnIn, CharterSigner, CharterView, CharterShow>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::GuildBankMoneyOp op) noexcept
{
    switch (op)
    {
    case msg::GuildBankMoneyOp::deposit: return "deposit";
    case msg::GuildBankMoneyOp::withdraw: return "withdraw";
    case msg::GuildBankMoneyOp::repair: return "repair";
    }
    return "?";
}

} // namespace cm::link
