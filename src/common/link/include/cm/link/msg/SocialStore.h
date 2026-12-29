// SPDX-License-Identifier: MIT
// Family 0x18xx: the social service and the store, about groups and guilds. Between two services of the server only.
//
// The store keeps the groups and the guilds, on its disk; the social service holds copies of those whose members play, and asks for
// every change:
//
//   social --> store    MirrorLoad            which group and which guild these characters have; the groups and guilds whose version is
//                                             not the one held
//                       GroupEdit, GuildEdit  one change, decided by the store (GroupEdit: SocialGroup.h)
//                       GuildLogQuery         the log of a guild
//   store --> social    GroupChanged,         what changed, once it is on the disk: every group and guild of every realm, whoever asked
//                       GuildChanged
//
// A group and a guild have a version, which grows by one with each change:
//
//   the one held + 1       the change applies
//   older, or the same     known already: ignored
//   further, or not held   some were missed: load it again, if one of its members plays
//
// After every connection the social service names all it holds, with the versions, and the characters that play: it is given what
// differs. All the store says of groups and guilds comes in the order it happened: a change that comes after an answer happened after
// it, one that comes before is in it.
//
// A change names the version it was checked on. The group or the guild moved since: `version_conflict`, nothing is written, and the
// reply gives the current version. The changes of an edit come before its reply. The same key again within 10 minutes: the same
// reply, and nothing is done twice. After a restart of the store the version does that work: `version_conflict` then says that the
// first one may have been written, and the changes tell.
//
// The store decides who may do what in a group and in a guild. It does not know who is in the world, nor whether two factions may
// mix: that is the social service's. A character that is deleted leaves its group and its guild by itself (GroupChanged and
// GuildChanged, `actor` 0), one that is given another name is told as `renamed`.
//
// The bank of a guild (rank_bank, GuildRank's allowances) is refused by the store until it keeps one: GuildResult::invalid.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreGuildBank.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_group_members = 255;    // a raid of any version fits
// A guild's members: no version of the client shows more (3.3.5a caps a guild at 1 000); bounded so that a snapshot
// stays well within a message (a member is 320 bytes at most).
inline constexpr std::size_t max_guild_members = 10'000;
inline constexpr std::size_t max_guild_ranks = 255;
inline constexpr std::size_t max_guild_name_bytes = 96;  // 24 characters of up to 4 bytes (the guild table's)
inline constexpr std::size_t max_rank_name_bytes = 60;   // 15 characters
inline constexpr std::size_t max_guild_note_bytes = 124; // 31 characters: public and officer notes
inline constexpr std::size_t max_guild_motd_bytes = 512; // 128 characters
inline constexpr std::size_t max_guild_info_bytes = 2000; // 500 characters
inline constexpr std::size_t max_guild_text_bytes = max_guild_info_bytes; // GuildEdit's and GuildChanged's text
inline constexpr std::size_t max_guild_log = 100;        // entries one GuildLog gives (the newest)
inline constexpr std::size_t max_mirror_characters = 0xFFFF; // the profiles one MirrorLoad asks
inline constexpr std::size_t max_mirror_objects = 0xFFFF;    // the groups (or guilds) one MirrorLoad names
// What the social service asks in one MirrorLoad at most, so that its reply stays well within a message: 4 guilds of the
// largest size are 12.8 MB.
inline constexpr std::size_t mirror_load_guilds = 4;
inline constexpr std::size_t mirror_load_groups = 1024;
inline constexpr std::size_t mirror_load_characters = 4096;

// A member's flags in a group (GroupMember::flags).
namespace group_member
{
inline constexpr std::uint8_t assistant = 0x01; // a raid assistant: may send raid warnings
inline constexpr std::uint8_t main_tank = 0x02;
inline constexpr std::uint8_t main_assist = 0x04;
inline constexpr std::uint8_t all = 0x07;
} // namespace group_member

// How a group shares its loot (the same five in every version).
enum class LootMethod : std::uint8_t
{
    free_for_all,
    round_robin,
    master, // the master looter (`looter`) gives it
    group,
    need_before_greed,
};

