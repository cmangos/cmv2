// SPDX-License-Identifier: MIT
// The data records of the store that cross the wire: the character's identity, its rows
// (the image a map loads, the difference it writes: msg/gen/CharacterRows.h, generated from the description in
// schema/), its pending orders (scripts), the summary. Defined once, used by both sides and by the store's core. Records only:
// the messages that carry them (opcodes, classes) are defined with the other messages.
//
// Every record lists its fields once (Codec.h). Limits are the contract's: a value out of range does not decode.
// Times between processes are durations: "seconds remaining", "seconds since".
#pragma once

#include <cm/link/Codec.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/msg/Supervision.h> // Expansion
#include <cm/link/msg/gen/CharacterRows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link::msg
{

// --- Limits ---------------------------------------------------------------------------------------------------

inline constexpr std::uint32_t max_character_guid = 0x7FFFFFFF; // below 0x80000000, high word 0
// The game's MAX_MONEY_AMOUNT, the same in the three versions cmangos supports: the default maximum of a realm's
// characters (a realm may say otherwise in its settings, `max_money`).
inline constexpr std::uint32_t max_money = 2147483646;
inline constexpr std::size_t max_name_bytes = 48;               // 12 characters of up to 4 bytes
inline constexpr std::size_t max_declined_names = 5;
inline constexpr std::size_t max_outfit_slots = 32;
inline constexpr std::size_t max_orders = 256;            // pending orders in one image
inline constexpr std::size_t max_order_script = 4096;     // bytes of an order's script (pending_order.script)
inline constexpr std::size_t max_order_description = 255; // characters of its description
inline constexpr std::uint64_t max_item_id = 0x7FFFFFFFFFFFFFFE; // durable item ids: the database's integers

// A realm id on one byte, as the records carry it: limits::min_realm_id to max_realm_id (1 to 255).
inline constexpr auto min_realm = static_cast<std::uint8_t>(limits::min_realm_id);
inline constexpr auto max_realm = static_cast<std::uint8_t>(limits::max_realm_id);
static_assert(min_realm == limits::min_realm_id && max_realm == limits::max_realm_id);

// What the map does at the next load (CharacterSummary.at_login). The map clears a flag once applied.
namespace at_login
{
inline constexpr std::uint32_t initialise = 1U << 0; // first load: the map applies the start kit
inline constexpr std::uint32_t rename = 1U << 1;
inline constexpr std::uint32_t reset_talents = 1U << 2;
inline constexpr std::uint32_t reset_spells = 1U << 3;
inline constexpr std::uint32_t customise = 1U << 4;
} // namespace at_login

// The character's display bits: ours, never a client's. The store shows them on the character
// screen (CharacterSummary.display_flags, any
// other bit masked); the relay translates them to its client's flags.
namespace display
{
inline constexpr std::uint32_t hide_helm = 1U << 0;
inline constexpr std::uint32_t hide_cloak = 1U << 1;
inline constexpr std::uint32_t ghost = 1U << 2;
inline constexpr std::uint32_t all = hide_helm | hide_cloak | ghost;
} // namespace display

// --- Pieces ---------------------------------------------------------------------------------------------------

struct Appearance
{
    std::uint8_t skin = 0;
    std::uint8_t face = 0;
    std::uint8_t hair_style = 0;
    std::uint8_t hair_colour = 0;
    std::uint8_t facial_hair = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.skin);
        io.u8(self.face);
        io.u8(self.hair_style);
        io.u8(self.hair_colour);
        io.u8(self.facial_hair);
    }
    friend bool operator==(Appearance const&, Appearance const&) = default;
};

struct Position
{
    std::uint32_t map = 0;
    std::uint32_t instance = 0; // 0: the map's unique copy (a continent)
    std::uint32_t zone = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.map);
        io.u32(self.instance);
        io.u32(self.zone);
        io.f32(self.x);
        io.f32(self.y);
        io.f32(self.z);
        io.f32(self.orientation);
    }
    friend bool operator==(Position const&, Position const&) = default;
};

// One visible equipment slot, for the character screen.
struct OutfitSlot
{
    std::uint8_t slot = 0;
    std::uint32_t display = 0;
    std::uint8_t inventory_type = 0;
    std::uint32_t enchant_visual = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.slot);
        io.u32(self.display);
        io.u8(self.inventory_type);
        io.u32(self.enchant_visual);
    }
    friend bool operator==(OutfitSlot const&, OutfitSlot const&) = default;
};

