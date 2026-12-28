// SPDX-License-Identifier: MIT
// Who may talk to the page, before any password: the rules, without a socket.
#pragma once

#include <boost/asio/ip/address.hpp>

#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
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
    // One machine has a whole /64 of IPv6 to itself: it counts as one address.
    [[nodiscard]] static boost::asio::ip::address key_of(boost::asio::ip::address const& address);

    std::map<boost::asio::ip::address, Entry> m_entries;
};

} // namespace cm::web