// The loot threshold: an item quality, uncommon (2) to artifact (6), the bounds every version accepts.
inline constexpr std::uint8_t min_loot_threshold = 2;
inline constexpr std::uint8_t max_loot_threshold = 6;

// A rank's rights in a guild (GuildRank::rights): neutral bits, the relay renders its client's. Its
// rights on each tab of the bank are guild_bank_right bits (GuildRank::bank_tabs).
namespace guild_right
{
inline constexpr std::uint32_t chat_listen = 0x01;        // hears the guild's chat
inline constexpr std::uint32_t chat_speak = 0x02;         // speaks in it
inline constexpr std::uint32_t officer_listen = 0x04;     // hears the officers' chat
inline constexpr std::uint32_t officer_speak = 0x08;      // speaks in it
inline constexpr std::uint32_t invite = 0x10;             // invites a character
inline constexpr std::uint32_t remove = 0x20;             // removes a member of a lower rank
inline constexpr std::uint32_t promote = 0x40;            // promotes a member of a lower rank, up to below its own
inline constexpr std::uint32_t demote = 0x80;             // demotes a member of a lower rank
inline constexpr std::uint32_t set_motd = 0x100;          // the message of the day
inline constexpr std::uint32_t edit_public_note = 0x200;  // any member's public note
inline constexpr std::uint32_t view_officer_note = 0x400; // sees the officers' notes in the roster
inline constexpr std::uint32_t edit_officer_note = 0x800; // writes them
inline constexpr std::uint32_t edit_info = 0x1000;        // the guild's information text
inline constexpr std::uint32_t bank_withdraw_money = 0x2000; // takes the bank's money (within its allowance)
inline constexpr std::uint32_t bank_repair = 0x4000;      // has its repairs paid by the bank (within its allowance)
inline constexpr std::uint32_t all = 0x7FFF;
inline constexpr std::uint32_t member = chat_listen | chat_speak; // a new rank's, and the lower default ranks'
} // namespace guild_right

// The bounds of a guild's ranks (every version of the client): 5 to 10, the guild master's being 0.
inline constexpr std::size_t min_guild_ranks = 5;
inline constexpr std::size_t max_guild_rank_count = 10;

// An object the social service holds, and the version it holds (0: none).
struct MirrorVersion
{
    std::uint32_t id = 1;
    std::uint64_t version = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.id, 1, 0xFFFFFFFF);
        io.u64(self.version);
    }
    friend bool operator==(MirrorVersion const&, MirrorVersion const&) = default;
};

// A character's social profile: the group and the guild it belongs to (0: none) and their current versions.
struct SocialProfile
{
    std::uint32_t character = limits::min_character;
    bool found = false; // no such character on this realm: no group, no guild
    std::uint32_t group = 0;
    std::uint64_t group_version = 0;
    std::uint32_t guild = 0;
    std::uint64_t guild_version = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.boolean(self.found);
        io.u32(self.group);
        io.u64(self.group_version);
        io.u32(self.guild);
        io.u64(self.guild_version);
    }
    friend bool operator==(SocialProfile const&, SocialProfile const&) = default;
};

// A member, online or not. Its name, for the group's list (what the client's list needs beside the GUID, its place
// and whether it is in the world, which presence gives): the relay never has to look a name up.
struct GroupMember
{
    std::uint32_t character = limits::min_character;
    std::uint8_t subgroup = 0; // 0 in a party; a raid's subgroup
    std::uint8_t flags = 0;    // group_member bits
    std::string name{};

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.subgroup);
        io.u8(self.flags, 0, group_member::all);
        io.string(self.name, max_name_bytes);
    }
    friend bool operator==(GroupMember const&, GroupMember const&) = default;
};

