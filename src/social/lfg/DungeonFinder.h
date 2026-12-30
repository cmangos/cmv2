// SPDX-License-Identifier: MIT
// The dungeon finder of a realm of 3.3.5a: from what its players ask to the party that is made.
//
//   an entry     one player, or a group whose leader asks: every member says what it would play first. Then it waits in the queue (Queue.h)
//   a proposal   five of them: each has 40 s to answer. One says no, or nothing: it is out, its group with it; the others wait again, where
//                they were in the queue. Its number is never given twice, not even by the service that starts again: a client shows nothing
//                for one that it has just seen
//   the party    all said yes: they come out of the groups they are in, into the leader's. The dungeons are not open yet, and they are told so
//   a vote       of a party made here, nobody is put out by its leader alone: more than half must agree
//
// Who leaves the game, its group, or comes into one, waits no more; and its group neither. All of it is in memory only, the votes and which
// groups are parties of the finder too: after the service, they are groups like the others.
//
// Which dungeons there are comes from the client's data (set_dungeons()); without them nobody waits, and is told so.
//
// One for each realm. One thread.
#pragma once

#include "gamedata/Dungeons.h"
#include "social/core/Distributor.h"
#include "social/core/Mirrors.h"
#include "social/core/People.h"
#include "social/core/Presence.h"
#include "social/core/Rules.h"
#include "social/core/Types.h"
#include "social/lfg/Queue.h"

