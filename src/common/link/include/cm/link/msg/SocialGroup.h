// SPDX-License-Identifier: MIT
// Groups. Neutral both ways: the relay decodes its client's group requests into a GroupCommand and renders each GroupEvent into its
// client's packets; the map produces a member's stats as a neutral record. A realm of any version uses these messages:
// what a version lacks (difficulties in 1.12.1, the raid difficulty before 3.3.5a) is refused by the social service from the
// realm's expansion, never by a constant of one version.
//
//   relay → the social service    GroupCommand (stream): a verb, its target (a name as typed, or a GUID), its arguments
//   the social service → relay    GroupEvent (stream): a command's result, an invitation, the group's list, a member's stats,
//                        a ready check, raid icons, a roll, a minimap ping
//   map → the social service      GroupMemberStats (stream): a member's stats, at most one every 5 s per member, with the
//                        members the map already served itself (those it shows the member to)
//   the social service → the store GroupEdit → GroupEditResult: one durable change of a group, at the version the social service
//                        checked (compare-and-set); the store decides again in its transaction
//
// Who decides: the social service hears the players. It keeps what is volatile (invitations in progress, ready checks, raid
// icons, the members' last stats; lost at its restart) and checks a command quickly on its mirror;
// the store keeps the group itself (party, party_member) and decides in its transaction: the actor's place (leader,
// assistant), the group's size (5, or 40 in a raid; 5 per subgroup), one group per character. The members learn a
// change when the store's GroupChanged comes back (msg/SocialStore.h), never before; their maps by the store's
// Notice{group_changed}.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/link/msg/StoreData.h> // max_name_bytes

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

// The sizes every version of the client knows.
inline constexpr std::size_t party_size = 5;    // a party
inline constexpr std::size_t raid_size = 40;    // a raid
inline constexpr std::size_t subgroup_size = 5; // a raid's subgroup
inline constexpr std::uint8_t subgroup_count = 8;
inline constexpr std::uint8_t raid_icon_count = 8;  // the target icons: 0 to 7
inline constexpr std::uint8_t raid_icon_list = 0xFF; // GroupCommand::icon: asks for the icons set
inline constexpr std::uint32_t max_roll = 10'000;   // the highest bound of a roll
inline constexpr std::size_t max_stats_auras = 255; // the auras one stats record lists (per unit)
// The highest difficulties a realm may set (neutral numbers, the game's: dungeons normal 0 and heroic 1; raids 0-3).
inline constexpr std::uint8_t max_dungeon_difficulty = 1;
inline constexpr std::uint8_t max_raid_difficulty = 3;

// Who hears the answers to a ready check, by the realm's game version (the three cmangos cores agree; the start goes to
// the whole group in every version): 1.12.1, the leader alone (MSG_RAID_READY_CHECK); from 2.4.3, the leader and the
// assistants (MSG_RAID_READY_CHECK_CONFIRM).
[[nodiscard]] constexpr bool ready_answers_to_assistants(Expansion expansion) noexcept
{
    return expansion != Expansion::classic;
}

// Who leaves the game is out of its party: 1.12.1 and 2.4.3. In 3.3.5a it stays, shown offline. In a raid everybody stays, in the three;
// and so does, everywhere, one who did not leave but was cut (Difference::quit). The store does it, with the last write of the character:
// so it is right whoever else is away, or falls, at that moment.
[[nodiscard]] constexpr bool who_quits_leaves_its_party(Expansion expansion) noexcept
{
    return expansion != Expansion::wotlk;
}

// --- the social service → the store: the durable changes --------------------------------------------------------------