// A group as the store holds it, at `version`. The leader is one of the members; so is the master looter, if any.
struct GroupMirror
{
    std::uint32_t group = 1;
    std::uint64_t version = 1;
    bool raid = false;
    std::uint32_t leader = limits::min_character;
    std::vector<GroupMember> members;
    LootMethod loot_method = LootMethod::group;
    std::uint8_t loot_threshold = min_loot_threshold;
    std::uint32_t looter = 0;            // the master looter (0: none)
    std::uint8_t dungeon_difficulty = 0; // the game's numbers (0 normal, 1 heroic)
    std::uint8_t raid_difficulty = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.group, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.boolean(self.raid);
        io.u32(self.leader, limits::min_character, limits::max_character);
        io.list(self.members, max_group_members);
        io.enumeration(self.loot_method, LootMethod::need_before_greed);
        io.u8(self.loot_threshold);
        io.u32(self.looter, 0, limits::max_character);
        io.u8(self.dungeon_difficulty);
        io.u8(self.raid_difficulty);
    }
    friend bool operator==(GroupMirror const&, GroupMirror const&) = default;
};

// A rank's rights on one tab of the bank, and the items it may take from it per day.
struct GuildRankTab
{
    std::uint8_t rights = 0;  // guild_bank_right bits
    std::uint32_t slots = 0;  // per day; bank_unlimited: no limit

    static void fields(auto& self, auto& io)
    {
        io.u8(self.rights, 0, guild_bank_right::all);
        io.u32(self.slots);
    }
    friend bool operator==(GuildRankTab const&, GuildRankTab const&) = default;
};

struct GuildRank
{
    std::uint8_t rank = 0;   // 0 the guild master's, then down
    std::uint32_t rights = 0; // guild_right bits
    std::string name{};
    std::uint32_t bank_money_per_day = 0; // what it may withdraw (or have repairs paid) per day; bank_unlimited
    std::vector<GuildRankTab> bank_tabs{}; // by tab; a tab not listed: no right (the master's: every right, no limit)

    static void fields(auto& self, auto& io)
    {
        io.u8(self.rank);
        io.u32(self.rights, 0, guild_right::all);
        io.string(self.name, max_rank_name_bytes);
        io.u32(self.bank_money_per_day);
        io.list(self.bank_tabs, max_bank_tabs);
    }
    friend bool operator==(GuildRank const&, GuildRank const&) = default;
};

// A member, online or not: its rank and notes, and what the roster shows of it while it is offline (its summary at
// the store; an online member's comes from presence).
struct GuildMember
{
    std::uint32_t character = limits::min_character;
    std::uint8_t rank = 0;
    std::string public_note{};
    std::string officer_note{};
    std::string name{};
    std::uint8_t level = 1;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    std::uint32_t zone = 0;
    std::int64_t logout_at = 0; // Unix seconds; 0: unknown

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.rank);
        io.string(self.public_note, max_guild_note_bytes);
        io.string(self.officer_note, max_guild_note_bytes);
        io.string(self.name, max_name_bytes);
        io.u8(self.level);
        io.u8(self.class_id);
        io.u8(self.gender);
        io.u32(self.zone);
        io.i64(self.logout_at);
    }
    friend bool operator==(GuildMember const&, GuildMember const&) = default;
};

// A guild as the store holds it, at `version`: its texts, its ranks and every member, online or not.
struct GuildMirror
{
    std::uint32_t guild = 1;
    std::uint64_t version = 1;
    std::uint32_t leader = limits::min_character;
    std::vector<GuildRank> ranks;
    std::vector<GuildMember> members;
    std::string name{};
    std::string motd{};
    std::string info{};
    std::int64_t created_at = 0; // Unix seconds

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.u32(self.leader, limits::min_character, limits::max_character);
        io.list(self.ranks, max_guild_ranks);
        io.list(self.members, max_guild_members);
        io.string(self.name, max_guild_name_bytes);
        io.string(self.motd, max_guild_motd_bytes);
        io.string(self.info, max_guild_info_bytes);
        io.i64(self.created_at);
    }
    friend bool operator==(GuildMirror const&, GuildMirror const&) = default;
};

