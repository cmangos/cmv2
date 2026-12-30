// SPDX-License-Identifier: MIT
#include "social/calendar/Calendar.h"

#include <utility>
#include <vector>

namespace cm::social
{

namespace msg = link::msg;

namespace
{

constexpr std::size_t max_waiting = 5; // of a session: its client asks for one change at a time

} // namespace

void Calendar::command(msg::Route const& from, msg::CalendarCommand const& command)
{
    auto& waiting = (*m_waiting)[from.session];
    if (waiting >= max_waiting)
        return failed(from);
    ++waiting;
    msg::CalendarAsk ask{.realm = m_realm, .account = command.account, .character = command.character, .two_sides = m_rules.share(Together::group),
        .request = command.request};
    auto const done = [this, all = std::weak_ptr{m_waiting}, from, asker = Guid{command.character}](std::optional<msg::CalendarDone> const& answer) {
        auto const still = all.lock();
        if (!still)
            return;
        if (auto const at = still->find(from.session); at != still->end() && --at->second == 0)
            still->erase(at);
        if (answer)
            answered(from, asker, *answer);
        else
            failed(from);
    };
    if (!m_store || !m_store(ask, done))
        done(std::nullopt);
}

void Calendar::answered(msg::Route const& from, Guid asker, msg::CalendarDone const& done)
{
    for (auto const& notice : done.notices)
    {
        std::vector<msg::Route> to;
        for (auto const guid : notice.to)
            if (guid == asker)
                to.push_back(from);
            else if (auto const* const player = m_presence.find(guid); player != nullptr)
                to.push_back(player->route);
        if (!to.empty())
            m_distributor.deliver(Level::group, Event{msg::CalendarEvent{.sessions = {}, .news = notice.news}}, to);
    }
}

void Calendar::failed(msg::Route const& from)
{
    msg::CalendarEvent out;
    out.news.kind = msg::CalendarNewsKind::error;
    out.news.error = msg::CalendarError::internal;
    out.news.answer = true;
    m_distributor.deliver(Level::group, Event{std::move(out)}, from);
}

} // namespace cm::social