// What GroupEdit does. `actor` is the member who asks (0: the social service itself, for a leader offline too long, or an invitation
// made by one who could), `target` the member it is about.
enum class GroupOp : std::uint8_t
{
    create,     // `actor` (in no group) leads a new party with `target` (in no group): it accepted the invitation
    join,       // `target` (in no group) joins, invited by `actor` (the leader, or an assistant of a raid; 0: one who was, then)
    leave,      // `actor` leaves (`target`: the new leader the social service proposes when the leader leaves; 0: the store's)
    remove,     // `actor` (the leader, or an assistant of a raid) removes `target` (not the leader)
    set_leader, // `actor` (the leader; 0: the social service) hands the lead to `target`
    loot,       // the leader sets `loot_method`, `loot_threshold` and the master looter `looter`
    raid,       // the leader makes the party a raid
    subgroup,   // the leader or an assistant moves `target` to `subgroup` (a raid)
    swap,       // the leader or an assistant swaps the subgroups of `target` and `other` (a raid)
    assistant,  // the leader makes `target` an assistant (`on`), or no more (a raid)
    role,       // the leader or an assistant gives `target` the role `flags` (main tank, main assist; `on`): one
                // member at most holds each role
    difficulty, // the leader sets the dungeon and raid difficulties
    disband,    // the leader (0: the social service, the store) disbands the group
};

enum class GroupResult : std::uint8_t
{
    ok,
    version_conflict,    // the group changed since `version`: nothing written (`version` in the reply is the current)
    not_found,           // no such group on the realm
    not_in_group,        // the actor is not a member (create: the actor already has a group of its own)
    target_not_found,    // no such character on the realm
    target_not_in_group, // the target is not a member of this group
    already_in_group,    // create, join: the target has a group
    not_leader,          // the actor may not (not the leader, nor an assistant where one may)
    full,                // 5 in a party, 40 in a raid
    subgroup_full,       // 5 in a subgroup
    not_raid,            // a raid's command in a party, or `raid` of a raid
    invalid,             // a value out of bounds, the actor itself as target
    unavailable,         // the store cannot write now: ask again with the same key
};

struct GroupEditResult
{
    GroupResult result = GroupResult::ok;
    std::uint32_t group = 0;   // the group (create: the new one; 0: none, or disbanded)
    std::uint64_t version = 0; // its version after the edit (refused: its current; 0: none)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, GroupResult::unavailable);
        io.u32(self.group);
        io.u64(self.version);
    }
    friend bool operator==(GroupEditResult const&, GroupEditResult const&) = default;
};

// The social service → the store: one group command, checked against the group's `version` (compare-and-set; 0: create,
// join and leave, whose rules the store checks whole). The reply comes after the commit, the changes (GroupChanged)
// before it; a retry of the same key within 10 minutes gets the same result.
struct GroupEdit
{
    static constexpr Opcode opcode{0x1820};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = GroupEditResult;

    std::uint64_t key = limits::min_key;
    std::uint8_t realm = min_realm;
    std::uint32_t group = 0;
    std::uint64_t version = 0;
    GroupOp op = GroupOp::leave;
    std::uint32_t actor = 0;
    std::uint32_t target = 0;
    std::uint32_t other = 0;    // swap
    std::uint8_t subgroup = 0;  // subgroup
    std::uint8_t flags = 0;     // role: group_member::main_tank or main_assist
    bool on = true;             // assistant, role
    LootMethod loot_method = LootMethod::group;
    std::uint8_t loot_threshold = min_loot_threshold;
    std::uint32_t looter = 0;   // loot: the master looter (method master), a member
    std::uint8_t dungeon_difficulty = 0;
    std::uint8_t raid_difficulty = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.group);
        io.u64(self.version);
        io.enumeration(self.op, GroupOp::disband);
        io.u32(self.actor, 0, limits::max_character);
        io.u32(self.target, 0, limits::max_character);
        io.u32(self.other, 0, limits::max_character);
        io.u8(self.subgroup, 0, subgroup_count - 1);
        io.u8(self.flags, 0, group_member::all);
        io.boolean(self.on);
        io.enumeration(self.loot_method, LootMethod::need_before_greed);
        io.u8(self.loot_threshold);
        io.u32(self.looter, 0, limits::max_character);
        io.u8(self.dungeon_difficulty, 0, max_dungeon_difficulty);
        io.u8(self.raid_difficulty, 0, max_raid_difficulty);
    }
    friend bool operator==(GroupEdit const&, GroupEdit const&) = default;
};

