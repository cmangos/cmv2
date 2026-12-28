// SPDX-License-Identifier: MIT
// The centre's side of following the lines of processes: the consoles that follow (`cm log follow`, later the administration
// page), the processes they follow, and one subscription per process. The supervisor keeps one for itself and its services (their
// supervision links), the login service one for the nodes, relays and maps (their links to it).
//
//   - a console follows a selection (a predicate over the processes, so that a group follows those that join it later: a map
//     started in the realm) at a level;
//   - a process followed by several consoles has one subscription (LogFollow), at the most detailed level they ask; the lines are
//     filtered here for each console. When no console follows it any more, it is told to stop;
//   - a process whose link comes back (it restarted, or its link was cut) is followed again on its new link;
//   - a console that cannot take its events (Emit false) loses them: counted, and told with the next lines of that process.
//     Nothing waits for it;
//   - following never changes what the process writes elsewhere: the console is told the level of its log once, when it starts
//     following it (and again after a new link).
//
// Not thread safe: one thread calls everything (the supervisor's executor, the login service's link thread); `send` may answer
// at once or later, on that thread.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace cm::supervise
{

// What a console is told about one process.
struct LogEvent
{
    enum class Kind : std::uint8_t
    {
        lines,    // lines (and those lost before them)
        followed, // its lines come from now on: `state` is its level now
        unlinked, // its link is gone: followed again when it comes back
        ended,    // it is gone for good
        failed,   // it could not be followed (`detail`): no answer, refused
    };

    Kind kind = Kind::lines;
    std::string process; // its name: "the store", "node pc2", "map 1002"
    std::vector<link::msg::LogLine> lines;
    std::uint64_t lost = 0; // lines: lost since this console's previous lines of this process (at the process, or here)
    std::optional<link::msg::LogLevelState> state; // followed
    std::string detail;                            // failed
};

[[nodiscard]] std::string_view to_string(LogEvent::Kind kind) noexcept;

// An event as the API sends it (the data of {"op":"event","name":"log"}):
//   {"process":"the store","kind":"lines","lost":0,"lines":[{"time_ms":1766070000123,"level":"info","text":"..."}]}
//   {"process":"map 1002","kind":"followed","configured":"info","effective":"info","ordered":false,"remaining_s":0}
// Inline: only the programs that administer link Boost.JSON.
[[nodiscard]] inline boost::json::object log_event_json(const LogEvent& event)
{
    boost::json::object out{{"process", event.process}, {"kind", to_string(event.kind)}};
    switch (event.kind)
    {
    case LogEvent::Kind::lines:
    {
        out["lost"] = event.lost;
        boost::json::array lines;
        lines.reserve(event.lines.size());
        for (auto const& line : event.lines)
            lines.push_back(boost::json::object{
                {"time_ms", line.time_ms}, {"level", link::to_string(line.level)}, {"text", line.text}});
        out["lines"] = std::move(lines);
        break;
    }
    case LogEvent::Kind::followed:
        if (event.state)
        {
            out["configured"] = link::to_string(event.state->configured);
            out["effective"] = link::to_string(event.state->effective);
            out["ordered"] = event.state->ordered;
            out["remaining_s"] = static_cast<std::int64_t>(event.state->remaining_s);
        }
        break;
    case LogEvent::Kind::failed: out["detail"] = event.detail; break;
    case LogEvent::Kind::unlinked:
    case LogEvent::Kind::ended: break;
    }
    return out;
}

class LogFollowers
{
public:
    using ConsoleId = std::uint64_t;
    using ProcessKey = std::uint64_t; // the caller's: a service, a node, a game process
    // Whether a console follows this process (called when either comes).
    using Match = std::function<bool(ProcessKey)>;
    // An event to a console: false when it could not take it (counted, told later).
    using Emit = std::function<bool(const LogEvent&)>;
    using Answer = std::function<void(cm::expected<link::msg::LogLevelState, std::string>)>;
    // LogFollow to the process, on its link; `answer` gets its reply, or why there is none.
    using Send = std::function<void(const link::msg::LogFollow&, Answer)>;

    LogFollowers() = default;
    LogFollowers(const LogFollowers&) = delete;
    LogFollowers& operator=(const LogFollowers&) = delete;

    // A console follows the processes `match` selects, at `level` (error to debug).
    ConsoleId add_console(cm::log::Level level, Match match, Emit emit);
    // It leaves: the processes no one follows any more are told to stop.
    void remove_console(ConsoleId console);

    // A process's link opened (again): followed at once if a console selects it.
    void linked(ProcessKey process, std::string name, Send send);
    // Its link closed (it may come back): its consoles are told; its subscription ended with the link.
    void unlinked(ProcessKey process);
    // It is gone for good: its consoles are told.
    void ended(ProcessKey process);
    // Its lines (LogLines, on its link). Lines of a process no console follows (an answer was missed: it follows all
    // the same) have it told to stop, once per link; lines of one whose follow failed while consoles want it have the
    // follow asked again.
    void lines(ProcessKey process, const link::msg::LogLines& batch);

    [[nodiscard]] std::size_t consoles() const noexcept { return m_consoles.size(); }
    // The level a process is followed at now (asked: sent, answered or not); nothing: not followed.
    [[nodiscard]] std::optional<cm::log::Level> followed_at(ProcessKey process) const;
    // The consoles that follow a process (the tests, the console's first answer).
    [[nodiscard]] std::vector<std::string> followed_by(ConsoleId console) const;

private:
    struct Console
    {
        cm::log::Level level = cm::log::Level::info;
        Match match;
        Emit emit;
        std::map<ProcessKey, std::uint64_t> lost; // lines it could not take, by process: told with the next ones
    };
    struct Process
    {
        std::string name;
        Send send;
        bool linked = false;
        std::uint64_t link = 0;                  // one per link: an answer of an older one is ignored
        std::set<ConsoleId> consoles;            // that select it
        std::set<ConsoleId> told;                // told `followed` on this link
        std::optional<cm::log::Level> asked;     // the subscription asked on this link
        std::optional<link::msg::LogLevelState> state; // its last answer on this link
        bool waiting = false;                    // a LogFollow without its answer yet
        bool stop_sent = false;                  // told to stop for lines nobody follows (once per link)
    };

    // Asks the process the subscription its consoles want, if it changed; tells the new consoles.
    void update(ProcessKey key);
    void tell_followed(Process& process);
    void emit(ConsoleId id, const LogEvent& event);

    std::map<ConsoleId, Console> m_consoles;
    std::map<ProcessKey, Process> m_processes;
    ConsoleId m_next_console = 1;
    std::uint64_t m_next_link = 1;
    // Answers come later, maybe after this object is gone (the supervisor stopping): they hold this, not the object.
    std::shared_ptr<LogFollowers*> m_self = std::make_shared<LogFollowers*>(this);
};

} // namespace cm::supervise
