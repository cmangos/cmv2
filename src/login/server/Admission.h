// SPDX-License-Identifier: MIT
// The admission of the login port: what a new connection passes before the login state machine serves it.
// The port faces the Internet: a flood (a restart of the centre, when every player comes back; an attack) must neither
// exhaust the server nor let one address take every place, and the real players must not pay for it.
//
//   accepted ──► its address: connections at once (max_per_address), new ones per minute (per_address_per_minute)
//      │            over a limit: refused
//      ├──► fewer than max_pending logins in progress (not authenticated yet)? ──► served at once
//      └──► otherwise it waits for a place, oldest first, queue_wait at most ──► served, or refused (busy)
//
// Refused: its first request is answered "busy" (AuthResult::db_busy, "Could not log in at this time. Please try
// again later."), then it is closed; nothing is computed for it. (Beyond waiting_per_pending x max_pending refusals
// waiting for their request at once, closed without an answer.) Served: the login's own timeouts apply
// (LoginSettings: the first request within challenge_timeout, each later step within step_timeout), and a connection
// that times out before it is authenticated is counted as slow. A login refused with an answer (wrong password, ban...)
// gives its place back at once; it stays open for its client to read the answer (refused_timeout at most), still
// counted for its address.
//
// An address: an IPv4 address, or the /64 of an IPv6 one (what one subscriber gets). Connections from this machine
// (127.0.0.0/8, ::1) skip the per-address limits by default (exempt_loopback): the load tests run from it, and a proxy
// in front of the port would make every client come from it. The global limits always apply.
#pragma once

#include <cm/store/Settings.h>

#include <boost/asio/ip/address.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

namespace cm::login
{

struct AdmissionSettings
{
    // Logins in progress at once: served connections not authenticated yet.
    std::size_t max_pending = 1000;
    // How long a connection beyond waits for a place before it is refused (0: refused at once). At most
    // waiting_per_pending × max_pending wait; the others are refused at once.
    std::chrono::milliseconds queue_wait{3000};
    // Connections at once from one address, in any state (0: no limit).
    std::size_t max_per_address = 20;
    // New connections per minute from one address, after a burst of as many (0: no limit).
    std::uint32_t per_address_per_minute = 60;
    // Connections from this machine skip the per-address limits.
    bool exempt_loopback = true;
};

// How many connections may wait for a place, per place.
inline constexpr std::size_t waiting_per_pending = 8;

[[nodiscard]] AdmissionSettings admission_settings(store::Settings const& settings);

// Where a connection comes from, for the per-address limits.
struct Address
{
    std::string key;       // "203.0.113.7", or "2001:db8:1:2::/64"
    bool loopback = false; // 127.0.0.0/8, ::1 (an IPv4-mapped one too)
};

[[nodiscard]] Address address_of(boost::asio::ip::address const& address);

struct AdmissionCounters
{
    std::uint64_t served = 0;          // given a place, at once or after waiting
    std::uint64_t waited = 0;          // of them, after waiting
    std::uint64_t refused_busy = 0;    // no place within queue_wait, or too many waiting
    std::uint64_t refused_address = 0; // too many connections at once from its address
    std::uint64_t refused_rate = 0;    // too many new connections per minute from its address
    std::uint64_t closed_slow = 0;     // served, then timed out before it was authenticated (slow or silent)
    std::uint64_t closed_idle = 0;     // authenticated, then silent beyond the idle timeout
    std::uint64_t peak_pending = 0;
    std::uint64_t peak_waiting = 0;
};

// The per-address limits: what each address has open, and a bucket of new connections refilled continuously
// (per_address_per_minute tokens at most, as many per minute). No input/output, the clock given: tested alone.
class AddressLimits
{
public:
    using Clock = std::chrono::steady_clock;

    enum class Verdict : std::uint8_t
    {
        pass,     // counted open: leave() when it closes
        exempt,   // not counted (the loopback, or no limit set)
        too_many, // max_per_address open already
        too_fast, // its bucket is empty
    };

    // A new connection from `address`.
    [[nodiscard]] Verdict arrive(Address const& address, Clock::time_point now, AdmissionSettings const& settings);
    // A connection that passed closes.
    void leave(Address const& address);
    // Forgets the addresses with nothing open and a full bucket (nothing to remember).
    void prune(Clock::time_point now, AdmissionSettings const& settings);

    [[nodiscard]] std::size_t tracked() const noexcept { return m_addresses.size(); }
    [[nodiscard]] std::size_t open(std::string const& key) const;

private:
    struct Entry
    {
        std::size_t open = 0;
        double tokens = 0;
        Clock::time_point refilled{};
    };

    static void refill(Entry& entry, Clock::time_point now, std::uint32_t per_minute);

    std::unordered_map<std::string, Entry> m_addresses;
};

} // namespace cm::login