// --- A member's stats ------------------------------------------------------------------

// Which fields of MemberStats are present (MemberStats::mask). Values are absolute: a record merges into the last.
namespace member_stat
{
inline constexpr std::uint32_t status = 0x01;
inline constexpr std::uint32_t health = 0x02;
inline constexpr std::uint32_t max_health = 0x04;
inline constexpr std::uint32_t power_type = 0x08;
inline constexpr std::uint32_t power = 0x10;
inline constexpr std::uint32_t max_power = 0x20;
inline constexpr std::uint32_t level = 0x40;
inline constexpr std::uint32_t zone = 0x80;
inline constexpr std::uint32_t position = 0x100;
inline constexpr std::uint32_t auras = 0x200;
inline constexpr std::uint32_t pet_guid = 0x400;
inline constexpr std::uint32_t pet_name = 0x800;
inline constexpr std::uint32_t pet_display = 0x1000;
inline constexpr std::uint32_t pet_health = 0x2000;
inline constexpr std::uint32_t pet_max_health = 0x4000;
inline constexpr std::uint32_t pet_power_type = 0x8000;
inline constexpr std::uint32_t pet_power = 0x10000;
inline constexpr std::uint32_t pet_max_power = 0x20000;
inline constexpr std::uint32_t pet_auras = 0x40000;
inline constexpr std::uint32_t all = 0x7FFFF;
} // namespace member_stat

// How a member is (MemberStats::status): the game's bits, the same in the three versions (1.12.1's client is given the low eight).
namespace member_status
{
inline constexpr std::uint16_t online = 0x01;
inline constexpr std::uint16_t pvp = 0x02;
inline constexpr std::uint16_t dead = 0x04;
inline constexpr std::uint16_t ghost = 0x08; // never dead besides
inline constexpr std::uint16_t ffa_pvp = 0x10;
inline constexpr std::uint16_t afk = 0x40;
inline constexpr std::uint16_t dnd = 0x80;
} // namespace member_status

// A member's stats: the fields named by `mask`, the others meaningless. The pet's GUID is the map's (on the wire).
struct MemberStats
{
    std::uint32_t mask = 0;
    std::uint16_t status = 0; // member_status; 0: it does not play
    std::uint32_t health = 0;
    std::uint32_t max_health = 0;
    std::uint8_t power_type = 0;
    std::uint32_t power = 0;
    std::uint32_t max_power = 0;
    std::uint8_t level = 0;
    std::uint32_t zone = 0;
    float x = 0;
    float y = 0;
    std::vector<std::uint32_t> auras; // spell ids
    std::uint64_t pet_guid = 0;
    std::string pet_name{};
    std::uint32_t pet_display = 0;
    std::uint32_t pet_health = 0;
    std::uint32_t pet_max_health = 0;
    std::uint8_t pet_power_type = 0;
    std::uint32_t pet_power = 0;
    std::uint32_t pet_max_power = 0;
    std::vector<std::uint32_t> pet_auras;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.mask, 0, member_stat::all);
        io.u16(self.status);
        io.u32(self.health);
        io.u32(self.max_health);
        io.u8(self.power_type);
        io.u32(self.power);
        io.u32(self.max_power);
        io.u8(self.level);
        io.u32(self.zone);
        io.f32(self.x);
        io.f32(self.y);
        io.list(self.auras, max_stats_auras);
        io.u64(self.pet_guid);
        io.string(self.pet_name, max_name_bytes);
        io.u32(self.pet_display);
        io.u32(self.pet_health);
        io.u32(self.pet_max_health);
        io.u8(self.pet_power_type);
        io.u32(self.pet_power);
        io.u32(self.pet_max_power);
        io.list(self.pet_auras, max_stats_auras);
    }
    friend bool operator==(MemberStats const&, MemberStats const&) = default;
};

