// SPDX-License-Identifier: MIT
// The dungeon finder of 3.3.5a. Neutral both ways, but for the dungeons, named as its client does: their number, and their type above it.
//
//   relay → the social service   DungeonCommand (stream): what a player asks
//   the social service → relay   DungeonEvent (stream): what became of it, for those it names
//
// The social service has the queue, the checks of the roles, the proposals and the votes, in memory: lost when it falls, and the relay then
// tells its clients that they wait no more.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Social.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_dungeon_slots = 200; // of one choice, and closed to one player
inline constexpr std::size_t max_dungeon_party = 5;
inline constexpr std::uint8_t all_dungeon_roles = 0x0F; // 0x01 would lead, 0x02 tank, 0x04 healer, 0x08 damage
inline constexpr std::size_t max_vote_reason = 255;

enum class DungeonVerb : std::uint8_t
{
    join,        // `slots`, `roles`: alone, or for its group, that it leads
    leave,       // the queue, the check of the roles
    roles,       // `roles`: what it would play, its leader asks; 0: it will not
    answer,      // `accept` the proposal `proposal`
    vote,        // `accept`: the one voted upon is put out
    status,      // where it is
    player_info, // the random dungeons it may have, those closed to it
    party_info,  // those closed to the others of its group
    enter,       // the dungeon its group was made for
};

// relay → the social service (stream, 0x2007).
struct DungeonCommand
{
    static constexpr Opcode opcode{0x2007};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    DungeonVerb verb = DungeonVerb::status;
    std::uint8_t roles = 0;
    std::vector<std::uint32_t> slots;
    std::uint32_t proposal = 0;
    bool accept = false;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, DungeonVerb::enter);
        io.u8(self.roles, 0, all_dungeon_roles);
        io.list(self.slots, max_dungeon_slots);
        io.u32(self.proposal);
        io.boolean(self.accept);
    }
    friend bool operator==(DungeonCommand const&, DungeonCommand const&) = default;
};

enum class DungeonEventKind : std::uint8_t
{
    join,        // `join`, `check`: what became of its request; `closed` when it is `party_closed`
    status,      // `status`, `slots` (none: it waits for nothing), `queued`, `proposed`, `both`
    waits,       // `waits`, of a queue it is in
    check,       // `check`, `begins`, `slots`, `members`: the roles are asked, or somebody answered
    chosen,      // `members`: the one who answered
    proposal,    // `proposal`
    vote,        // `vote`
    player_info, // `slots`: the random dungeons it may have; `closed`: its own
    party_info,  // `closed`: those of the others
    look_again,  // `slots`: to the leader of a party that has lost somebody, does it look for another?
    notice,      // `notice`
};

enum class DungeonJoin : std::uint8_t
{
    ok,
    check_failed,   // of the roles: `check` says how
    player_closed,  // none of these is open to it
    party_closed,   // `closed` says to whom, and why
    mixed,          // a random one goes alone, and no raid with a dungeon
    member_away,
    no_such_dungeon,
    too_many,       // more than five, or a raid
    in_battle,      // one is in a battleground or an arena
    no_role,        // of its class
    not_leader,
    raids,          // the raid browser: not there yet
    no_data,        // the server has not the data of the client
    unavailable,    // the social service is away
};

enum class DungeonCheck : std::uint8_t // of the roles
{
    none,
    done,
    going_on,
    timed_out,
    wrong_roles, // they cannot be of one party
    aborted,
    refused,
};

enum class DungeonStatus : std::uint8_t
{
    now,            // it asked
    asked,          // alone: it waits; in a group: the roles are checked
    waits,          // the roles are checked; or somebody else spoiled the proposal, and it goes on waiting where it was
    proposed,
    found,
    left,
    join_failed,
    check_aborted,
    declined,       // it, or one of its group
    no_answer,      // likewise
    member_offline, // of its group, which waits no more
};

enum class DungeonNotice : std::uint8_t
{
    not_open,    // the party is there, its dungeon is not yet
    not_made,    // the party could not be made
    unavailable, // the social service is away
};

struct DungeonClosed // to one player
{
    struct Dungeon
    {
        std::uint32_t slot = 0;
        std::uint32_t why = 0; // the client's number

        static void fields(auto& self, auto& io)
        {
            io.u32(self.slot);
            io.u32(self.why);
        }
        friend bool operator==(Dungeon const&, Dungeon const&) = default;
    };

    std::uint32_t character = limits::min_character;
    std::vector<Dungeon> dungeons;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.list(self.dungeons, max_dungeon_slots);
    }
    friend bool operator==(DungeonClosed const&, DungeonClosed const&) = default;
};

struct DungeonMember // of a group whose roles are checked
{
    std::uint32_t character = limits::min_character;
    bool answered = false;
    std::uint8_t roles = 0;
    std::uint8_t level = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.boolean(self.answered);
        io.u8(self.roles, 0, all_dungeon_roles);
        io.u8(self.level);
    }
    friend bool operator==(DungeonMember const&, DungeonMember const&) = default;
};

