// SPDX-License-Identifier: MIT
// What goes to the relays, and in what order.
//
//   one copy     for each relay, with the list of its sessions that hear it
//   the order    system, whispers, groups and guilds, channels, add-ons. A queue for each, for each relay: what one author says, or
//                one channel hears, stays in order
//   too much     the link is given a little at a time, so that it never drops anything; the rest waits here, bounded. When that is full
//                the least important goes first, the oldest first. All that is dropped is counted
//
// One thread. A relay's port is its link (ConnectionPort), or a test's.
#pragma once

#include "social/core/Types.h"

#include <cm/link/Connection.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/link/msg/SocialDungeon.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialGuild.h>
#include <cm/link/msg/SocialMap.h>
#include <cm/link/msg/SocialPeople.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <span>
#include <string_view>
#include <variant>

namespace cm::social
{

enum class Level : std::uint8_t
{
    system,
    whisper,
    group, // party, raid, guild, officer
    channel,
    addon,
};
inline constexpr std::size_t level_count = 5;

[[nodiscard]] std::string_view to_string(Level level) noexcept;

using Event = std::variant<link::msg::ChatEvent, link::msg::AddonEvent, link::msg::SystemEvent,
                           link::msg::ChannelEvent, link::msg::GuildEvent,
                           // Contacts, /who, announcements
                           link::msg::ContactEvent, link::msg::WhoResult, link::msg::WhoisResult,
                           link::msg::AnnounceEvent,
                           // Groups
                           link::msg::GroupEvent,
                           // The dungeon finder
                           link::msg::DungeonEvent,
                           // The calendar
                           link::msg::CalendarEvent>;

// Where a relay's events go.
class RelayPort
{
public:
    virtual ~RelayPort() = default;
    // Bytes waiting in the link at this priority (frame headers included).
    [[nodiscard]] virtual std::size_t queued(link::Priority priority) const = 0;
    // Hands the event over; false if the link refused it (closed, or its queue full: the stream is lost).
    virtual bool send(Event const& event) = 0;
};

// A relay's link as a port.
class ConnectionPort final : public RelayPort
{
public:
    explicit ConnectionPort(std::shared_ptr<link::Connection> connection) : m_connection(std::move(connection)) {}
    [[nodiscard]] std::size_t queued(link::Priority priority) const override;
    bool send(Event const& event) override;

private:
    std::shared_ptr<link::Connection> m_connection;
};

struct DistributorLimits
{
    std::size_t window = 262'144;        // bytes handed to a relay's link per priority, at most, at a time
    std::size_t queue_bytes = 4'194'304; // what may wait here per relay
};

struct RelayCounters
{
    std::uint64_t messages = 0;   // events handed to the link
    std::uint64_t recipients = 0; // the sessions they named
    std::uint64_t failed = 0;     // refused by the link
    std::array<std::uint64_t, level_count> sent{};
    std::array<std::uint64_t, level_count> dropped{}; // the queue was full
    std::array<std::size_t, level_count> waiting{};   // now
    std::size_t waiting_bytes = 0;                    // now
};

class Distributor
{
public:
    explicit Distributor(DistributorLimits limits = {}) : m_limits(limits) {}

    void attach(ProcessId relay, std::shared_ptr<RelayPort> port);
    // The relay's link is gone: what waited for it is dropped (counted as `lost`).
    void detach(ProcessId relay);
    [[nodiscard]] bool attached(ProcessId relay) const { return m_relays.contains(relay); }

    // `event` for these recipients: one copy per relay with its sessions (its `sessions` is replaced). Recipients on a
    // relay that is not attached are counted (`unroutable`).
    void deliver(Level level, Event const& event, std::span<const link::msg::Route> recipients);
    void deliver(Level level, Event const& event, link::msg::Route const& recipient);

    // Hands what fits to every relay's link. True when something still waits: pump again soon.
    bool pump();
    [[nodiscard]] bool backlog() const noexcept;

    [[nodiscard]] std::map<ProcessId, RelayCounters> counters() const;
    [[nodiscard]] std::uint64_t unroutable() const noexcept { return m_unroutable; }
    [[nodiscard]] std::uint64_t lost() const noexcept { return m_lost; }
    [[nodiscard]] DistributorLimits const& limits() const noexcept { return m_limits; }

private:
    struct Item
    {
        Event event;
        std::size_t size = 0;
    };
    struct Relay
    {
        std::shared_ptr<RelayPort> port;
        std::array<std::deque<Item>, level_count> queues;
        RelayCounters counters;
    };

    void push(Relay& relay, Level level, Event event);
    // True when something still waits for this relay.
    bool pump(Relay& relay);

    DistributorLimits m_limits;
    std::map<ProcessId, Relay> m_relays;
    std::uint64_t m_unroutable = 0;
    std::uint64_t m_lost = 0;
};

} // namespace cm::social
