// SPDX-License-Identifier: MIT
// Groups and raids. Only SMSG_GROUP_LIST changes what a client knows of its group; what goes with it is a line in its chat.
//
//   CMSG_GROUP_INVITE          cstring name (3.3.5a: u32 more); CMSG_GROUP_UNINVITE: cstring name
//   CMSG_GROUP_UNINVITE_GUID   u64 (3.3.5a: cstring a reason, from its last versions on)
//   CMSG_GROUP_ACCEPT          nothing (3.3.5a: u32); CMSG_GROUP_DECLINE, _DISBAND (leave), _RAID_CONVERT: nothing
//   CMSG_GROUP_SET_LEADER      u64; CMSG_REQUEST_PARTY_MEMBER_STATS: u64
//   CMSG_LOOT_METHOD           u32 method, u64 the master looter, u32 threshold
//   CMSG_GROUP_CHANGE_SUB_GROUP   cstring name, u8 subgroup; _SWAP_SUB_GROUP: cstring name, cstring name; _ASSISTANT_LEADER: u64, u8 on
//   MSG_PARTY_ASSIGNMENT       2.4.3 and later: u8 role (0: main tank, 1: main assist), u8 on, u64
//   SMSG_GROUP_INVITE          cstring who invites. 3.3.5a: u8 1 (0: "tried to invite you, but you have a group"), cstring, u32, u8 0, u32
//   SMSG_GROUP_DECLINE, SMSG_GROUP_SET_LEADER   cstring name
//   SMSG_GROUP_UNINVITE, SMSG_GROUP_DESTROYED   nothing
//   SMSG_PARTY_COMMAND_RESULT  u32 operation, cstring name, u32 result (PartyResult; 3.3.5a: u32 more)
//   SMSG_GROUP_LIST            1.12.1: u8 raid, u8 its subgroup (and 0x80: it assists), u32 n, n of (cstring name, u64, u8 plays, u8 subgroup
//                              and 0x80)
//                              2.4.3: u8 raid, u8 battleground, u8 its subgroup, u8 its flags, u64 group, u32 n, n of (cstring name, u64,
//                              u8 plays, u8 subgroup, u8 flags)
//                              3.3.5a: u8 kind (0x02: raid, 0x0C: of the dungeon finder), u8 its subgroup, u8 its flags, u8 its roles, (0x0C: u8
//                              0, 2 once its dungeon is done, u32 dungeon), u64 group, u32 counter, u32 n, n of (cstring name, u64, u8 plays,
//                              u8 subgroup, u8 flags, u8 roles)
//                              all: u64 leader; when n is not 0: u8 loot method, u64 master looter, u8 threshold, u8 difficulty of the
//                              dungeons, and in 3.3.5a u8 of the raids, u8 0
//   SMSG_PARTY_MEMBER_STATS, _FULL   see write_member_stats
//   MSG_RAID_TARGET_UPDATE     to the server: u8 icon, u64 target; or u8 0xFF: which are set? To the client: u8 all, (3.3.5a, not all: u64 who
//                              set it), pairs of u8 icon, u64 target
//   MSG_RAID_READY_CHECK       to the server: nothing (it starts), or u8 ready. To the client: u64 who asks; 1.12.1: nothing, or to the
//                              leader u64 who answers, u8 ready. MSG_RAID_READY_CHECK_CONFIRM: u64, u8 ready; _FINISHED: nothing
//   MSG_RANDOM_ROLL            u32 min, u32 max; to the client: u32 min, u32 max, u32 the number, u64 who
//   MSG_MINIMAP_PING           f32 x, f32 y; to the client: u64 who, f32 x, f32 y
//
// For who sends them:
//   - Never the client's own player in its list, and 39 others at most: the clients write past their tables. write_group_list sees to both.
//   - The counter of 3.3.5a: it drops a list whose counter is not above the last one's, for a minute. 0: it does not look.
//   - 1.12.1 and 2.4.3 keep the raid's list after SMSG_GROUP_UNINVITE or _DESTROYED: an empty SMSG_GROUP_LIST follows.
//   - Several icons on one target: taking the old one away is the server's work.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t max_group_others = 39;

namespace member_role
{
inline constexpr std::uint8_t assistant = 0x01;
inline constexpr std::uint8_t main_tank = 0x02; // 2.4.3 and later
inline constexpr std::uint8_t main_assist = 0x04;
} // namespace member_role

struct GroupLine
{
    std::string name;
    std::uint64_t guid = 0;
    bool online = false;
    std::uint8_t subgroup = 0;
    std::uint8_t flags = 0; // member_role
    std::uint8_t dungeon_roles = 0; // 3.3.5a: what it plays, in a party of the dungeon finder
};
struct GroupList
{
    bool raid = false;
    std::uint64_t group = 0;
    std::uint64_t leader = 0;
    std::uint8_t loot_method = 0;
    std::uint64_t looter = 0;
    std::uint8_t loot_threshold = 0;
    std::uint8_t dungeon_difficulty = 0;
    std::uint8_t raid_difficulty = 0;
    std::uint32_t dungeon = 0; // 3.3.5a: a party of the dungeon finder, made for this one
    std::vector<GroupLine> members; // all of them, the client's player too
};
// For the client of `self`. Without members, or with none but it: the client has no group any more.
[[nodiscard]] std::vector<std::uint8_t> write_group_list(GroupList const& list, std::uint64_t self);
struct ReadGroupList // a test's client
{
    GroupList list; // without itself
    std::uint8_t subgroup = 0;
    std::uint8_t flags = 0;
    std::uint8_t dungeon_roles = 0;
};
[[nodiscard]] cm::expected<ReadGroupList, std::string> read_group_list(std::span<const std::uint8_t> body);