struct DungeonWaits // in seconds
{
    static constexpr std::uint32_t unknown = 0xFFFFFFFF;

    std::uint32_t dungeon = 0; // its number alone
    std::uint32_t mine = unknown;
    std::uint32_t average = unknown;
    std::uint32_t tank = unknown;
    std::uint32_t healer = unknown;
    std::uint32_t damage = unknown;
    std::uint8_t tanks_needed = 0;
    std::uint8_t healers_needed = 0;
    std::uint8_t damage_needed = 0;
    std::uint32_t since = 0; // it has waited so long

    static void fields(auto& self, auto& io)
    {
        io.u32(self.dungeon);
        io.u32(self.mine);
        io.u32(self.average);
        io.u32(self.tank);
        io.u32(self.healer);
        io.u32(self.damage);
        io.u8(self.tanks_needed);
        io.u8(self.healers_needed);
        io.u8(self.damage_needed);
        io.u32(self.since);
    }
    friend bool operator==(DungeonWaits const&, DungeonWaits const&) = default;
};

enum class DungeonProposalState : std::uint8_t
{
    asked,
    failed,
    accepted,
};

// As one player sees it: which is itself, which are of its group.
struct DungeonProposal
{
    struct Player
    {
        std::uint8_t roles = 0; // one, and whether it is to lead
        bool self = false;
        bool in_dungeon = false; // of the party made before, that looks for another
        bool same_group = false;
        bool answered = false;
        bool accepted = false;

        static void fields(auto& self_, auto& io)
        {
            io.u8(self_.roles, 0, all_dungeon_roles);
            io.boolean(self_.self);
            io.boolean(self_.in_dungeon);
            io.boolean(self_.same_group);
            io.boolean(self_.answered);
            io.boolean(self_.accepted);
        }
        friend bool operator==(Player const&, Player const&) = default;
    };

    std::uint32_t id = 0; // another for each
    std::uint32_t slot = 0; // the random one it asked for, else the dungeon
    DungeonProposalState state = DungeonProposalState::asked;
    bool silent = false; // its client asks nothing: it is of the party made before
    std::vector<Player> players;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.id);
        io.u32(self.slot);
        io.enumeration(self.state, DungeonProposalState::accepted);
        io.boolean(self.silent);
        io.list(self.players, max_dungeon_party);
    }
    friend bool operator==(DungeonProposal const&, DungeonProposal const&) = default;
};

// Whether one of the party is put out, as one player sees it.
struct DungeonVote
{
    bool going_on = false;
    bool voted = false; // it did
    bool agrees = false;
    std::uint32_t victim = 0;
    std::uint32_t votes = 0;
    std::uint32_t agree = 0;
    std::uint32_t seconds = 0;
    std::uint32_t needed = 0;
    std::string reason;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.going_on);
        io.boolean(self.voted);
        io.boolean(self.agrees);
        io.u32(self.victim, 0, limits::max_character);
        io.u32(self.votes);
        io.u32(self.agree);
        io.u32(self.seconds);
        io.u32(self.needed);
        io.string(self.reason, max_vote_reason);
    }
    friend bool operator==(DungeonVote const&, DungeonVote const&) = default;
};

// the social service → relay (stream, 0x2088).
struct DungeonEvent
{
    static constexpr Opcode opcode{0x2088};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    DungeonEventKind kind = DungeonEventKind::status;
    DungeonJoin join = DungeonJoin::ok;
    DungeonCheck check = DungeonCheck::none;
    bool begins = false;
    DungeonStatus status = DungeonStatus::now;
    std::vector<std::uint32_t> slots;
    bool queued = false;
    bool proposed = false;
    bool both = false; // what it waited for alone, and what its group did: it may just have come into one, or left it
    std::vector<DungeonMember> members;
    std::vector<DungeonClosed> closed;
    DungeonWaits waits;
    DungeonProposal proposal;
    DungeonVote vote;
    DungeonNotice notice = DungeonNotice::not_open;

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.enumeration(self.kind, DungeonEventKind::notice);
        io.enumeration(self.join, DungeonJoin::unavailable);
        io.enumeration(self.check, DungeonCheck::refused);
        io.boolean(self.begins);
        io.enumeration(self.status, DungeonStatus::member_offline);
        io.list(self.slots, max_dungeon_slots);
        io.boolean(self.queued);
        io.boolean(self.proposed);
        io.boolean(self.both);
        io.list(self.members, max_dungeon_party);
        io.list(self.closed, max_dungeon_party);
        io.object(self.waits);
        io.object(self.proposal);
        io.object(self.vote);
        io.enumeration(self.notice, DungeonNotice::unavailable);
    }
    friend bool operator==(DungeonEvent const&, DungeonEvent const&) = default;
};

// The family, for Registry.h.
using SocialDungeonFamily = TypeList<DungeonCommand, DungeonClosed::Dungeon, DungeonClosed, DungeonMember, DungeonWaits, DungeonProposal::Player,
                                     DungeonProposal, DungeonVote, DungeonEvent>;

} // namespace msg

} // namespace cm::link
