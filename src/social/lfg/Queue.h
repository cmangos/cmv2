// SPDX-License-Identifier: MIT
// Who waits for a dungeon, and the party that can be made of them. Pure: it is told the time, and answers.
//
//   an entry   one player, or a group that stays together; what each would play, and the dungeons all of them may go to
//   a party    five of the same side: one tank, one healer, three for the damage, with a dungeon that suits them all; no two of them apart
//              (one ignores the other)
//   the order  the one that waits for the longest is served first: of all the parties that could be made, the one with the oldest entry;
//              of these, the one with the oldest second, and so on
//
// Entries that differ in nothing but their age are tried once: a long queue of the same costs nothing. What is left is bounded: past so
// many steps an entry is passed over for this time.
#pragma once

#include "gamedata/Dungeons.h"
#include "social/core/Types.h"
#include "social/lfg/Roles.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cm::social
{

using EntryId = std::uint32_t;

struct QueueMember
{
    Guid guid = 0;
    std::uint8_t roles = 0; // dungeon_role
};
struct QueueEntry
{
    EntryId id = 0;
    std::vector<QueueMember> members; // its leader first
    gamedata::DungeonSet dungeons;
    std::uint8_t side = 0;
    bool formed = false; // a party made here before, that looks for others: there is one at most in a party
    std::uint32_t slot = 0; // what its times are kept under
    Clock::time_point since{};
};

struct DungeonParty
{
    struct Player
    {
        Guid guid = 0;
        EntryId entry = 0;
        std::uint8_t role = 0;
    };
    std::vector<EntryId> entries; // the oldest first
    std::vector<Player> players;  // the tank, the healer, the damage
    gamedata::DungeonSet dungeons;
    Guid leader = 0; // that of the party made before; else of the largest group; else the oldest that would lead; else the oldest
};

struct QueueLimits
{
    std::size_t steps_per_entry = 100'000;
    std::size_t steps = 1'000'000; // for one search
};

class DungeonQueue
{
public:
    explicit DungeonQueue(QueueLimits limits = {}) : m_limits(limits) {}

    // Its place is that of `since`. `apart`: entries it may not be with.
    void add(QueueEntry entry, std::vector<EntryId> const& apart = {});
    std::optional<QueueEntry> take(EntryId id);
    [[nodiscard]] QueueEntry const* find(EntryId id) const;
    [[nodiscard]] std::size_t size() const noexcept { return m_entries.size(); }
    // The oldest first.
    template <class F>
    void each(F work) const
    {
        for (auto const& [key, entry] : m_entries)
            work(entry);
    }

    // It stays in the queue: who proposes it takes its entries out.
    [[nodiscard]] std::optional<DungeonParty> find_party() const;
    // Who each entry still looks for, once those who could be with it are, the oldest first.
    [[nodiscard]] std::map<EntryId, RoleNeeds> needs() const;

private:
    struct Row // an entry, during a search
    {
        QueueEntry const* entry = nullptr;
        std::size_t kind = 0; // the same: nothing but their age differs
    };
    struct Search;

    [[nodiscard]] std::vector<Row> rows() const;
    [[nodiscard]] bool apart(EntryId a, EntryId b) const;

    QueueLimits m_limits;
    std::map<std::pair<Clock::time_point, EntryId>, QueueEntry> m_entries;
    std::unordered_map<EntryId, Clock::time_point> m_since;
    std::unordered_map<EntryId, std::set<EntryId>> m_apart;
};

// How long the last ones waited, for each slot and each role. Nobody yet: not known.
class WaitTimes
{
public:
    struct Known // in seconds
    {
        std::optional<std::uint32_t> mine; // of the rarest of its roles
        std::optional<std::uint32_t> average;
        std::optional<std::uint32_t> tank;
        std::optional<std::uint32_t> healer;
        std::optional<std::uint32_t> damage;
    };

    void add(std::uint32_t slot, std::uint8_t role, std::uint32_t seconds);
    [[nodiscard]] Known of(std::uint32_t slot, std::uint8_t roles) const;

private:
    static constexpr std::size_t kept = 20;
    std::map<std::pair<std::uint32_t, std::uint8_t>, std::deque<std::uint32_t>> m_times;
};

} // namespace cm::social