// The pet shown on the character screen (all 0: none).
struct ShownPet
{
    std::uint32_t display = 0;
    std::uint32_t level = 0;
    std::uint32_t family = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.display);
        io.u32(self.level);
        io.u32(self.family);
    }
    friend bool operator==(ShownPet const&, ShownPet const&) = default;
};

// --- The character ---------------------------------------------------------------------------------------

// Written by the store only (creation, rename, customisation): never part of a difference.
struct CharacterIdentity
{
    std::uint32_t guid = 1;
    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::string name;
    std::vector<std::string> declined_names; // the clients that have them (up to 5)
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    Appearance appearance;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, 1, max_character_guid);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.account);
        io.string(self.name, max_name_bytes);
        io.strings(self.declined_names, max_declined_names, max_name_bytes);
        io.u8(self.race);
        io.u8(self.class_id);
        io.u8(self.gender);
        io.object(self.appearance);
    }
    friend bool operator==(CharacterIdentity const&, CharacterIdentity const&) = default;
};

// --- Where an item is (economy preconditions) ----------------------------------------
// Its holder (the store's item_holder: kind + 1) and its place there. On the wire of a character's rows the holder is
// the message's scope; this record names one anywhere.

enum class OwnerKind : std::uint8_t
{
    character,
    mail,
    auction,
    guild_bank,
};

struct ItemLocation
{
    OwnerKind kind = OwnerKind::character;
    std::uint64_t owner = 0;     // character GUID, mail id, auction id, guild id
    std::uint64_t container = 0; // durable id of the bag; 0: the owner's own slots (guild bank: the tab)
    std::uint16_t slot = 0;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.kind, OwnerKind::guild_bank);
        io.u64(self.owner);
        io.u64(self.container);
        io.u16(self.slot);
    }
    friend bool operator==(ItemLocation const&, ItemLocation const&) = default;
};

// --- Orders, the mailbox, social ids ---------------------------------------------------------------------

// A change decided at the centre for one character, not yet done: delivered to
// its holder (ApplyOrder) and in every load, until a difference lists its id in `orders_done`. A **script** in the game
// side's format (teleport, learn a spell, create items, give money or honor...): the centre keeps it and delivers it
// without reading it. The map runs it once per order id; the items it creates come from that map's own reserve,
// and its effects are in the write that lists it as done. The description is for the administration only.
struct PendingOrder
{
    std::uint64_t id = 0;
    std::string description;          // what it does, in words; up to 255 characters
    std::vector<std::uint8_t> script; // the game side's script: 1 to 4 096 bytes

    static void fields(auto& self, auto& io)
    {
        io.u64(self.id);
        gen::wire::text(io, self.description, max_order_description);
        io.blob(self.script, max_order_script);
        io.require(!self.script.empty());
    }
    friend bool operator==(PendingOrder const&, PendingOrder const&) = default;
};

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

// Somebody whose letters were not read yet: the last of them.
struct MailWaiting
{
    MailSenderKind kind = MailSenderKind::player;
    std::uint32_t sender = 0;      // a player
    std::int32_t sender_entry = 0; // anything else
    std::uint16_t stationery = 41;
    std::uint32_t arrives_in = 0;  // seconds; 0: it is there
    std::uint32_t since = 0;       // seconds, once it is there

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.kind, MailSenderKind::system);
        io.u32(self.sender);
        io.i32(self.sender_entry);
        io.u16(self.stationery);
        io.u32(self.arrives_in);
        io.u32(self.since);
    }
    friend bool operator==(MailWaiting const&, MailWaiting const&) = default;
};
inline constexpr std::size_t max_mail_waiting = 3; // the clients show no more

struct MailSummary
{
    std::uint32_t unread = 0;
    bool next_pending = false;
    std::uint32_t next_in = 0; // seconds until the next mail arrives, when next_pending
    std::vector<MailWaiting> waiting{}; // of different senders, the last one first

    static void fields(auto& self, auto& io)
    {
        io.u32(self.unread);
        io.boolean(self.next_pending);
        io.u32(self.next_in);
        io.list(self.waiting, max_mail_waiting);
    }
    friend bool operator==(MailSummary const&, MailSummary const&) = default;
};

// The social ids the store owns (0: none).
struct SocialIds
{
    std::uint32_t guild = 0;
    std::uint8_t guild_rank = 0;
    std::uint32_t group = 0;
    std::vector<std::uint32_t> arena_teams;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guild);
        io.u8(self.guild_rank);
        io.u32(self.group);
        io.list(self.arena_teams, 3);
    }
    friend bool operator==(SocialIds const&, SocialIds const&) = default;
};