// `free`: it may join. Otherwise it is only told that it was invited, in 3.3.5a; the others would ask it all the same.
[[nodiscard]] std::vector<std::uint8_t> write_group_invite(std::string_view inviter, bool free = true);
[[nodiscard]] std::vector<std::uint8_t> write_group_name(std::string_view name); // declined, the new leader

enum class PartyOperation : std::uint32_t
{
    invite = 0,
    leave = 2,
};
// The results that have a text in all three, and one of 3.3.5a; their numbers are not the same (1.12.1 has no `not_in_instance`).
enum class PartyResult : std::uint8_t
{
    ok,
    no_such_player, // "Cannot find X."
    not_in_your_party,
    party_full,
    already_in_group,
    not_in_group,
    not_leader,
    wrong_faction,
    ignoring_you,
    raid_level, // 3.3.5a
};
[[nodiscard]] std::vector<std::uint8_t> write_party_result(PartyOperation operation, std::string_view name, PartyResult result);

// How a member is that its client does not see. An absent field is not sent.
struct MemberStatsLine
{
    std::optional<std::uint16_t> status; // 0: does not play; 0x01 plays, 0x02 PvP, 0x04 dead, 0x08 ghost, 0x10 free for all, 0x40 AFK, 0x80 DND
    std::optional<std::uint32_t> health;
    std::optional<std::uint32_t> max_health;
    std::optional<std::uint8_t> power_type;
    std::optional<std::uint32_t> power;
    std::optional<std::uint32_t> max_power;
    std::optional<std::uint8_t> level;
    std::optional<std::uint32_t> zone;
    struct Position
    {
        float x = 0;
        float y = 0;
    };
    std::optional<Position> position;
};
// `packed guid, u32 which fields, the fields`: u8 status (u16 since 2.4.3), u16 health, u16 max health (u32 in 3.3.5a), u8 power type, u16
// power, u16 max power, u16 level, u16 zone, i16 x, i16 y. `full` (SMSG_PARTY_MEMBER_STATS_FULL; the client starts from nothing): in 3.3.5a
// a u8 0 comes first.
[[nodiscard]] std::vector<std::uint8_t> write_member_stats(std::uint64_t guid, MemberStatsLine const& stats, bool full);

struct RaidIconSet
{
    std::uint8_t icon = 0;
    std::uint64_t target = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_raid_icon(std::uint64_t setter, RaidIconSet const& set);
[[nodiscard]] std::vector<std::uint8_t> write_raid_icons(std::span<const RaidIconSet> icons);
[[nodiscard]] std::vector<std::uint8_t> write_ready_check(std::uint64_t asker);
[[nodiscard]] std::vector<std::uint8_t> write_ready_answer(std::uint64_t who, bool ready);
[[nodiscard]] std::vector<std::uint8_t> write_roll(std::uint32_t min, std::uint32_t max, std::uint32_t number, std::uint64_t who);
[[nodiscard]] std::vector<std::uint8_t> write_minimap_ping(std::uint64_t who, float x, float y);

// ---- What the client asks. Nothing: not as it writes it ----

[[nodiscard]] std::optional<std::string_view> read_group_name(std::span<const std::uint8_t> body); // invite, uninvite
[[nodiscard]] std::optional<std::uint64_t> read_group_guid(std::span<const std::uint8_t> body);    // uninvite, leader, stats
[[nodiscard]] std::string_view read_uninvite_reason(std::span<const std::uint8_t> body); // after it, in 3.3.5a; empty: none
struct LootRules
{
    std::uint32_t method = 0;
    std::uint64_t looter = 0;
    std::uint32_t threshold = 0;
};
[[nodiscard]] std::optional<LootRules> read_loot_rules(std::span<const std::uint8_t> body);
struct SubgroupChange
{
    std::string_view name;
    std::uint8_t subgroup = 0;
};
[[nodiscard]] std::optional<SubgroupChange> read_subgroup_change(std::span<const std::uint8_t> body);
struct SubgroupSwap
{
    std::string_view first;
    std::string_view second;
};
[[nodiscard]] std::optional<SubgroupSwap> read_subgroup_swap(std::span<const std::uint8_t> body);
struct RoleChange
{
    std::uint8_t role = member_role::assistant;
    std::uint64_t guid = 0;
    bool on = true;
};
[[nodiscard]] std::optional<RoleChange> read_assistant_change(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<RoleChange> read_party_assignment(std::span<const std::uint8_t> body);
// Without a target: which are set?
struct RaidIconRequest
{
    std::optional<RaidIconSet> set;
};
[[nodiscard]] std::optional<RaidIconRequest> read_raid_icon(std::span<const std::uint8_t> body);
struct ReadyCheckRequest
{
    std::optional<bool> answer; // nothing: it starts one
};
[[nodiscard]] std::optional<ReadyCheckRequest> read_ready_check(std::span<const std::uint8_t> body);
struct RollRequest
{
    std::uint32_t min = 0;
    std::uint32_t max = 0;
};
[[nodiscard]] std::optional<RollRequest> read_roll(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<MemberStatsLine::Position> read_minimap_ping(std::span<const std::uint8_t> body);

} // namespace cm::client
