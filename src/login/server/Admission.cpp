// SPDX-License-Identifier: MIT
#include "login/server/Admission.h"

#include "login/db/Settings.h"

#include <algorithm>
#include <array>
#include <format>

namespace cm::login
{

AdmissionSettings admission_settings(store::Settings const& settings)
{
    // Ranges checked by the definitions (AuthSettings.h).
    AdmissionSettings out;
    out.max_pending = static_cast<std::size_t>(settings.integer(setting::login_max_pending));
    out.queue_wait = std::chrono::milliseconds{settings.integer(setting::login_queue_wait)};
    out.max_per_address = static_cast<std::size_t>(settings.integer(setting::login_max_per_address));
    out.per_address_per_minute = static_cast<std::uint32_t>(settings.integer(setting::login_per_address_per_minute));
    out.exempt_loopback = settings.boolean(setting::login_exempt_loopback);
    return out;
}

Address address_of(boost::asio::ip::address const& address)
{
    if (address.is_v4())
        return Address{.key = address.to_v4().to_string(), .loopback = address.to_v4().is_loopback()};
    auto const v6 = address.to_v6();
    if (v6.is_v4_mapped())
    {
        auto const v4 = boost::asio::ip::make_address_v4(boost::asio::ip::v4_mapped, v6);
        return Address{.key = v4.to_string(), .loopback = v4.is_loopback()};
    }
    if (v6.is_loopback())
        return Address{.key = v6.to_string(), .loopback = true};
    // One subscriber gets a /64 (or more): limited as one address, or it would change address at every connection.
    auto const bytes = v6.to_bytes();
    std::array<std::uint16_t, 4> groups{};
    for (std::size_t i = 0; i < groups.size(); ++i)
        groups[i] = static_cast<std::uint16_t>((bytes[2 * i] << 8) | bytes[(2 * i) + 1]);
    return Address{.key = std::format("{:x}:{:x}:{:x}:{:x}::/64", groups[0], groups[1], groups[2], groups[3])};
}

AddressLimits::Verdict AddressLimits::arrive(
    Address const& address, Clock::time_point now, AdmissionSettings const& settings)
{
    auto const per_minute = settings.per_address_per_minute;
    if ((address.loopback && settings.exempt_loopback) || (settings.max_per_address == 0 && per_minute == 0))
        return Verdict::exempt;

    auto [found, added] = m_addresses.try_emplace(address.key);
    auto& entry = found->second;
    if (added)
    {
        entry.tokens = per_minute;
        entry.refilled = now;
    }
    else
        refill(entry, now, per_minute);

    if (settings.max_per_address != 0 && entry.open >= settings.max_per_address)
        return Verdict::too_many;
    if (per_minute != 0)
    {
        if (entry.tokens < 1)
            return Verdict::too_fast;
        entry.tokens -= 1;
    }
    ++entry.open;
    return Verdict::pass;
}

void AddressLimits::leave(Address const& address)
{
    auto const found = m_addresses.find(address.key);
    if (found != m_addresses.end() && found->second.open > 0)
        --found->second.open;
}

void AddressLimits::prune(Clock::time_point now, AdmissionSettings const& settings)
{
    auto const per_minute = settings.per_address_per_minute;
    std::erase_if(m_addresses, [&](auto& item) {
        auto& entry = item.second;
        if (entry.open > 0)
            return false;
        refill(entry, now, per_minute);
        return entry.tokens >= per_minute;
    });
}

std::size_t AddressLimits::open(std::string const& key) const
{
    auto const found = m_addresses.find(key);
    return found == m_addresses.end() ? 0 : found->second.open;
}

void AddressLimits::refill(Entry& entry, Clock::time_point now, std::uint32_t per_minute)
{
    if (now <= entry.refilled)
        return;
    std::chrono::duration<double> const elapsed = now - entry.refilled;
    entry.tokens = std::min<double>(per_minute, entry.tokens + (elapsed.count() * per_minute / 60.0));
    entry.refilled = now;
}

} // namespace cm::login
