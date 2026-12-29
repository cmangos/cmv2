// SPDX-License-Identifier: MIT
// Who may talk to the page, before any password: the rules, without a socket.
#pragma once

#include <cm/bytes/Expected.h>

#include <boost/asio/ip/address.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::web
{

// --- Under which name, from which page ---

// The names of the setting web.names, in lower case.
[[nodiscard]] std::vector<std::string> split_names(std::string_view text);

// Whether a header `Host` names us: an address, localhost, or one of `names`. Any other name may be that of a hostile site which
// now points to this machine (DNS rebinding): its page would be taken for ours by the browser.
[[nodiscard]] bool is_our_host(std::string_view host, std::vector<std::string> const& names) noexcept;

// Whether a header `Origin` is a page that came from this very `host`.
[[nodiscard]] bool is_same_origin(std::string_view origin, std::string_view host) noexcept;

// Whether both ends of a connection are on this machine.
[[nodiscard]] bool is_this_machine(boost::asio::ip::address const& peer, boost::asio::ip::address const& own) noexcept;

// The addresses of the setting web.proxies; an error names what is not one.
[[nodiscard]] cm::expected<std::vector<boost::asio::ip::address>, std::string> split_addresses(std::string_view text);

[[nodiscard]] bool is_one_of(boost::asio::ip::address const& address, std::vector<boost::asio::ip::address> const& proxies) noexcept;

// Who asks: `peer`; or, when it is a proxy of ours, the one it speaks for. That is the last address of X-Forwarded-For
// (`forwarded`: its values, in their order) that is not a proxy of ours: those before it are what the client itself said, and may be
// anything.
[[nodiscard]] boost::asio::ip::address who_asks(boost::asio::ip::address const& peer, std::vector<std::string_view> const& forwarded,
    std::vector<boost::asio::ip::address> const& proxies);

// Whom an address counts for: an IPv4 one, itself; an IPv6 one, its whole /64, which one machine has to itself.
[[nodiscard]] boost::asio::ip::address range_of(boost::asio::ip::address const& address);

// --- How many connections ---

struct Held // a connection there is
{
    boost::asio::ip::address peer;
    std::uint64_t number = 0; // smaller: older
    bool may_go = false;      // nobody waits for what it does: it says nothing, or does not read its answer
};
struct Room
{
    bool is_refused = false;
    std::optional<std::uint64_t> leaves; // the number of the one that gives its place
};
// Whether one more may come from `peer`: `per_address` at most from one range, `most` in all. When every place is taken, the range
// that holds the most of them gives its oldest one: who only holds places does not keep the others out.
[[nodiscard]] Room room_for(boost::asio::ip::address const& peer, std::span<Held const> held, std::size_t most, std::size_t per_address);

// --- How often a password may be tried ---

// Per address: `free_tries` wrong ones, then one a minute. A try is counted before its password is looked at, so that many at once
// count too; the right password clears them.
class Attempts
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int free_tries = 8;
    static constexpr std::chrono::seconds wait{60};
    static constexpr std::chrono::minutes forgotten_after{10};
    static constexpr std::size_t max_addresses = 4096;

    // Counts a try. Not allowed: how long to wait.
    [[nodiscard]] std::optional<std::chrono::seconds> take(boost::asio::ip::address const& address, Clock::time_point now);
    void clear(boost::asio::ip::address const& address);
    [[nodiscard]] std::size_t size() const noexcept { return m_entries.size(); }

private:
    struct Entry
    {
        int tries = 0;
        Clock::time_point last;
    };
    std::map<boost::asio::ip::address, Entry> m_entries; // by range_of
};

} // namespace cm::web
