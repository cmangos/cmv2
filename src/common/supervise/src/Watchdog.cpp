// SPDX-License-Identifier: MIT
#include <cm/supervise/Watchdog.h>

#include <algorithm>
#include <utility>

namespace cm::supervise
{

Watchdog::Watch& Watchdog::Watch::operator=(Watch&& other) noexcept
{
    if (this != &other)
    {
        if (m_entry)
            m_entry->active.store(false, std::memory_order_relaxed);
        m_entry = std::move(other.m_entry);
    }
    return *this;
}

Watchdog::Watch::~Watch()
{
    if (m_entry)
        m_entry->active.store(false, std::memory_order_relaxed);
}

void Watchdog::Watch::pet() noexcept
{
    if (m_entry)
        m_entry->last.store(Clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

Watchdog::Watch Watchdog::watch(std::string name, std::chrono::milliseconds limit)
{
    auto entry = std::make_shared<Watch::Entry>();
    entry->name = std::move(name);
    entry->limit = limit;
    entry->last.store(Clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    std::lock_guard const lock{m_mutex};
    m_entries.push_back(entry);
    return Watch{std::move(entry)};
}

std::optional<Watchdog::Stuck> Watchdog::check(Clock::time_point now)
{
    std::lock_guard const lock{m_mutex};
    std::erase_if(m_entries, [](auto const& entry) { return !entry->active.load(std::memory_order_relaxed); });
    std::optional<Stuck> worst;
    for (auto const& entry : m_entries)
    {
        auto const last = Clock::time_point{Clock::duration{entry->last.load(std::memory_order_relaxed)}};
        auto const silent = std::chrono::duration_cast<std::chrono::milliseconds>(now - last);
        if (silent <= entry->limit)
            continue;
        if (!worst || silent - entry->limit > worst->silent - worst->limit)
            worst = Stuck{entry->name, silent, entry->limit};
    }
    return worst;
}

std::size_t Watchdog::size() const
{
    std::lock_guard const lock{m_mutex};
    return static_cast<std::size_t>(std::ranges::count_if(
        m_entries, [](auto const& entry) { return entry->active.load(std::memory_order_relaxed); }));
}

} // namespace cm::supervise