// The whole character as a map loads it, in rows. No client data: the relay asks for those.
struct CharacterImage
{
    CharacterIdentity identity;     // written by the store only
    bool convert = false;           // the rows are still those of `convert_from`: the map converts
    Expansion convert_from = Expansion::classic; // them, then writes a full state marked `converted`
    gen::CharacterRows rows;        // every domain of the realm's version that has rows; the required ones always
    std::vector<PendingOrder> orders;
    MailSummary mail;
    SocialIds social;
    bool absence_known = false;     // else it never played, or its map fell under it: nobody saw it go
    std::uint32_t absent_s = 0;     // since it left the world, by the clock of the store
    std::uint64_t epoch = 0;
    std::uint32_t next_seq = 1;     // always 1 after a grant

    static void fields(auto& self, auto& io)
    {
        io.object(self.identity);
        io.boolean(self.convert);
        io.enumeration(self.convert_from, Expansion::wotlk);
        io.object(self.rows);
        io.list(self.orders, max_orders);
        io.object(self.mail);
        io.object(self.social);
        io.boolean(self.absence_known);
        io.u32(self.absent_s);
        io.u64(self.epoch);
        io.u32(self.next_seq);
    }
    friend bool operator==(CharacterImage const&, CharacterImage const&) = default;
};

// What one numbered write of a character carries, in rows: either a difference (what changed,
// in absolute values) or a full state (every row of the map's domains: what it does not list is gone).
struct Difference
{
    bool full_state = false; // `state` holds the whole character, `changes` is empty
    bool logout = false;     // it is out of the world, whatever the reason
    bool quit = false;       // with logout: its player left the game, and was told so. Never one who was cut, called elsewhere or put out
    bool release = false;    // the map gives the character back: the lease becomes free
    bool converted = false;  // with full_state: the answer to an image to convert (its convert_from is cleared)
    gen::CharacterRows state;
    gen::CharacterChanges changes;
    std::vector<std::uint64_t> orders_done; // orders whose effect is in this write

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.full_state);
        io.boolean(self.logout);
        io.boolean(self.quit);
        io.boolean(self.release);
        io.boolean(self.converted);
        io.object(self.state);
        io.object(self.changes);
        io.list(self.orders_done, max_orders);
    }
    friend bool operator==(Difference const&, Difference const&) = default;
};

// One character as the character screen, name queries and presence see it; served from the store's memory.
struct CharacterSummary
{
    CharacterIdentity identity;
    std::uint8_t level = 1;
    Position position;
    std::uint32_t guild = 0;
    std::uint32_t at_login = 0; // first login: at_login::initialise
    std::uint32_t display_flags = 0; // the display bits (display::all at most)
    std::vector<OutfitSlot> outfit;
    ShownPet pet;
    std::uint32_t offline_for = 0; // seconds since the last logout; 0: in the world or never logged in

    static void fields(auto& self, auto& io)
    {
        io.object(self.identity);
        io.u8(self.level);
        io.object(self.position);
        io.u32(self.guild);
        io.u32(self.at_login);
        io.u32(self.display_flags);
        io.list(self.outfit, max_outfit_slots);
        io.object(self.pet);
        io.u32(self.offline_for);
    }
    friend bool operator==(CharacterSummary const&, CharacterSummary const&) = default;
};

// What the realm's version does not allow in a write, beyond what decodes (the store refuses it `invalid`): a full
// state with changes or without a required row, changes with a state, `converted` without a full state, a domain or a
// column the version does not have, a key twice, a child row of a parent not replaced (gen::check).
[[nodiscard]] inline gen::RowProblem check(Difference const& write, Expansion expansion)
{
    if (write.converted && !write.full_state)
        return {gen::RowFault::converted_without_state, 0, -1};
    if (write.full_state)
    {
        if (!write.changes.empty())
            return {gen::RowFault::state_and_changes, 0, -1};
        return gen::check(write.state, expansion);
    }
    if (!write.state.empty())
        return {gen::RowFault::state_and_changes, 0, -1};
    return gen::check(write.changes, expansion);
}

// An image the realm's version allows (its required rows, its domains and columns, keys once, children with their parent).
[[nodiscard]] inline gen::RowProblem check(CharacterImage const& image, Expansion expansion)
{
    return gen::check(image.rows, expansion);
}

// The records, for Registry.h (round trips, fuzzing): they have no opcode of their own.
using StoreDataRecords = TypeList<Appearance, Position, OutfitSlot, ShownPet, CharacterIdentity, ItemLocation,
                                  PendingOrder, MailWaiting, MailSummary, SocialIds, CharacterImage, Difference, CharacterSummary>;

} // namespace cm::link::msg