// Map → the social service (stream, 0x2201): a member's stats changed. The map sends at most one every 5 s per member, and
// names the members it served itself (those it shows the member to: same map, in range); the social service delivers to the
// other members in the world, and keeps the merged state for the requests. Only from the map that holds the character
// (presence); an older epoch is ignored.
struct GroupMemberStats
{
    static constexpr Opcode opcode{0x2201};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint8_t realm = min_realm;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    MemberStats stats;
    std::vector<std::uint32_t> served;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.object(self.stats);
        io.list(self.served, max_group_members);
    }
    friend bool operator==(GroupMemberStats const&, GroupMemberStats const&) = default;
};

// --- relay ↔ the social service: the management and the life of the group -------------------------------------------

enum class GroupVerb : std::uint8_t
{
    invite,             // `target`, by name
    accept,             // the invitation in progress
    decline,            // likewise
    uninvite,           // `guid` (`target`: why, for a vote of the dungeon finder), or `target` by name
    leave,              // the asker leaves (the client's "disband" of a party it leaves too)
    set_leader,         // `guid`, or `target`
    loot,               // `loot_method`, `loot_threshold`, `looter` (by GUID: method master)
    convert_to_raid,
    change_subgroup,    // `guid` (or `target`) to `subgroup`
    swap_subgroup,      // `guid` and `other`
    set_assistant,      // `guid` (or `target`), `on`
    set_role,           // `guid`, `role` (main tank or main assist), `on`
    difficulty,         // `dungeon_difficulty`, `raid_difficulty`
    disband,            // the leader disbands the group
    ready_check,        // the leader or an assistant asks every member (30 s)
    ready_check_answer, // `on`: ready or not
    raid_icon,          // `icon` (0-7) on `icon_target` (0: cleared); icon 0xFF: the icons set
    roll,               // between `min` and `max` (at most 10 000), drawn by the social service
    ping,               // the minimap at `x`, `y`: to the members on the asker's map
    member_stats,       // the stats of `guid`, as last known ("offline" when it is not in the world)
    list,               // the group's list again
};

// relay → the social service (stream, 0x2005): a session's group request.
struct GroupCommand
{
    static constexpr Opcode opcode{0x2005};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    GroupVerb verb = GroupVerb::list;
    std::string target;      // a character's name as typed
    std::uint32_t guid = 0;  // a character by GUID (0: by `target`)
    std::uint32_t other = 0; // swap_subgroup
    std::uint8_t subgroup = 0;
    std::uint8_t role = 0;   // group_member::main_tank or main_assist
    bool on = true;
    LootMethod loot_method = LootMethod::group;
    std::uint8_t loot_threshold = min_loot_threshold;
    std::uint32_t looter = 0;
    std::uint8_t dungeon_difficulty = 0;
    std::uint8_t raid_difficulty = 0;
    std::uint8_t icon = 0;
    std::uint64_t icon_target = 0; // a unit of the asker's map, by its GUID there
    std::uint32_t min = 0;
    std::uint32_t max = 0;
    float x = 0;
    float y = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, GroupVerb::list);
        io.string(self.target, max_chat_target);
        io.u32(self.guid, 0, limits::max_character);
        io.u32(self.other, 0, limits::max_character);
        io.u8(self.subgroup);
        io.u8(self.role, 0, group_member::all);
        io.boolean(self.on);
        io.enumeration(self.loot_method, LootMethod::need_before_greed);
        io.u8(self.loot_threshold);
        io.u32(self.looter, 0, limits::max_character);
        io.u8(self.dungeon_difficulty);
        io.u8(self.raid_difficulty);
        io.u8(self.icon);
        io.u64(self.icon_target);
        io.u32(self.min);
        io.u32(self.max);
        io.f32(self.x);
        io.f32(self.y);
    }
    friend bool operator==(GroupCommand const&, GroupCommand const&) = default;
};

