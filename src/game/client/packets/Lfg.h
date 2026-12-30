// SPDX-License-Identifier: MIT
// The dungeon finder, 3.3.5a only: the versions before give these numbers to other packets. A dungeon is a u32: its number, and its type in
// the last byte (1 dungeon, 2 raid, 5 heroic, 6 random). Roles are bits: 1 would lead, 2 tank, 4 healer, 8 damage.
//
//   CMSG_LFG_JOIN                u32 roles, u8 0, u8 0, u8 n, n of u32 dungeon, u8 3, 3 of u8 needs, cstring comment
//   CMSG_LFG_LEAVE, _GET_STATUS, _GET_PLAYER_INFO, _GET_PARTY_INFO   nothing
//   CMSG_LFG_SET_ROLES           u8 roles; 0: it will not come
//   CMSG_LFG_PROPOSAL_RESULT     u32 number, u8 accepted;  CMSG_LFG_BOOT_PLAYER_VOTE: u8 agrees;  CMSG_LFG_TELEPORT: u8 out
//   CMSG_LFG_SEARCH_JOIN, _LEAVE u32 raid (the raid browser)
//   SMSG_LFG_JOIN_RESULT         u32 result (JoinResult), u32 state of the check of the roles; `party_closed` alone: the closed dungeons of
//                                the party
//   SMSG_LFG_UPDATE_PLAYER       u8 type (UpdateType), u8 whether it waits; then: u8 queued, u8 0, u8 0, u8 n, n of u32 dungeon, cstring comment
//   SMSG_LFG_UPDATE_PARTY        likewise, but: u8 joined, u8 queued, u8 0, u8 0, 3 of u8 needs, u8 n...
//   SMSG_LFG_QUEUE_STATUS        see QueueTimes; -1: not known
//   SMSG_LFG_ROLE_CHECK_UPDATE   u32 state, u8 begins, u8 n, n of u32 dungeon, u8 n, n of (u64 who, u8 answered, u32 roles, u8 level)
//   SMSG_ROLE_CHOSEN             u64 who, u8 it plays, u32 roles
//   SMSG_LFG_PROPOSAL_UPDATE     u32 dungeon, u8 state, u32 number, u32 the bosses that are dead, u8 silent, u8 n, n of (u32 roles, u8 itself, u8
//                                in the dungeon, u8 of its group, u8 answered, u8 accepted)
//   SMSG_LFG_BOOT_PLAYER         u8 going on, u8 it voted, u8 it agrees, u64 who, u32 votes, u32 agree, u32 seconds left, u32 needed, cstring why
//   SMSG_LFG_PLAYER_INFO         u8 n, n of (u32 random dungeon, u8 done today, u32 money, u32 experience, u32 0, u32 0, u8 items: none here),
//                                then its closed dungeons: u32 n, n of (u32 dungeon, u32 why)
//   SMSG_LFG_PARTY_INFO          u8 n, n of (u64 who, its closed dungeons)
//   SMSG_LFG_OFFER_CONTINUE      u32 dungeon
//   SMSG_LFG_SEARCH_RESULTS      u32 type, u32 dungeon, u8 0, then twice (groups, players) u32 how many, u32 in all
//
// For who sends them:
//   - A check of the roles without members makes the client crash. write_role_check() gives nothing then.
//   - A client reads what is said of it alone (UPDATE_PLAYER) or of its group (UPDATE_PARTY), whichever it has, as its last SMSG_GROUP_LIST said.
//     The other is kept, and nothing is shown.
//   - It opens the window of a proposal for a number it has not just seen, and never for a silent one. It closes it at the first update of the
//     right kind that says that it does not wait, or is queued: as a success for UpdateType::found alone. That one comes first, then.
//   - SMSG_LFG_QUEUE_STATUS after the update that says queued: before, it is lost. The time is what has gone, not a date.
//   - SMSG_ROLE_CHOSEN of somebody whose name it does not know: nothing.
//   - It asks no more than 3 times in 10 s, and does not say so to its player.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client::lfg
{

inline constexpr std::size_t max_players = 5; // the client reads no more

enum class JoinResult : std::uint32_t
{
    ok = 0, // nothing is shown
    check_failed = 1,
    internal_error = 4,
    player_closed = 5,
    party_closed = 6,
    mixed = 7,
    member_away = 9,
    no_such_dungeon = 11,
    too_many = 16,
    in_battle = 17,
    no_role = 18,
};

enum class UpdateType : std::uint8_t
{
    check_aborted = 4,
    asked = 5,
    failed = 6,
    left = 7, // and 15: "you left the queue"
    declined = 8,
    no_answer = 9,
    found = 10,
    waits = 12,
    proposed = 13,
    now = 14,
    member_offline = 15,
};

struct Join
{
    std::uint32_t roles = 0;
    std::uint8_t no_partial_clear = 0;
    std::uint8_t achievements = 0;
    std::vector<std::uint32_t> dungeons{};
    std::vector<std::uint8_t> needs{0, 0, 0};
    std::string comment{};
};
[[nodiscard]] std::optional<Join> read_join(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_join(Join const& join); // a test's client

struct Answer // to a proposal
{
    std::uint32_t id = 0;
    std::uint8_t accept = 0;
};
[[nodiscard]] std::optional<Answer> read_answer(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_answer(Answer const& answer); // a test's client
[[nodiscard]] std::optional<std::uint8_t> read_byte(std::span<const std::uint8_t> body); // the roles, a vote, "out"
[[nodiscard]] std::optional<std::uint32_t> read_dungeon(std::span<const std::uint8_t> body);

struct Closed
{
    std::uint32_t dungeon = 0;
    std::uint32_t why = 0;
};
struct ClosedTo
{
    std::uint64_t guid = 0;
    std::vector<Closed> dungeons{};
};
struct JoinAnswer
{
    std::uint32_t result = 0;
    std::uint32_t check = 0;
    std::vector<ClosedTo> closed{}; // sent with JoinResult::party_closed alone
};
struct Update
{
    std::uint8_t type = 0;
    std::uint8_t waits = 0; // else the rest is not sent
    std::uint8_t joined = 0; // of a party only
    std::uint8_t queued = 0;
    std::vector<std::uint32_t> dungeons{};
};
struct QueueTimes // in seconds
{
    std::uint32_t dungeon = 0; // without its type
    std::int32_t mine = -1;
    std::int32_t average = -1;
    std::int32_t tank = -1;
    std::int32_t healer = -1;
    std::int32_t damage = -1;
    std::uint8_t tanks_needed = 0;
    std::uint8_t healers_needed = 0;
    std::uint8_t damage_needed = 0;
    std::uint32_t since = 0;
};
struct RoleLine
{
    std::uint64_t guid = 0;
    std::uint8_t answered = 0;
    std::uint32_t roles = 0;
    std::uint8_t level = 0;
};
struct RoleCheck
{
    std::uint32_t state = 0; // 1 done, 2 going on, 3 too late, 4 not of one party, 5 aborted, 6 refused
    std::uint8_t begins = 0;
    std::vector<std::uint32_t> dungeons{};
    std::vector<RoleLine> members{};
};
struct RoleChosen
{
    std::uint64_t guid = 0;
    std::uint8_t plays = 0;
    std::uint32_t roles = 0;
};
struct ProposalLine
{
    std::uint32_t roles = 0;
    std::uint8_t self = 0;
    std::uint8_t in_dungeon = 0;
    std::uint8_t same_group = 0;
    std::uint8_t answered = 0;
    std::uint8_t accepted = 0;
};
struct Proposal
{
    std::uint32_t dungeon = 0;
    std::uint8_t state = 0; // 0 asked, 1 failed, 2 accepted
    std::uint32_t id = 0;
    std::uint32_t bosses_dead = 0;
    std::uint8_t silent = 0;
    std::vector<ProposalLine> players{};
};
struct BootVote
{
    std::uint8_t going_on = 0;
    std::uint8_t voted = 0;
    std::uint8_t agrees = 0;
    std::uint64_t victim = 0;
    std::uint32_t votes = 0;
    std::uint32_t agree = 0;
    std::uint32_t seconds = 0;
    std::uint32_t needed = 0;
    std::string reason{};
};
struct PlayerInfo
{
    std::vector<std::uint32_t> random{}; // without a reward
    std::vector<Closed> closed{};
};

[[nodiscard]] std::vector<std::uint8_t> write_join_answer(JoinAnswer const& answer);
[[nodiscard]] std::vector<std::uint8_t> write_update(Update const& update, bool party);
[[nodiscard]] std::vector<std::uint8_t> write_queue_times(QueueTimes const& times);
[[nodiscard]] std::optional<std::vector<std::uint8_t>> write_role_check(RoleCheck const& check);
[[nodiscard]] std::vector<std::uint8_t> write_role_chosen(RoleChosen const& chosen);
[[nodiscard]] std::vector<std::uint8_t> write_proposal(Proposal const& proposal); // the first five
[[nodiscard]] std::vector<std::uint8_t> write_boot_vote(BootVote const& vote);
[[nodiscard]] std::vector<std::uint8_t> write_player_info(PlayerInfo const& info);
[[nodiscard]] std::vector<std::uint8_t> write_party_info(std::vector<ClosedTo> const& closed);
[[nodiscard]] std::vector<std::uint8_t> write_dungeon(std::uint32_t dungeon);
[[nodiscard]] std::vector<std::uint8_t> write_no_search_results(std::uint32_t raid);

// A test's client.
[[nodiscard]] std::optional<JoinAnswer> read_join_answer(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<Update> read_update(std::span<const std::uint8_t> body, bool party);
[[nodiscard]] std::optional<QueueTimes> read_queue_times(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<RoleCheck> read_role_check(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<RoleChosen> read_role_chosen(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<Proposal> read_proposal(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<BootVote> read_boot_vote(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<PlayerInfo> read_player_info(std::span<const std::uint8_t> body);
[[nodiscard]] std::optional<std::vector<ClosedTo>> read_party_info(std::span<const std::uint8_t> body);

} // namespace cm::client::lfg
