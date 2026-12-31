// SPDX-License-Identifier: MIT
// The groups of a realm. What a player asks is looked at here, on the copy of its group (Mirrors.h); the store decides and writes; what
// changed comes back from it, and is told to those of the group who play.
//
//   invitations  kept here, a little longer than the client shows them: it declines by itself when their minute is over, and who invited
//                hears of it. None is left when the service starts again. Who is invited plays, is of the same faction (Rules.h), does not
//                ignore who invites, has no group and no other invitation. It is one to the group, whatever becomes of who made it.
//                Accepted: the store makes the group, or adds to it
//   the list     to all of them after each change, and when one of them comes or goes: it says who plays. Who quits the game may leave its
//                party with it (Rules.h): the store does it, and says so
//   the leader   gone for a while (Rules.h): another takes the lead, an assistant first in a raid. Nobody plays: it waits. The map is told
//                who leads
//   stats        a map says how its players are, and to which of them it shows them itself; the others of the group are told
//   life         ready checks (30 s), the icons over the targets, rolls, the pings of the minimap: kept here only
//
// One for each realm. One thread.
#pragma once

#include "social/core/Accounts.h"
#include "social/core/Distributor.h"
#include "social/core/Mirrors.h"
#include "social/core/People.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"

#include <cm/link/msg/SocialGroup.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <unordered_map>