#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace cm::social
{

struct FinderLimits
{
    std::chrono::milliseconds check{120'000};   // of the roles
    std::chrono::milliseconds proposal{40'000}; // the official servers'
    std::chrono::milliseconds vote{30'000};     // likewise
    std::chrono::milliseconds search{5'000};    // between two
    std::chrono::milliseconds mirror{10'000};   // the group just made has not come from the store
    std::chrono::milliseconds times{15'000};    // between two times that a client in the queue is told
    QueueLimits queue;
};

struct FinderCounters
{
    std::uint64_t joined = 0;  // entries put in the queue
    std::uint64_t refused = 0; // requests, checks of the roles
    std::uint64_t proposals = 0;
    std::uint64_t declined = 0;
    std::uint64_t unanswered = 0;
    std::uint64_t parties = 0;  // made
    std::uint64_t not_made = 0; // all had said yes
    std::uint64_t votes = 0;
    std::uint64_t put_out = 0;
};

class DungeonFinder
{
public:
    // Asks the store for a change of a group; `done` gets what became of it, and the group.
    using AskStore = std::function<void(link::msg::GroupEdit, std::function<void(link::msg::GroupCode, std::uint32_t)> done)>;
    using ListAgain = std::function<void(std::uint32_t group)>;

    DungeonFinder(Distributor& distributor, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
        FinderLimits limits = {}, std::uint32_t seed = std::random_device{}());

    // `again`: the members of this group are to be told of it once more.
    void set_store(AskStore ask, ListAgain again)
    {
        m_store = std::move(ask);
        m_list_again = std::move(again);
    }
    void set_dungeons(std::shared_ptr<gamedata::Dungeons const> dungeons);

    // From its session, checked, and its group known (Chat).
    void command(Player const& asker, link::msg::DungeonCommand const& command, Clock::time_point now);
    void unavailable(link::msg::Route const& to, link::msg::DungeonVerb verb);
    // They do not play any more: said before the mirrors forget them.
    void leaving(std::span<const Guid> guids, Clock::time_point now);
    // From the mirrors, before the groups tell of it: a client reads what follows as one of the group it still has.
    void changed(GroupState const* before, GroupState const* after);
    // What is the finder's in the list of a group.
    void complete(link::msg::GroupView& view) const;
    // `asker` wants `victim` out. False: this group is not one of the finder's, or too small for a vote.
    bool vote_on(Player const& asker, GroupState const& group, Guid victim, std::string const& why);
    void tick(Clock::time_point now);

    [[nodiscard]] FinderCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] std::size_t entries() const noexcept { return m_entries.size(); }
    [[nodiscard]] std::size_t waiting() const noexcept { return m_queue.size(); }
    [[nodiscard]] std::size_t proposals() const noexcept { return m_proposals.size(); }

private:
    using GroupId = std::uint32_t;
    using Event = link::msg::DungeonEvent;
    using Status = link::msg::DungeonStatus;
    using Check = link::msg::DungeonCheck;

    struct Member
    {
        Guid guid = 0;
        std::uint8_t roles = 0;
        bool answered = false;
    };
    enum class State : std::uint8_t
    {
        checking,
        queued,
        proposed,
    };
    struct Entry
    {
        EntryId id = 0;
        GroupId group = 0; // 0: alone
        State state = State::checking;
        std::vector<Member> members;      // who asked first
        std::vector<std::uint32_t> slots; // as asked, but for those closed to one of them
        gamedata::DungeonSet dungeons;
        bool formed = false; // a party made here, that has lost somebody
        Clock::time_point since{}; // in the queue
        Clock::time_point until{}; // the check of the roles
        std::uint32_t proposal = 0;
    };
    struct Proposal
    {
        struct Player
        {
            Guid guid = 0;
            EntryId entry = 0;
            std::uint8_t role = 0;
            std::optional<bool> answer;
        };
        std::uint32_t id = 0;
        std::size_t dungeon = 0;
        std::vector<Player> players;
        Guid leader = 0;
        Clock::time_point until{};
    };
    struct Party
    {
        std::uint32_t slot = 0; // its dungeon
        std::map<Guid, std::uint8_t> roles;
    };
    // The party being made, one change of the store after the other.
    struct Making
    {
        Party party;
        std::vector<Guid> players; // the leader first
        GroupId group = 0;
        std::size_t next = 1;
        int tries = 0; // for this one
        std::set<Guid> in; // the store has put them there
        std::optional<Clock::time_point> until; // the store has done all of it: the mirror of the group is to come
    };
    struct Vote
    {
        Guid victim = 0;
        std::string why;
        std::map<Guid, bool> votes;
        std::uint32_t needed = 0;
        Clock::time_point until{};
    };

    // --- Its requests ---
    void join(Player const& asker, link::msg::DungeonCommand const& command);
    void leave(Player const& asker);
    void roles(Player const& asker, std::uint8_t roles);
    void answer(Player const& asker, std::uint32_t proposal, bool accept);
    void vote(Player const& asker, bool agrees);
    void tell_status(Player const& asker);
    void tell_info(Player const& asker);
    void tell_party_info(Player const& asker);
    void refuse(Player const& asker, link::msg::DungeonJoin why, std::vector<link::msg::DungeonClosed> closed = {});

    // --- The check of the roles ---
    void tell_check(Entry const& entry, Check state, bool begins = false);
    void look_at_check(Entry& entry); // somebody answered, or left
    void end_check(Entry& entry, Check why);

    // --- The queue ---
    void enqueue(Entry& entry);
    void out(EntryId id, Status why, bool both = false);
    void withdraw(Entry const& entry, Status why, bool both = false); // from wherever it is
    void search();
    void tell_times();

    // --- A proposal ---
    void propose(DungeonParty const& party);
    void tell(Proposal const& proposal, link::msg::DungeonProposalState state);
    void fail(std::uint32_t id, std::set<EntryId> const& because_of, Status why, bool both = false);
    void succeed(std::uint32_t id);
    void make(std::shared_ptr<Making> const& making);
    void asked_all(Making& making);
    void look_at_making();
    void made(std::shared_ptr<Making> const& making, bool whole);

    // --- A vote ---
    void tell(GroupId id, Vote const& vote, bool going_on);
    void look_at_vote(GroupId id);
    void put_out(GroupId id, Guid victim);

    void lost(Entry& entry, std::set<Guid> const& gone, GroupState const* after);

    [[nodiscard]] Entry* entry_of(Guid guid);
    [[nodiscard]] link::msg::DungeonClosed closed_to(Player const& player) const;
    [[nodiscard]] static Event status_event(Entry const& entry, Status status);
    void send(Event const& event, Guid to);
    void send(Event const& event, Entry const& to);
    void notice(link::msg::DungeonNotice what, std::span<const Guid> to);

    Distributor& m_distributor;
    Presence const& m_presence;
    RealmRules const& m_rules;
    People const& m_people;
    Mirrors const& m_mirrors;
    FinderLimits m_limits;
    AskStore m_store;
    ListAgain m_list_again;
    std::shared_ptr<gamedata::Dungeons const> m_dungeons;
    std::mt19937 m_random;
    DungeonQueue m_queue;
    WaitTimes m_times;
    std::map<EntryId, Entry> m_entries;
    std::unordered_map<Guid, EntryId> m_of; // each member of an entry
    EntryId m_next_entry = 1;
    std::map<std::uint32_t, Proposal> m_proposals;
    std::uint32_t m_next_proposal;
    std::unordered_map<GroupId, Party> m_parties;
    std::map<Guid, std::shared_ptr<Making>> m_making; // each of its players
    std::map<GroupId, Vote> m_votes;
    bool m_to_search = false;
    Clock::time_point m_next_search{};
    Clock::time_point m_next_times{};
    Clock::time_point m_now{};
    FinderCounters m_counters;
};

} // namespace cm::social