// The reply to MirrorLoad.
struct MirrorLoaded
{
    std::vector<SocialProfile> profiles;  // one per character asked
    std::vector<GroupMirror> groups;      // the groups named whose version differs from the one held
    std::vector<GuildMirror> guilds;      // likewise
    std::vector<std::uint32_t> gone_groups; // named, but no longer exist (disbanded)
    std::vector<std::uint32_t> gone_guilds;

    static void fields(auto& self, auto& io)
    {
        io.list(self.profiles, max_mirror_characters);
        io.list(self.groups, max_mirror_objects);
        io.list(self.guilds, max_mirror_objects);
        io.list(self.gone_groups, max_mirror_objects);
        io.list(self.gone_guilds, max_mirror_objects);
    }
    friend bool operator==(MirrorLoaded const&, MirrorLoaded const&) = default;
};

// The social service → the store (read): the profiles of `characters`, and the snapshots of the groups and guilds named whose
// current version is not the one held. A character, group or guild of another realm is not found there. the social service
// asks at most mirror_load_characters, mirror_load_groups and mirror_load_guilds at a time.
struct MirrorLoad
{
    static constexpr Opcode opcode{0x1801};
    static constexpr MessageClass message_class = MessageClass::read;
    static constexpr Priority message_priority = Priority::p1; // in one order with the edits
    using Reply = MirrorLoaded;

    std::uint8_t realm = min_realm;
    std::vector<std::uint32_t> characters;
    std::vector<MirrorVersion> groups;
    std::vector<MirrorVersion> guilds;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.list(self.characters, max_mirror_characters);
        io.list(self.groups, max_mirror_objects);
        io.list(self.guilds, max_mirror_objects);
    }
    friend bool operator==(MirrorLoad const&, MirrorLoad const&) = default;
};

// What changed in a group (GroupChanged::change); the values are the new ones (absolute, as in a difference).
enum class GroupChange : std::uint8_t
{
    joined,    // `character` joined, in `subgroup` with `flags`
    left,      // `character` left (or was removed)
    leader,    // `character` leads now
    member,    // `character`'s subgroup and flags are now `subgroup` and `flags`
    raid,      // the group is a raid now (`raid`), or a party again
    disbanded, // the group is no more: `character` left it when it had two (0: its leader, or the store, ended it), put out by `actor`
    loot,      // the loot rules are `loot_method`, `loot_threshold`, and the master looter `character` (0: none)
    difficulty, // the difficulties are `dungeon_difficulty` and `raid_difficulty`
    renamed,    // `character` is called `name` now
};

// The store → the social service (state): one change of one group, after its commit. `version` is the group's after the change:
// the one held plus one applies; older is ignored; a gap reloads the group.
struct GroupChanged
{
    static constexpr Opcode opcode{0x1881};
    static constexpr MessageClass message_class = MessageClass::state;
    static constexpr Priority message_priority = Priority::p1; // in one order with the edits

    std::uint8_t realm = min_realm;
    std::uint32_t group = 1;
    std::uint64_t version = 1;
    GroupChange change = GroupChange::joined;
    std::uint32_t character = 0; // joined, left, disbanded, leader, member, loot, renamed
    std::uint8_t subgroup = 0;   // joined, member
    std::uint8_t flags = 0;      // joined, member: group_member bits
    bool raid = false;           // raid
    LootMethod loot_method = LootMethod::group; // loot
    std::uint8_t loot_threshold = min_loot_threshold;
    std::uint8_t dungeon_difficulty = 0;        // difficulty
    std::uint8_t raid_difficulty = 0;
    std::uint32_t actor = 0;     // left, disbanded: who removed the character (0: it left, or the store itself)
    std::string name{};          // joined, renamed: the character's name

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.group, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.enumeration(self.change, GroupChange::renamed);
        io.u32(self.character, 0, limits::max_character);
        io.u8(self.subgroup);
        io.u8(self.flags, 0, group_member::all);
        io.boolean(self.raid);
        io.enumeration(self.loot_method, LootMethod::need_before_greed);
        io.u8(self.loot_threshold);
        io.u8(self.dungeon_difficulty);
        io.u8(self.raid_difficulty);
        io.u32(self.actor, 0, limits::max_character);
        io.string(self.name, max_name_bytes);
    }
    friend bool operator==(GroupChanged const&, GroupChanged const&) = default;
};

