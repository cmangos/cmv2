// SPDX-License-Identifier: MIT
// The friends and the ignored of the characters in the world of a realm: a copy of what the store keeps, loaded when a character comes,
// changed only by the store's answers, dropped when it leaves.
//
//   loads        several lists at once; one that failed is asked again a little later. While it is asked again, the copy held goes
//                on. A write answered while a load is on its way makes that load old for its holder: asked again
//   a new link   to the store: every list is asked again, for what changed meanwhile was told to nobody
//   index        who has a character as a friend, among those in the world: they are told when it comes and goes
//
// No network: next_load() says what to ask, loaded() and failed() bring the answer. One thread.
#pragma once

#include "social/core/Types.h"

#include <cm/link/msg/SocialContacts.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cm::social
{

struct ContactLimits
{
    std::chrono::milliseconds retry{2'000};
};

struct ContactCounters
{
    std::uint64_t loads = 0;   // ContactsLoad sent
    std::uint64_t loaded = 0;  // ... answered
    std::uint64_t failed = 0;  // ... failed: asked again
    std::uint64_t lists = 0;   // lists received
    std::uint64_t stale = 0;   // a list's answer older than a write: asked again
    std::uint64_t written = 0; // rows changed by a write's answer
    std::uint64_t gone = 0;    // ContactGone applied
    std::uint64_t revalidations = 0;
};

class Contacts
{
public:
    struct List
    {
        bool loaded = false; // its first answer came
        std::map<Guid, link::msg::StoredContact> rows;
        std::size_t friends = 0;
        std::size_t ignores = 0;
        std::uint64_t generation = 0; // grows with each write applied
    };

    explicit Contacts(RealmId realm, ContactLimits limits = {});

    // ---- Presence ----
    // A character in the world: its list is asked unless held.
    void entered(Guid guid);
    void offline(Guid guid);

    // ---- The link to the store ----
    void connected();
    void disconnected();
    [[nodiscard]] bool link_up() const noexcept { return m_connected; }
    [[nodiscard]] std::optional<link::msg::ContactsLoad> next_load(Clock::time_point now);
    // `ready`: the holders whose list came for the first time.
    void loaded(link::msg::ContactsLoad const& asked, link::msg::ContactsLoaded const& reply,
                std::vector<Guid>& ready);
    void failed(link::msg::ContactsLoad const& asked, Clock::time_point now);
    // A write's answer: the row as it is now (flags 0: gone).
    void written(Guid holder, link::msg::StoredContact const& row);
    // A character deleted or renamed: the lists held that named it. The holders in the world whose list changed.
    std::vector<Guid> gone(link::msg::ContactGone const& gone);

    // ---- Questions ----
    [[nodiscard]] List const* list(Guid holder) const;
    // Whether `receiver`'s list ignores `sender` (its list not held: no).
    [[nodiscard]] bool ignores(Guid receiver, Guid sender) const;
    // The holders in the world that have `guid` as a friend.
    [[nodiscard]] std::vector<Guid> friend_of(Guid guid) const;
    [[nodiscard]] ContactLimits const& limits() const noexcept { return m_limits; }

    [[nodiscard]] std::size_t lists() const noexcept { return m_lists.size(); }
    [[nodiscard]] std::size_t waiting() const noexcept { return m_want.size() + m_loading.size(); }
    [[nodiscard]] ContactCounters const& counters() const noexcept { return m_counters; }

private:
    void set_row(Guid holder, List& list, link::msg::StoredContact const& row);
    void unindex(Guid holder, List const& list);

    RealmId m_realm;
    ContactLimits m_limits;
    bool m_connected = false;
    Clock::time_point m_retry_at{};
    std::unordered_map<Guid, List> m_lists;
    std::set<Guid> m_want;                               // lists to ask
    std::unordered_map<Guid, std::uint64_t> m_loading;   // asked: the list's generation then
    std::unordered_map<Guid, std::unordered_set<Guid>> m_friend_of; // friend → holders in the world
    ContactCounters m_counters;
};

} // namespace cm::social