enum class GroupEventKind : std::uint8_t
{
    result,               // a command's outcome: `verb`, `code`, `name` (the target's)
    invited,              // to the invitee: `actor` invites it (`group` its group, empty if none yet); `code` already_in_group: it tried to
    declined,             // to the inviter: `target` declined
    list,                 // `group`: the whole group, after every change and to a member coming into the world
    left,                 // to a member that is no more in the group (`actor`: who removed it; 0: it left)
    disbanded,            // the group is no more
    leader_changed,       // `target` leads now
    stats,                // `target`'s `stats`: what changed, to the other members; `full`, all that is known, to the one who asked
    ready_check,          // `actor` asks; `seconds` to answer
    ready_check_answer,   // `target` is ready (`ready`) or not; a member not in the world is not
    ready_check_finished, // the check is over
    raid_icon,            // `actor` set `icon` on `icon_target` (0: cleared)
    raid_icons,           // `icons`: every icon set
    roll,                 // `actor` rolled `roll` between `min` and `max`
    ping,                 // `actor` pinged the minimap at `x`, `y`
};

// A command's outcome (GroupEvent::code): neutral, the relay renders its client's.
enum class GroupCode : std::uint8_t
{
    ok,
    player_not_found,    // `name`: no such character in the world
    not_in_group,        // the asker has no group
    target_not_in_group, // `name` is not a member
    already_in_group,    // `name` has a group
    already_invited,     // `name` has an invitation in progress
    no_invitation,       // accept, decline: none in progress
    not_leader,          // the asker may not
    full,
    subgroup_full,
    not_raid,            // a raid's command in a party
    not_allied,          // `name` is of the other faction, on a realm that keeps them apart
    ignoring_you,        // `name` ignores the asker
    raid_level,          // `name` is below the level of the raids, and does not let itself be invited to one
    invalid,             // a value out of bounds, the asker itself
    busy,                // the group changed meanwhile: try again
    unavailable,         // the social service or the store cannot do it now: try again
};

// A name in an event: the character, and its name (empty when not known).
struct GroupName
{
    std::uint32_t character = 0;
    std::string name;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, 0, limits::max_character);
        io.string(self.name, max_name_bytes);
    }
    friend bool operator==(GroupName const&, GroupName const&) = default;
};

// A member as the group's list shows it (Group).
struct GroupViewMember
{
    std::uint32_t character = limits::min_character;
    std::string name;
    bool online = false;
    std::uint8_t subgroup = 0;
    std::uint8_t flags = 0; // group_member bits: assistant, main tank, main assist
    std::uint8_t dungeon_roles = 0; // what it plays, in a party of the dungeon finder

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.string(self.name, max_name_bytes);
        io.boolean(self.online);
        io.u8(self.subgroup);
        io.u8(self.flags, 0, group_member::all);
        io.u8(self.dungeon_roles);
    }
    friend bool operator==(GroupViewMember const&, GroupViewMember const&) = default;
};

// The group as its members see it. The relay renders it per client (each client's list leaves itself out).
struct GroupView
{
    std::uint32_t group = 0; // 0: none
    bool raid = false;
    std::uint32_t leader = 0;
    LootMethod loot_method = LootMethod::group;
    std::uint8_t loot_threshold = min_loot_threshold;
    std::uint32_t looter = 0;
    std::uint8_t dungeon_difficulty = 0;
    std::uint8_t raid_difficulty = 0;
    std::uint32_t dungeon = 0; // a party of the dungeon finder: for this one, as its client names it; 0: any other
    std::vector<GroupViewMember> members;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.group);
        io.boolean(self.raid);
        io.u32(self.leader, 0, limits::max_character);
        io.enumeration(self.loot_method, LootMethod::need_before_greed);
        io.u8(self.loot_threshold);
        io.u32(self.looter, 0, limits::max_character);
        io.u8(self.dungeon_difficulty);
        io.u8(self.raid_difficulty);
        io.u32(self.dungeon);
        io.list(self.members, max_group_members);
    }
    friend bool operator==(GroupView const&, GroupView const&) = default;
};