// What changed in a guild (GuildChanged::change).
enum class GuildChange : std::uint8_t
{
    joined,       // `character` joined at `rank` (`member`: its record)
    left,         // `character` left (or was removed: `actor` is who removed it)
    member_rank,  // `character` is at `rank` now (promoted, demoted)
    rank_rights,  // `rank` has `rights` and the name `text` now (a rank added, or edited)
    rank_removed, // `rank` is no more (no member holds it)
    leader,       // `character` is the guild master now (its rank changes come as member_rank)
    disbanded,    // the guild is no more
    motd,         // the message of the day is `text`
    info,         // the information text is `text`
    public_note,  // `character`'s public note is `text`
    officer_note, // `character`'s officer note is `text`
    rank_bank,    // `rank`'s bank allowance: on `tab`, `rights` (guild_bank_right) and `amount` items per day; or, with
                  // tab bank_no_tab, `amount` money per day
    renamed,      // `character` is called `text` now
};

// The store → the social service (state): one change of one guild, after its commit; numbered as GroupChanged. `actor`: the
// member whose command made it (0: the store itself, an administrator), for the events the members are told.
struct GuildChanged
{
    static constexpr Opcode opcode{0x1882};
    static constexpr MessageClass message_class = MessageClass::state;
    static constexpr Priority message_priority = Priority::p1; // in one order with the edits

    std::uint8_t realm = min_realm;
    std::uint32_t guild = 1;
    std::uint64_t version = 1;
    GuildChange change = GuildChange::joined;
    std::uint32_t character = 0; // joined, left, member_rank, leader, public_note, officer_note, renamed
    std::uint8_t rank = 0;       // joined, member_rank, rank_rights, rank_removed
    std::uint32_t rights = 0;    // rank_rights: guild_right bits
    std::uint32_t actor = 0;
    std::string text{};          // rank_rights (the rank's name), motd, info, public_note, officer_note, renamed
    GuildMember member{};        // joined
    std::uint8_t tab = 0;        // rank_bank
    std::uint32_t amount = 0;    // rank_bank

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.enumeration(self.change, GuildChange::renamed);
        io.u32(self.character, 0, limits::max_character);
        io.u8(self.rank);
        io.u32(self.rights, 0, guild_right::all);
        io.u32(self.actor, 0, limits::max_character);
        io.string(self.text, max_guild_text_bytes);
        io.object(self.member);
        io.u8(self.tab);
        io.u32(self.amount);
    }
    friend bool operator==(GuildChanged const&, GuildChanged const&) = default;
};

// --- Guild management -----------------------------------------------------------------------------------

// What GuildEdit does. `actor` is the member who asks (its rights are checked against its rank), `target` the member
// it is about. The store decides in its transaction: a refusal changed nothing.
enum class GuildOp : std::uint8_t
{
    join,         // `target` (in no guild) joins at the lowest rank, invited by `actor` (right `invite`)
    leave,        // `actor` leaves; the guild master only alone, and the guild is then disbanded
    remove,       // `actor` removes `target`, of a lower rank (right `remove`)
    promote,      // `target`, of a rank at least two below `actor`'s, one rank up (right `promote`)
    demote,       // `target`, of a lower rank, one rank down; never below the lowest (right `demote`)
    set_leader,   // the guild master hands the guild to `target`; it goes to rank 1
    motd,         // `text` (right `set_motd`)
    info,         // `text` (right `edit_info`)
    public_note,  // `target`'s, `text` (right `edit_public_note`)
    officer_note, // `target`'s, `text` (right `edit_officer_note`)
    rank_add,     // the guild master adds a rank below the others, named `text`, with the member's rights
    rank_edit,    // the guild master renames `rank` to `text` and gives it `rights` (rank 0 keeps every right)
    rank_delete,  // the guild master deletes the lowest rank, which nobody holds, down to 5 ranks
    disband,      // the guild master disbands the guild
    rank_bank,    // the guild master sets `rank`'s bank allowance: on `tab` (one the guild bought), `rights`
                  // (guild_bank_right) and `amount` items per day; with tab bank_no_tab, `amount` money per day
};

