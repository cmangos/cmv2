// SPDX-License-Identifier: MIT
// The groups and the guilds of a realm: copies of what the store keeps, of those whose members play.
//
//   on demand    who comes into the world has its profile asked: which group, which guild. Those that are not held are loaded. Until
//                then it is not `ready`, and what it says to its group or its guild waits (Chat.h)
//   numbered     each change has the version it makes: the one held plus one applies, an older one is ignored, a gap loads the object
//                again. What comes while an object is loaded waits, and goes on top of it. A change of an object that is not held is
//                ignored, unless it brings in someone who plays
//   a new link   to the store: everything held is asked again with its version, and the profiles of those who play. Only what differs
//                comes back
//   released     what has no member in the world for a while
//
// Who is a member is said by the objects, which list those who do not play too; a profile only says what to load.
//
// No network: next_load() says what to ask, loaded() and failed() bring the answer. One thread.
#pragma once

#include "social/core/Types.h"

#include <cm/link/msg/SocialStore.h>

#include <chrono>
#include <functional>
#include <string>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

namespace cm::social
{

struct MirrorLimits
{
    std::chrono::milliseconds keep{60'000}; // an object without a member in the world is dropped after this
    std::chrono::milliseconds retry{2'000}; // a load that failed is asked again after this
    std::size_t buffered = 256;             // changes kept per object while it loads; beyond, it loads again after
};

struct MirrorCounters
{
    std::uint64_t loads = 0;           // MirrorLoad sent
    std::uint64_t loaded = 0;          // ... answered
    std::uint64_t failed = 0;          // ... failed (the link, or the store): asked again
    std::uint64_t profiles = 0;        // profiles received
    std::uint64_t snapshots = 0;       // group and guild snapshots applied
    std::uint64_t gone = 0;            // objects the store no longer has
    std::uint64_t changes = 0;         // changes applied
    std::uint64_t stale = 0;           // changes older than the version held: ignored
    std::uint64_t gaps = 0;            // a change missing: the object loaded again
    std::uint64_t ignored = 0;         // changes of objects not held, for nobody in the world
    std::uint64_t buffered = 0;        // changes that waited for their object's snapshot
    std::uint64_t released = 0;        // objects dropped, no member in the world
    std::uint64_t revalidations = 0;   // connections to the store
};

struct GroupState
{
    std::uint32_t id = 0;
    std::uint64_t version = 0;
    bool raid = false;
    Guid leader = 0;
    std::vector<link::msg::GroupMember> members;
    link::msg::LootMethod loot_method = link::msg::LootMethod::group;
    std::uint8_t loot_threshold = link::msg::min_loot_threshold;
    Guid looter = 0;
    std::uint8_t dungeon_difficulty = 0;
    std::uint8_t raid_difficulty = 0;

    [[nodiscard]] link::msg::GroupMember const* member(Guid guid) const;
};

struct GuildState
{
    std::uint32_t id = 0;
    std::uint64_t version = 0;
    Guid leader = 0;
    std::map<std::uint8_t, std::uint32_t> ranks;    // rank → guild_right bits
    std::unordered_map<Guid, std::uint8_t> members; // every member, online or not, and its rank
    std::string name;
    std::string motd;
    std::string info;
    std::int64_t created_at = 0;
    std::map<std::uint8_t, std::string> rank_names;
    std::unordered_map<Guid, link::msg::GuildMember> records; // their names, their notes, what the roster says of one that does not play

    // The rights of a member (0: not a member, or a rank without rights). The guild master's rank has them all.
    [[nodiscard]] std::uint32_t rights(Guid guid) const;
    [[nodiscard]] std::uint8_t lowest_rank() const { return ranks.empty() ? 0 : ranks.rbegin()->first; }
    // A rank as the relays show it.
    [[nodiscard]] link::msg::GuildRank rank_record(std::uint8_t rank) const;
};

class Mirrors
{
public:
    explicit Mirrors(RealmId realm, MirrorLimits limits = {});

    [[nodiscard]] RealmId realm() const noexcept { return m_realm; }

    // ---- Presence ----
    // A character came into the world (or changed route): its profile is asked unless already known.
    void entered(Guid guid);
    void offline(Guid guid);

    // ---- The link to the store ----
    // Opened: everything held is revalidated, and the profiles of `online` (the characters in the world) asked again.
    void connected(std::span<const Guid> online);
    // Closed: what was in flight is asked again at the next connection.
    void disconnected();
    [[nodiscard]] bool link_up() const noexcept { return m_connected; }
    // The next MirrorLoad to send (within the contract's bounds), or nothing (nothing to ask, the link down, or a
    // failed load's retry not yet due).
    [[nodiscard]] std::optional<link::msg::MirrorLoad> next_load(Clock::time_point now);
    // The reply to `asked`. `ready` gets the characters that became ready.
    void loaded(link::msg::MirrorLoad const& asked, link::msg::MirrorLoaded const& reply,
                std::vector<Guid>& ready);
    // `asked` failed (the link, a timeout, the store refused it): asked again after `retry`.
    void failed(link::msg::MirrorLoad const& asked, Clock::time_point now);
    // A change from the store.
    void apply(link::msg::GroupChanged const& change, std::vector<Guid>& ready);
    void apply(link::msg::GuildChanged const& change, std::vector<Guid>& ready);
    // Objects without a member in the world for `keep` are dropped.
    void tick(Clock::time_point now);
    // Told of every change applied on a held guild (`after` null: it is no more), of every snapshot taken (`change` null; `before` null: it
    // was not held), and of a held guild that is gone (`change` and `after` null).
    using GuildObserver = std::function<void(GuildState const* before, link::msg::GuildChanged const* change,
                                             GuildState const* after)>;
    void on_guild(GuildObserver observer) { m_on_guild = std::move(observer); }
    // Told of every group change applied on a held group (`after` null: disbanded), of every snapshot set (`before`
    // null: not held before), and of a held group found gone (both `change` and `after` null).
    using GroupObserver = std::function<void(GroupState const* before, link::msg::GroupChanged const* change,
                                             GroupState const* after)>;
    void on_group(GroupObserver observer) { m_on_group = std::move(observer); }

    // ---- The chat's questions ----
    // Its profile came, and the group and guild it names are held (or known gone).
    [[nodiscard]] bool ready(Guid guid) const;
    [[nodiscard]] GroupState const* group_of(Guid guid) const;
    [[nodiscard]] GuildState const* guild_of(Guid guid) const;
    [[nodiscard]] GroupState const* group(std::uint32_t id) const;
    [[nodiscard]] GuildState const* guild(std::uint32_t id) const;

    // All that was asked came: a guild that is not held is of nobody here.
    [[nodiscard]] bool settled() const noexcept
    {
        return m_connected && m_want_profiles.empty() && m_want_groups.empty() && m_want_guilds.empty() && in_flight() == 0;
    }

    [[nodiscard]] std::size_t groups() const noexcept { return m_groups.size(); }
    [[nodiscard]] std::size_t guilds() const noexcept { return m_guilds.size(); }
    [[nodiscard]] std::size_t characters() const noexcept { return m_characters.size(); }
    [[nodiscard]] std::size_t waiting() const noexcept { return m_not_ready.size(); }
    [[nodiscard]] std::size_t in_flight() const noexcept
    {
        return m_loading_profiles.size() + m_loading_groups.size() + m_loading_guilds.size();
    }
    [[nodiscard]] MirrorCounters const& counters() const noexcept { return m_counters; }

private:
    struct Character
    {
        bool loaded = false;  // its profile came
        std::uint32_t group = 0; // the group it is in (from its profile, then the group's changes)
        std::uint32_t guild = 0;
    };
    // An object being loaded, or wanted: the changes that came meanwhile.
    template <class Change>
    struct Pending
    {
        std::vector<Change> changes;
        bool overflow = false; // too many: load it again once the snapshot is in
    };

    void want_group(std::uint32_t id);
    void want_guild(std::uint32_t id);
    void set_group(link::msg::GroupMirror const& snapshot);
    void set_guild(link::msg::GuildMirror const& snapshot);
    void drop_group(std::uint32_t id);
    void drop_guild(std::uint32_t id);
    // Applies one change on the held object; false on a gap (the object is wanted again).
    bool change_group(GroupState& group, link::msg::GroupChanged const& change);
    bool change_guild(GuildState& guild, link::msg::GuildChanged const& change);
    // The changes that waited for the object's snapshot.
    void replay_group(std::uint32_t id);
    void replay_guild(std::uint32_t id);
    void check_ready(std::vector<Guid>& ready);
    [[nodiscard]] bool loading_group(std::uint32_t id) const
    {
        return m_loading_groups.contains(id) || m_want_groups.contains(id);
    }
    [[nodiscard]] bool loading_guild(std::uint32_t id) const
    {
        return m_loading_guilds.contains(id) || m_want_guilds.contains(id);
    }

    RealmId m_realm;
    MirrorLimits m_limits;
    bool m_connected = false;
    Clock::time_point m_retry_at{};
    std::unordered_map<Guid, Character> m_characters; // in the world
    std::set<Guid> m_not_ready;                       // in the world, not ready yet
    std::unordered_map<std::uint32_t, GroupState> m_groups;
    std::unordered_map<std::uint32_t, GuildState> m_guilds;
    std::set<Guid> m_want_profiles;
    std::set<std::uint32_t> m_want_groups;
    std::set<std::uint32_t> m_want_guilds;
    std::set<Guid> m_loading_profiles;
    std::set<std::uint32_t> m_loading_groups;
    std::set<std::uint32_t> m_loading_guilds;
    std::map<std::uint32_t, Pending<link::msg::GroupChanged>> m_pending_groups;
    std::map<std::uint32_t, Pending<link::msg::GuildChanged>> m_pending_guilds;
    std::unordered_map<std::uint32_t, Clock::time_point> m_idle_groups; // held, no member in the world: since
    std::unordered_map<std::uint32_t, Clock::time_point> m_idle_guilds;
    Clock::time_point m_last_release{};
    MirrorCounters m_counters;
    GuildObserver m_on_guild;
    GroupObserver m_on_group;
};

} // namespace cm::social