struct RaidIcon
{
    std::uint8_t icon = 0;
    std::uint64_t target = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.icon, 0, raid_icon_count - 1);
        io.u64(self.target);
    }
    friend bool operator==(RaidIcon const&, RaidIcon const&) = default;
};

// the social service → relay (stream, 0x2086): one group event for `sessions` (one copy per relay).
struct GroupEvent
{
    static constexpr Opcode opcode{0x2086};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    GroupEventKind kind = GroupEventKind::result;
    GroupVerb verb = GroupVerb::list; // result
    GroupCode code = GroupCode::ok;   // result, invited
    std::string name;                 // result: the name it is about
    GroupName actor;
    GroupName target;
    GroupView group;                  // list, invited
    MemberStats stats;                // stats
    bool full = false;                // stats
    bool ready = false;               // ready_check_answer
    std::uint32_t seconds = 0;        // ready_check
    std::uint8_t icon = 0;            // raid_icon
    std::uint64_t icon_target = 0;    // raid_icon
    std::vector<RaidIcon> icons;      // raid_icons
    std::uint32_t min = 0;            // roll
    std::uint32_t max = 0;
    std::uint32_t roll = 0;
    float x = 0;                      // ping
    float y = 0;

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.enumeration(self.kind, GroupEventKind::ping);
        io.enumeration(self.verb, GroupVerb::list);
        io.enumeration(self.code, GroupCode::unavailable);
        io.string(self.name, max_chat_target);
        io.object(self.actor);
        io.object(self.target);
        io.object(self.group);
        io.object(self.stats);
        io.boolean(self.full);
        io.boolean(self.ready);
        io.u32(self.seconds);
        io.u8(self.icon);
        io.u64(self.icon_target);
        io.list(self.icons, raid_icon_count);
        io.u32(self.min);
        io.u32(self.max);
        io.u32(self.roll);
        io.f32(self.x);
        io.f32(self.y);
    }
    friend bool operator==(GroupEvent const&, GroupEvent const&) = default;
};