namespace cm::social
{

struct GroupLimits
{
    std::chrono::milliseconds invite_time{70'000}; // the client shows it for 60 s, then declines
    std::chrono::milliseconds ready_check{30'000}; // as long as the client waits
    std::optional<std::chrono::milliseconds> leader_wait; // nothing: what its game does (Rules.h)
    std::chrono::milliseconds quitting{2'000};     // the store has not said that who quit left its group: it is shown offline
};

struct GroupCounters
{
    std::uint64_t edits = 0;            // asked of the store
    std::uint64_t applied = 0;          // ... done
    std::uint64_t busy = 0;             // ... another change came first
    std::uint64_t refused = 0;          // commands answered with an error, here or by the store
    std::uint64_t stats = 0;            // taken from a map
    std::uint64_t stats_ignored = 0;    // ... that does not hold the player any more
    std::uint64_t leader_handovers = 0;
};

class Groups
{
public:
    // Asks the store: false without a link. `done` gets the answer, or nothing (the link failed).
    using StoreEdit = std::function<bool(link::msg::GroupEdit const&, std::function<void(std::optional<link::msg::GroupEditResult>)>)>;

    // What the map of a player knows of it.
    struct OnMap
    {
        std::uint32_t group = 0; // 0: none
        std::uint8_t subgroup = 0;
        bool leads = false;
        friend bool operator==(OnMap const&, OnMap const&) = default;
    };
    using TellMap = std::function<void(Player const&, OnMap const&)>;

    Groups(RealmId realm, Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
        GroupLimits limits = {}, std::uint32_t seed = std::random_device{}());

    void set_store(StoreEdit edit) { m_store = std::move(edit); }
    void set_map(TellMap tell) { m_map = std::move(tell); }
    // The dungeon finder: what it adds to the list of its parties, and whether it takes it on itself to put one of them out.
    using Complete = std::function<void(link::msg::GroupView&)>;
    using VoteOn = std::function<bool(Player const& asker, GroupState const& group, Guid victim, std::string const& why)>;
    void set_finder(Complete complete, VoteOn vote_on)
    {
        m_complete = std::move(complete);
        m_vote_on = std::move(vote_on);
    }
    // For it: a change of a group that no player asked for; `done` gets what became of it, and the group.
    void ask(link::msg::GroupEdit request, std::function<void(link::msg::GroupCode, std::uint32_t)> done);
    void list_again(std::uint32_t group);

    // From its session, checked, and its group known (Chat).
    void command(Player const& asker, link::msg::GroupCommand const& command, Clock::time_point now);
    void unavailable(link::msg::Route const& to, link::msg::GroupVerb verb);
    void stats(ProcessId map, link::msg::GroupMemberStats const& stats);
    // Those of them whose group is known, and whose session was not told of it.
    void arrived(std::span<const Guid> guids, Clock::time_point now);
    // They do not play any more: said before the mirrors forget them. `quit`: those who left the game themselves.
    void leaving(std::span<const Guid> guids, std::span<const Guid> quit, Clock::time_point now);
    // From the mirrors (Mirrors::on_group).
    void changed(GroupState const* before, link::msg::GroupChanged const* change, GroupState const* after);
    // Their map has just come back: it knows nothing.
    void tell_map(std::span<const Guid> guids);
    void tick(Clock::time_point now);

    [[nodiscard]] GroupCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] std::size_t invitations() const noexcept { return m_invitations.size(); }
    [[nodiscard]] std::size_t ready_checks() const noexcept { return m_checks.size(); }

private:
    using GroupId = std::uint32_t;
    struct Invitation
    {
        Guid inviter = 0;
        GroupId group = 0; // 0: none yet, it is made with who accepts first
        Clock::time_point until{};
    };
    struct Quitting
    {
        GroupId group = 0;
        Clock::time_point until{};
    };
    struct ReadyCheck
    {
        Guid starter = 0;
        Clock::time_point until{};
        std::set<Guid> answered;
    };
    using Icons = std::array<std::uint64_t, link::msg::raid_icon_count>;
    using Routes = std::vector<link::msg::Route>;

    void invite(Player const& asker, GroupState const* group, link::msg::GroupCommand const& command, Clock::time_point now);
    void accept(Player const& asker, Clock::time_point now);
    void decline(Player const& asker);
    void manage(Player const& asker, GroupState const& group, link::msg::GroupCommand const& command);
    void manage_raid(Player const& asker, GroupState const& group, link::msg::GroupCommand const& command, link::msg::GroupEdit request, Guid target,
        std::string const& name);
    void member_stats(Player const& asker, GroupState const* group, Guid target);
    void roll(Player const& asker, GroupState const* group, link::msg::GroupCommand const& command);
    void ping(Player const& asker, GroupState const& group, link::msg::GroupCommand const& command);
    void raid_icon(Player const& asker, GroupState const& group, link::msg::GroupCommand const& command);
    void start_check(Player const& asker, GroupState const& group, Clock::time_point now);
    void answer_check(Player const& asker, GroupState const& group, bool is_ready);
    void end_check_when_all_answered(GroupState const& group);
    void finish_check(GroupId id, ReadyCheck const& check);

    void result(Player const& asker, link::msg::GroupVerb verb, link::msg::GroupCode code, std::string name = {});
    // Asks the store; its answer goes to the asker, if there is one.
    void edit(Player const* asker, link::msg::GroupVerb verb, link::msg::GroupEdit request, std::string name = {});
    // Of one of the group: by number, else by name, whether it plays or not. 0: none.
    [[nodiscard]] static Guid target_of(GroupState const& group, link::msg::GroupCommand const& command);
    [[nodiscard]] link::msg::GroupName name_of(Guid guid) const;
    [[nodiscard]] link::msg::GroupView view(GroupState const& group) const;
    [[nodiscard]] Routes present(GroupState const& group, Guid except = 0) const;
    void send_list(GroupState const& group);
    // Its members, of what changed in a group that goes on.
    void tell(GroupState const* before, link::msg::GroupChanged const* change, GroupState const& after,
        std::function<void(Guid who, Guid by)> const& tell_left);
    // One of it plays no more, and is in it still.
    void gone_offline(GroupState const& group, Guid guid, Clock::time_point now);
    [[nodiscard]] std::chrono::milliseconds leader_wait(bool raid) const { return m_limits.leader_wait.value_or(m_rules.leader_wait(raid)); }
    void tell_map(Guid guid); // if it is not what it knows
    [[nodiscard]] Routes answer_routes(GroupState const& group) const;
    // Who leads when `leaving` does no more, among those who play. 0: none.
    [[nodiscard]] Guid successor(GroupState const& group, Guid leaving) const;
    void send(link::msg::GroupEvent const& event, std::span<const link::msg::Route> to);
    void send(link::msg::GroupEvent const& event, link::msg::Route const& to) { send(event, std::span{&to, 1}); }

    RealmId m_realm;
    Distributor& m_distributor;
    Accounts const& m_accounts;
    Presence const& m_presence;
    RealmRules const& m_rules;
    People const& m_people;
    Mirrors const& m_mirrors;
    GroupLimits m_limits;
    StoreEdit m_store;
    TellMap m_map;
    Complete m_complete;
    VoteOn m_vote_on;
    std::mt19937 m_random;
    std::uint64_t m_next_key;
    std::unordered_map<Guid, Invitation> m_invitations; // by who is invited
    std::map<GroupId, ReadyCheck> m_checks;
    std::map<GroupId, Icons> m_icons;
    std::map<GroupId, Clock::time_point> m_leader_away; // until when it leads all the same
    std::map<Guid, Quitting> m_quitting;
    std::map<Guid, OnMap> m_on_map;    // what the map of each knows; nothing: it has none
    Clock::time_point m_now{};                          // of the last turn
    std::unordered_map<Guid, SessionId> m_here;         // those who were told of as playing
    std::unordered_map<Guid, link::msg::MemberStats> m_stats; // the last ones, all together
    GroupCounters m_counters;
};

[[nodiscard]] link::msg::GroupCode code_of(link::msg::GroupResult result) noexcept;
// The fields that `update` names replace those of `state`.
void merge(link::msg::MemberStats& state, link::msg::MemberStats const& update);

} // namespace cm::social
