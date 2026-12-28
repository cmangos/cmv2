// SPDX-License-Identifier: MIT
#include <cm/supervise/LogFollowers.h>
#include <cm/supervise/LogOrders.h>

#include <algorithm>
#include <utility>

namespace cm::supervise
{

namespace
{

LogEvent event_of(LogEvent::Kind kind, const std::string& process)
{
    LogEvent event;
    event.kind = kind;
    event.process = process;
    return event;
}

} // namespace

std::string_view to_string(LogEvent::Kind kind) noexcept
{
    switch (kind)
    {
    case LogEvent::Kind::lines: return "lines";
    case LogEvent::Kind::followed: return "followed";
    case LogEvent::Kind::unlinked: return "unlinked";
    case LogEvent::Kind::ended: return "ended";
    case LogEvent::Kind::failed: return "failed";
    }
    return "unknown";
}

LogFollowers::ConsoleId LogFollowers::add_console(cm::log::Level level, Match match, Emit emit)
{
    auto const id = m_next_console++;
    auto& console = m_consoles[id];
    console.level = level;
    console.match = std::move(match);
    console.emit = std::move(emit);
    std::vector<ProcessKey> selected;
    for (auto& [key, process] : m_processes)
    {
        if (console.match && console.match(key))
        {
            process.consoles.insert(id);
            selected.push_back(key);
        }
    }
    for (auto const key : selected)
        update(key);
    return id;
}

void LogFollowers::remove_console(ConsoleId console)
{
    if (m_consoles.erase(console) == 0)
        return;
    std::vector<ProcessKey> touched;
    for (auto& [key, process] : m_processes)
    {
        process.told.erase(console);
        if (process.consoles.erase(console) > 0)
            touched.push_back(key);
    }
    for (auto const key : touched)
        update(key);
}

void LogFollowers::linked(ProcessKey key, std::string name, Send send)
{
    auto& process = m_processes[key];
    process.name = std::move(name);
    process.send = std::move(send);
    process.linked = true;
    process.link = m_next_link++;
    process.told.clear();
    process.asked.reset(); // a new link: nothing is followed on it yet
    process.state.reset();
    process.waiting = false;
    process.stop_sent = false;
    process.consoles.clear();
    for (auto const& [id, console] : m_consoles)
    {
        if (console.match && console.match(key))
            process.consoles.insert(id);
    }
    update(key);
}

void LogFollowers::unlinked(ProcessKey key)
{
    auto const it = m_processes.find(key);
    if (it == m_processes.end() || !it->second.linked)
        return;
    auto& process = it->second;
    process.linked = false;
    process.send = nullptr;
    process.asked.reset();
    process.state.reset();
    process.waiting = false;
    process.told.clear();
    ++process.link; // an answer still to come is of the old link
    auto const consoles = process.consoles;
    auto const event = event_of(LogEvent::Kind::unlinked, process.name);
    for (auto const id : consoles)
        emit(id, event);
}

void LogFollowers::ended(ProcessKey key)
{
    auto const it = m_processes.find(key);
    if (it == m_processes.end())
        return;
    auto const consoles = it->second.consoles;
    auto const event = event_of(LogEvent::Kind::ended, it->second.name);
    m_processes.erase(it);
    for (auto const id : consoles)
        emit(id, event);
}

void LogFollowers::lines(ProcessKey key, const link::msg::LogLines& batch)
{
    auto const it = m_processes.find(key);
    if (it == m_processes.end() || !it->second.linked)
        return;
    auto& process = it->second;
    if (process.consoles.empty())
    {
        // Nobody follows it, yet it sends: an answer was missed (a follow or a stop that came too late). Told to stop,
        // once on this link; its lines go nowhere.
        if (!process.stop_sent && process.send)
        {
            process.stop_sent = true;
            process.send(link::msg::LogFollow{false, link::LogLevel::info},
                         [](cm::expected<link::msg::LogLevelState, std::string> const&) {});
        }
        return;
    }
    if (!process.asked && !process.waiting)
    {
        // Its follow failed (no answer in time) but it follows: asked again, its consoles told again.
        process.told.clear();
        update(key);
    }
    auto const consoles = process.consoles;
    auto const name = process.name;
    for (auto const id : consoles)
    {
        auto const found = m_consoles.find(id);
        if (found == m_consoles.end())
            continue;
        auto& console = found->second;
        auto event = event_of(LogEvent::Kind::lines, name);
        auto const wanted = wire_level(console.level);
        for (auto const& line : batch.lines)
        {
            if (line.level <= wanted)
                event.lines.push_back(line);
        }
        auto& lost_here = console.lost[key];
        event.lost = batch.lost + lost_here;
        if (event.lines.empty() && event.lost == 0)
            continue;
        if (console.emit && console.emit(event))
            lost_here = 0;
        else
            lost_here = event.lost + event.lines.size();
    }
}

std::optional<cm::log::Level> LogFollowers::followed_at(ProcessKey process) const
{
    auto const it = m_processes.find(process);
    if (it == m_processes.end())
        return std::nullopt;
    return it->second.asked;
}

std::vector<std::string> LogFollowers::followed_by(ConsoleId console) const
{
    std::vector<std::string> out;
    for (auto const& [key, process] : m_processes)
    {
        if (process.linked && process.consoles.contains(console))
            out.push_back(process.name);
    }
    return out;
}

void LogFollowers::update(ProcessKey key)
{
    auto const it = m_processes.find(key);
    if (it == m_processes.end())
        return;
    auto& process = it->second;
    if (!process.linked || !process.send)
        return;
    // The most detailed level its consoles ask (a higher Level is more detailed).
    std::optional<cm::log::Level> wanted;
    for (auto const id : process.consoles)
    {
        if (auto const console = m_consoles.find(id); console != m_consoles.end())
            wanted = std::max(wanted.value_or(cm::log::Level::error), console->second.level);
    }
    if (wanted == process.asked)
        return tell_followed(process); // the same subscription: a console that joined is told with the last answer
    if (!wanted && !process.asked)
        return;

    link::msg::LogFollow order;
    order.follow = wanted.has_value();
    order.level = wire_level(wanted.value_or(process.asked.value_or(cm::log::Level::error)));
    process.asked = wanted;
    if (order.follow)
        process.stop_sent = false;
    process.waiting = true;
    std::weak_ptr<LogFollowers*> const weak = m_self;
    auto const link = process.link;
    process.send(order, [weak, key, link](cm::expected<link::msg::LogLevelState, std::string> answer) {
        auto const self = weak.lock();
        if (!self)
            return;
        auto& followers = **self;
        auto const found = followers.m_processes.find(key);
        if (found == followers.m_processes.end() || found->second.link != link)
            return; // another link since: its own request
        auto& answered = found->second;
        answered.waiting = false;
        if (answer)
        {
            answered.state = *answer;
            return followers.tell_followed(answered);
        }
        // Not followed: each console is told once; a console that comes later asks again.
        answered.asked.reset();
        auto event = event_of(LogEvent::Kind::failed, answered.name);
        event.detail = answer.error();
        auto const consoles = answered.consoles;
        for (auto const id : consoles)
        {
            if (answered.told.insert(id).second)
                followers.emit(id, event);
        }
    });
}

void LogFollowers::tell_followed(Process& process)
{
    if (process.waiting || !process.state || !process.asked)
        return; // told with the answer
    auto event = event_of(LogEvent::Kind::followed, process.name);
    event.state = process.state;
    auto const consoles = process.consoles;
    for (auto const id : consoles)
    {
        if (process.told.insert(id).second)
            emit(id, event);
    }
}

void LogFollowers::emit(ConsoleId id, const LogEvent& event)
{
    auto const it = m_consoles.find(id);
    if (it != m_consoles.end() && it->second.emit)
        static_cast<void>(it->second.emit(event));
}

} // namespace cm::supervise