// The family, for Registry.h.
using SocialGroupFamily = TypeList<GroupEditResult, GroupEdit, MemberStats, GroupMemberStats, GroupCommand, GroupName,
                                   GroupViewMember, GroupView, RaidIcon, GroupEvent>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::GroupOp op) noexcept
{
    switch (op)
    {
    case msg::GroupOp::create: return "create";
    case msg::GroupOp::join: return "join";
    case msg::GroupOp::leave: return "leave";
    case msg::GroupOp::remove: return "remove";
    case msg::GroupOp::set_leader: return "set_leader";
    case msg::GroupOp::loot: return "loot";
    case msg::GroupOp::raid: return "raid";
    case msg::GroupOp::subgroup: return "subgroup";
    case msg::GroupOp::swap: return "swap";
    case msg::GroupOp::assistant: return "assistant";
    case msg::GroupOp::role: return "role";
    case msg::GroupOp::difficulty: return "difficulty";
    case msg::GroupOp::disband: return "disband";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GroupResult result) noexcept
{
    switch (result)
    {
    case msg::GroupResult::ok: return "ok";
    case msg::GroupResult::version_conflict: return "version_conflict";
    case msg::GroupResult::not_found: return "not_found";
    case msg::GroupResult::not_in_group: return "not_in_group";
    case msg::GroupResult::target_not_found: return "target_not_found";
    case msg::GroupResult::target_not_in_group: return "target_not_in_group";
    case msg::GroupResult::already_in_group: return "already_in_group";
    case msg::GroupResult::not_leader: return "not_leader";
    case msg::GroupResult::full: return "full";
    case msg::GroupResult::subgroup_full: return "subgroup_full";
    case msg::GroupResult::not_raid: return "not_raid";
    case msg::GroupResult::invalid: return "invalid";
    case msg::GroupResult::unavailable: return "unavailable";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GroupVerb verb) noexcept
{
    switch (verb)
    {
    case msg::GroupVerb::invite: return "invite";
    case msg::GroupVerb::accept: return "accept";
    case msg::GroupVerb::decline: return "decline";
    case msg::GroupVerb::uninvite: return "uninvite";
    case msg::GroupVerb::leave: return "leave";
    case msg::GroupVerb::set_leader: return "set_leader";
    case msg::GroupVerb::loot: return "loot";
    case msg::GroupVerb::convert_to_raid: return "convert_to_raid";
    case msg::GroupVerb::change_subgroup: return "change_subgroup";
    case msg::GroupVerb::swap_subgroup: return "swap_subgroup";
    case msg::GroupVerb::set_assistant: return "set_assistant";
    case msg::GroupVerb::set_role: return "set_role";
    case msg::GroupVerb::difficulty: return "difficulty";
    case msg::GroupVerb::disband: return "disband";
    case msg::GroupVerb::ready_check: return "ready_check";
    case msg::GroupVerb::ready_check_answer: return "ready_check_answer";
    case msg::GroupVerb::raid_icon: return "raid_icon";
    case msg::GroupVerb::roll: return "roll";
    case msg::GroupVerb::ping: return "ping";
    case msg::GroupVerb::member_stats: return "member_stats";
    case msg::GroupVerb::list: return "list";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GroupEventKind kind) noexcept
{
    switch (kind)
    {
    case msg::GroupEventKind::result: return "result";
    case msg::GroupEventKind::invited: return "invited";
    case msg::GroupEventKind::declined: return "declined";
    case msg::GroupEventKind::list: return "list";
    case msg::GroupEventKind::left: return "left";
    case msg::GroupEventKind::disbanded: return "disbanded";
    case msg::GroupEventKind::leader_changed: return "leader_changed";
    case msg::GroupEventKind::stats: return "stats";
    case msg::GroupEventKind::ready_check: return "ready_check";
    case msg::GroupEventKind::ready_check_answer: return "ready_check_answer";
    case msg::GroupEventKind::ready_check_finished: return "ready_check_finished";
    case msg::GroupEventKind::raid_icon: return "raid_icon";
    case msg::GroupEventKind::raid_icons: return "raid_icons";
    case msg::GroupEventKind::roll: return "roll";
    case msg::GroupEventKind::ping: return "ping";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GroupCode code) noexcept
{
    switch (code)
    {
    case msg::GroupCode::ok: return "ok";
    case msg::GroupCode::player_not_found: return "player_not_found";
    case msg::GroupCode::not_in_group: return "not_in_group";
    case msg::GroupCode::target_not_in_group: return "target_not_in_group";
    case msg::GroupCode::already_in_group: return "already_in_group";
    case msg::GroupCode::already_invited: return "already_invited";
    case msg::GroupCode::no_invitation: return "no_invitation";
    case msg::GroupCode::not_leader: return "not_leader";
    case msg::GroupCode::full: return "full";
    case msg::GroupCode::subgroup_full: return "subgroup_full";
    case msg::GroupCode::not_raid: return "not_raid";
    case msg::GroupCode::not_allied: return "not_allied";
    case msg::GroupCode::ignoring_you: return "ignoring_you";
    case msg::GroupCode::raid_level: return "raid_level";
    case msg::GroupCode::invalid: return "invalid";
    case msg::GroupCode::busy: return "busy";
    case msg::GroupCode::unavailable: return "unavailable";
    }
    return "?";
}

} // namespace cm::link