enum class GuildResult : std::uint8_t
{
    ok,
    version_conflict, // the guild changed since `version`: nothing written (`version` in the reply is the current)
    not_found,        // no such guild on the realm
    not_in_guild,     // the actor is not a member
    target_not_found, // no such character on the realm
    target_not_in_guild, // the target is not a member of this guild
    already_in_guild, // join: the target has a guild
    no_rights,        // the actor's rank may not
    rank_too_high,    // the target's rank is too high for the actor (or the actor itself)
    rank_too_low,     // demote: the target is at the lowest rank
    leader_leave,     // the guild master leaves while others remain: hand the guild over, or disband it
    ranks_locked,     // rank_add beyond 10 ranks, rank_delete down to 5 or of a rank someone holds
    invalid,          // a text too long, a rank that does not exist
    unavailable,      // the store cannot write now: ask again with the same key
};

// The social service → the store: one guild command, checked against the guild's `version` (compare-and-set). The reply
// comes after the commit; a retry of the same key within 10 minutes gets the same result.
struct GuildEditResult
{
    GuildResult result = GuildResult::ok;
    std::uint64_t version = 0; // the guild's after the edit (refused: its current; 0: none)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, GuildResult::unavailable);
        io.u64(self.version);
    }
    friend bool operator==(GuildEditResult const&, GuildEditResult const&) = default;
};

struct GuildEdit
{
    static constexpr Opcode opcode{0x1802};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = GuildEditResult;

    std::uint64_t key = limits::min_key;
    std::uint8_t realm = min_realm;
    std::uint32_t guild = 1;
    std::uint64_t version = 1;
    GuildOp op = GuildOp::motd;
    std::uint32_t actor = limits::min_character;
    std::uint32_t target = 0;
    std::uint8_t rank = 0;
    std::uint32_t rights = 0;
    std::string text;
    std::uint8_t tab = 0;     // rank_bank
    std::uint32_t amount = 0; // rank_bank

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.guild, 1, 0xFFFFFFFF);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.enumeration(self.op, GuildOp::rank_bank);
        io.u32(self.actor, limits::min_character, limits::max_character);
        io.u32(self.target, 0, limits::max_character);
        io.u8(self.rank);
        io.u32(self.rights, 0, guild_right::all);
        io.string(self.text, max_guild_text_bytes);
        io.u8(self.tab);
        io.u32(self.amount);
    }
    friend bool operator==(GuildEdit const&, GuildEdit const&) = default;
};

// One entry of a guild's log (the table guild_event): what the game shows in its guild log.
enum class GuildLogKind : std::uint8_t
{
    invited,  // `actor` invited `target`
    joined,   // `target` joined
    promoted, // `actor` promoted `target` to `rank`
    demoted,  // `actor` demoted `target` to `rank`
    removed,  // `actor` removed `target`
    left,     // `target` left
};

struct GuildLogEntry
{
    GuildLogKind kind = GuildLogKind::joined;
    std::uint32_t actor = 0;
    std::uint32_t target = 0;
    std::uint8_t rank = 0;
    std::int64_t at = 0; // Unix seconds

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.kind, GuildLogKind::left);
        io.u32(self.actor, 0, limits::max_character);
        io.u32(self.target, 0, limits::max_character);
        io.u8(self.rank);
        io.i64(self.at);
    }
    friend bool operator==(GuildLogEntry const&, GuildLogEntry const&) = default;
};

struct GuildLog
{
    bool found = false;
    std::vector<GuildLogEntry> entries; // the newest last, at most max_guild_log

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.found);
        io.list(self.entries, max_guild_log);
    }
    friend bool operator==(GuildLog const&, GuildLog const&) = default;
};

