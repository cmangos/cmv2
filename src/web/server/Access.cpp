// SPDX-License-Identifier: MIT
#include "web/server/Access.h"

#include <algorithm>
#include <ranges>

namespace cm::web
{

namespace ip = boost::asio::ip;

namespace
{

char lower(char c) noexcept
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool same(std::string_view a, std::string_view b) noexcept
{
    return std::ranges::equal(a, b, [](char x, char y) { return lower(x) == lower(y); });
}

ip::address plain(ip::address const& address)
{
    if (address.is_v6() && address.to_v6().is_v4_mapped())
        return ip::make_address_v4(ip::v4_mapped, address.to_v6());
    return address;
}

// "name:8090" -> "name"; "[::1]:8090" -> "::1". Nothing when it is not a host.
std::optional<std::string_view> name_in(std::string_view host) noexcept
{
    auto const is_port = [](std::string_view text) {
        return text.empty() || (text.front() == ':' && text.size() <= 6 && std::ranges::all_of(text.substr(1), [](char c) { return c >= '0' && c <= '9'; }));
    };
    if (host.starts_with('['))
    {
        auto const end = host.find(']');
        if (end == std::string_view::npos || !is_port(host.substr(end + 1)))
            return std::nullopt;
        return host.substr(1, end - 1);
    }
    auto const end = std::min(host.find(':'), host.size());
    if (end == 0 || !is_port(host.substr(end)))
        return std::nullopt;
    return host.substr(0, end);
}

} // namespace

std::vector<std::string> split_names(std::string_view text)
{
    std::vector<std::string> out;
    std::string one;
    for (char const c : text)
    {
        if (c == ',' || c == ' ')
        {
            if (!one.empty())
                out.push_back(std::move(one));
            one.clear();
        }
        else
            one += lower(c);
    }
    if (!one.empty())
        out.push_back(std::move(one));
    return out;
}

bool is_our_host(std::string_view host, std::vector<std::string> const& names) noexcept
{
    auto const name = name_in(host);
    if (!name)
        return false;
    boost::system::error_code not_an_address;
    (void)ip::make_address(*name, not_an_address);
    return !not_an_address || same(*name, "localhost") || std::ranges::any_of(names, [&](auto const& one) { return same(*name, one); });
}

bool is_same_origin(std::string_view origin, std::string_view host) noexcept
{
    for (std::string_view const scheme : {"http://", "https://"})
        if (origin.starts_with(scheme))
            return !host.empty() && same(origin.substr(scheme.size()), host);
    return false; // "null" too: a page from a file, or from a sandbox
}

bool is_this_machine(ip::address const& peer, ip::address const& own) noexcept
{
    auto const from = plain(peer);
    return from.is_loopback() || from == plain(own);
}

cm::expected<std::vector<ip::address>, std::string> split_addresses(std::string_view text)
{
    std::vector<ip::address> out;
    for (auto const& one : split_names(text))
    {
        boost::system::error_code not_an_address;
        out.push_back(plain(ip::make_address(one, not_an_address)));
        if (not_an_address)
            return cm::unexpected("'" + one + "' is not an address");
    }
    return out;
}

bool is_one_of(ip::address const& address, std::vector<ip::address> const& proxies) noexcept
{
    return std::ranges::find(proxies, plain(address)) != proxies.end();
}

ip::address who_asks(ip::address const& peer, std::vector<std::string_view> const& forwarded, std::vector<ip::address> const& proxies)
{
    auto out = plain(peer);
    for (auto text : forwarded | std::views::reverse)
        while (!text.empty())
        {
            if (!is_one_of(out, proxies))
                return out;
            auto const comma = text.rfind(',');
            auto one = comma == std::string_view::npos ? text : text.substr(comma + 1);
            text = comma == std::string_view::npos ? std::string_view{} : text.substr(0, comma);
            while (one.starts_with(' '))
                one.remove_prefix(1);
            while (one.ends_with(' '))
                one.remove_suffix(1);
            boost::system::error_code not_an_address;
            auto const next = ip::make_address(one, not_an_address);
            if (not_an_address)
                return out;
            out = plain(next);
        }
    return out;
}

ip::address range_of(ip::address const& address)
{
    auto known = plain(address);
    if (known.is_v4() || known.is_loopback())
        return known;
    auto bytes = known.to_v6().to_bytes();
    std::ranges::fill(bytes | std::views::drop(8), static_cast<unsigned char>(0));
    return ip::address_v6{bytes};
}

Room room_for(ip::address const& peer, std::span<Held const> held, std::size_t most, std::size_t per_address)
{
    std::map<ip::address, std::size_t> count;
    for (auto const& one : held)
        ++count[range_of(one.peer)];
    if (count[range_of(peer)] >= per_address)
        return {.is_refused = true, .leaves = {}};
    if (held.size() < most)
        return {};
    Held const* leaves = nullptr;
    std::size_t of_leaves = 0;
    for (auto const& one : held)
        if (auto const of_one = count[range_of(one.peer)];
            one.may_go && (leaves == nullptr || of_one > of_leaves || (of_one == of_leaves && one.number < leaves->number)))
        {
            leaves = &one;
            of_leaves = of_one;
        }
    if (leaves == nullptr)
        return {.is_refused = true, .leaves = {}};
    return {.is_refused = false, .leaves = leaves->number};
}

std::optional<std::chrono::seconds> Attempts::take(ip::address const& address, Clock::time_point now)
{
    std::erase_if(m_entries, [now](auto const& one) { return now - one.second.last >= forgotten_after; });
    auto const key = range_of(address);
    auto found = m_entries.find(key);
    if (found == m_entries.end())
    {
        if (m_entries.size() >= max_addresses) // the one that has been quiet for the longest time makes room
            m_entries.erase(std::ranges::min_element(m_entries, {}, [](auto const& one) { return one.second.last; }));
        found = m_entries.emplace(key, Entry{}).first;
    }
    auto& entry = found->second;
    if (entry.tries >= free_tries && now - entry.last < wait)
        return std::chrono::ceil<std::chrono::seconds>(wait - (now - entry.last));
    ++entry.tries;
    entry.last = now;
    return std::nullopt;
}

void Attempts::clear(ip::address const& address)
{
    m_entries.erase(range_of(address));
}

} // namespace cm::web
