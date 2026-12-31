// SPDX-License-Identifier: MIT
#include "social/core/Distributor.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace cm::social
{

namespace msg = link::msg;
using link::Priority;

namespace
{

Priority priority_of(Level level)
{
    return level == Level::addon ? Priority::p3 : Priority::p2;
}

std::size_t size_of(Event const& event)
{
    return std::visit([](auto const& message) { return link::encoded_size(message) + link::frame_header_size; },
                      event);
}

std::vector<msg::Recipient>& recipients_of(Event& event)
{
    return std::visit([](auto& message) -> std::vector<msg::Recipient>& { return message.to; }, event);
}

std::size_t recipients_in(Event const& event)
{
    return std::visit([](auto const& message) { return message.to.size(); }, event);
}

} // namespace

std::string_view to_string(Level level) noexcept
{
    switch (level)
    {
    case Level::system: return "system";
    case Level::whisper: return "whisper";
    case Level::group: return "group";
    case Level::channel: return "channel";
    case Level::addon: return "addon";
    }
    return "?";
}

std::size_t ConnectionPort::queued(Priority priority) const
{
    return m_connection->stats().priorities[static_cast<std::size_t>(priority)].queued_bytes;
}

bool ConnectionPort::send(Event const& event)
{
    return std::visit([this](auto const& message) { return m_connection->notify(message).has_value(); }, event);
}

void Distributor::attach(ProcessId relay, std::shared_ptr<RelayPort> port)
{
    auto& state = m_relays[relay];
    state.port = std::move(port);
}

void Distributor::detach(ProcessId relay)
{
    auto const it = m_relays.find(relay);
    if (it == m_relays.end())
        return;
    for (auto const& queue : it->second.queues)
        m_lost += queue.size();
    m_relays.erase(it);
}

void Distributor::deliver(Level level, Event const& event, Route const& recipient)
{
    deliver(level, event, std::span<const Route>{&recipient, 1});
}

void Distributor::deliver(Level level, Event const& event, std::span<const Route> recipients)
{
    std::map<ProcessId, std::vector<msg::Recipient>> by_relay;
    for (auto const& route : recipients)
        by_relay[route.relay].push_back({.session = route.session, .character = route.character});
    for (auto const& [relay, its] : by_relay)
    {
        auto const it = m_relays.find(relay);
        if (it == m_relays.end())
        {
            m_unroutable += its.size();
            continue;
        }
        // A list is bounded (max_recipients): a larger audience on one relay leaves in several copies.
        for (std::size_t first = 0; first < its.size(); first += msg::max_recipients)
        {
            auto const some = std::span{its}.subspan(first).first(std::min(its.size() - first, msg::max_recipients));
            auto copy = event;
            recipients_of(copy).assign(some.begin(), some.end());
            push(it->second, level, std::move(copy));
        }
        pump(it->second);
    }
}

void Distributor::push(Relay& relay, Level level, Event event)
{
    auto const size = size_of(event);
    auto& counters = relay.counters;
    auto const index = static_cast<std::size_t>(level);
    while (counters.waiting_bytes + size > m_limits.queue_bytes)
    {
        // The lowest level below this one that has something waiting loses its oldest; none: this one is dropped.
        std::size_t victim = level_count;
        for (std::size_t lower = level_count; lower-- > index + 1;)
        {
            if (!relay.queues[lower].empty())
            {
                victim = lower;
                break;
            }
        }
        if (victim == level_count)
        {
            ++counters.dropped[index];
            return;
        }
        auto& queue = relay.queues[victim];
        counters.waiting_bytes -= queue.front().size;
        queue.pop_front();
        ++counters.dropped[victim];
    }
    counters.waiting_bytes += size;
    relay.queues[index].push_back(Item{std::move(event), size});
}

bool Distributor::pump()
{
    bool more = false;
    for (auto& [id, relay] : m_relays)
        more = pump(relay) || more;
    return more;
}

bool Distributor::pump(Relay& relay)
{
    if (relay.counters.waiting_bytes == 0)
        return false;
    std::array<std::size_t, link::priority_count> in_link{};
    in_link[static_cast<std::size_t>(Priority::p2)] = relay.port->queued(Priority::p2);
    in_link[static_cast<std::size_t>(Priority::p3)] = relay.port->queued(Priority::p3);
    auto& counters = relay.counters;
    for (std::size_t index = 0; index < level_count; ++index)
    {
        auto const priority = static_cast<std::size_t>(priority_of(static_cast<Level>(index)));
        auto& queue = relay.queues[index];
        while (!queue.empty() && in_link[priority] < m_limits.window)
        {
            auto& item = queue.front();
            if (relay.port->send(item.event))
            {
                ++counters.messages;
                counters.recipients += recipients_in(item.event);
                ++counters.sent[index];
            }
            else
                ++counters.failed;
            in_link[priority] += item.size;
            counters.waiting_bytes -= item.size;
            queue.pop_front();
        }
    }
    return counters.waiting_bytes > 0;
}

bool Distributor::backlog() const noexcept
{
    return std::ranges::any_of(m_relays, [](auto const& item) { return item.second.counters.waiting_bytes > 0; });
}

std::map<ProcessId, RelayCounters> Distributor::counters() const
{
    std::map<ProcessId, RelayCounters> out;
    for (auto const& [id, relay] : m_relays)
    {
        auto counters = relay.counters;
        for (std::size_t index = 0; index < level_count; ++index)
            counters.waiting[index] = relay.queues[index].size();
        out.emplace(id, counters);
    }
    return out;
}

} // namespace cm::social