// The social service → the store (read): the guild's log.
struct GuildLogQuery
{
    static constexpr Opcode opcode{0x1803};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = GuildLog;

    std::uint8_t realm = min_realm;
    std::uint32_t guild = 1;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.guild, 1, 0xFFFFFFFF);
    }
    friend bool operator==(GuildLogQuery const&, GuildLogQuery const&) = default;
};

// The family, for Registry.h.
using SocialStoreFamily = TypeList<MirrorVersion, SocialProfile, GroupMember, GroupMirror, GuildRank, GuildMember,
                                   GuildRankTab, GuildMirror, MirrorLoaded, MirrorLoad, GroupChanged, GuildChanged, GuildEditResult,
                                   GuildEdit, GuildLogEntry, GuildLog, GuildLogQuery>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::GroupChange change) noexcept
{
    switch (change)
    {
    case msg::GroupChange::joined: return "joined";
    case msg::GroupChange::left: return "left";
    case msg::GroupChange::leader: return "leader";
    case msg::GroupChange::member: return "member";
    case msg::GroupChange::raid: return "raid";
    case msg::GroupChange::disbanded: return "disbanded";
    case msg::GroupChange::loot: return "loot";
    case msg::GroupChange::difficulty: return "difficulty";
    case msg::GroupChange::renamed: return "renamed";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GuildChange change) noexcept
{
    switch (change)
    {
    case msg::GuildChange::joined: return "joined";
    case msg::GuildChange::left: return "left";
    case msg::GuildChange::member_rank: return "member_rank";
    case msg::GuildChange::rank_rights: return "rank_rights";
    case msg::GuildChange::rank_removed: return "rank_removed";
    case msg::GuildChange::leader: return "leader";
    case msg::GuildChange::disbanded: return "disbanded";
    case msg::GuildChange::motd: return "motd";
    case msg::GuildChange::info: return "info";
    case msg::GuildChange::public_note: return "public_note";
    case msg::GuildChange::officer_note: return "officer_note";
    case msg::GuildChange::rank_bank: return "rank_bank";
    case msg::GuildChange::renamed: return "renamed";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GuildOp op) noexcept
{
    switch (op)
    {
    case msg::GuildOp::join: return "join";
    case msg::GuildOp::leave: return "leave";
    case msg::GuildOp::remove: return "remove";
    case msg::GuildOp::promote: return "promote";
    case msg::GuildOp::demote: return "demote";
    case msg::GuildOp::set_leader: return "set_leader";
    case msg::GuildOp::motd: return "motd";
    case msg::GuildOp::info: return "info";
    case msg::GuildOp::public_note: return "public_note";
    case msg::GuildOp::officer_note: return "officer_note";
    case msg::GuildOp::rank_add: return "rank_add";
    case msg::GuildOp::rank_edit: return "rank_edit";
    case msg::GuildOp::rank_delete: return "rank_delete";
    case msg::GuildOp::disband: return "disband";
    case msg::GuildOp::rank_bank: return "rank_bank";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GuildResult result) noexcept
{
    switch (result)
    {
    case msg::GuildResult::ok: return "ok";
    case msg::GuildResult::version_conflict: return "version_conflict";
    case msg::GuildResult::not_found: return "not_found";
    case msg::GuildResult::not_in_guild: return "not_in_guild";
    case msg::GuildResult::target_not_found: return "target_not_found";
    case msg::GuildResult::target_not_in_guild: return "target_not_in_guild";
    case msg::GuildResult::already_in_guild: return "already_in_guild";
    case msg::GuildResult::no_rights: return "no_rights";
    case msg::GuildResult::rank_too_high: return "rank_too_high";
    case msg::GuildResult::rank_too_low: return "rank_too_low";
    case msg::GuildResult::leader_leave: return "leader_leave";
    case msg::GuildResult::ranks_locked: return "ranks_locked";
    case msg::GuildResult::invalid: return "invalid";
    case msg::GuildResult::unavailable: return "unavailable";
    }
    return "?";
}

} // namespace cm::link
