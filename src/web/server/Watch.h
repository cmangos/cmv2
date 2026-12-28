// SPDX-License-Identifier: MIT
// What each service of the server says of itself, asked over and over on their local sockets, for all the pages at once.
//
// A round: every service that owes no answer is asked its brief `status`, all at the same time; the round ends when all have
// answered, or after a second. One that says nothing is asked nothing more until it answers: however long it is stuck, it has one
// connection and one request of ours. Nothing here ever waits on the thread, nor changes anything: `status` is the only command.
//
// On one thread, that of the io_context.
#pragma once

#include <cm/admin/Services.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/object.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace cm::web
{

// The one command sent to the services, with its one argument.
inline constexpr std::string_view watched_command = "status";

struct Seen
{
    enum class Answer : std::uint8_t
    {
        none_yet,
        fresh,  // it answered in this round
        silent, // it runs, and does not answer
        away,   // nobody on its socket
    };
    admin::Service service = admin::Service::supervisor;
    Answer answer = Answer::none_yet;
    std::string why;         // away: in the words of the system
    boost::json::object data; // its last answer, however old
    std::chrono::steady_clock::time_point at; // of this answer
};
using AllSeen = std::array<Seen, admin::all_services.size()>; // as admin::all_services

struct WatchOptions
{
    std::filesystem::path data_dir;
    std::chrono::milliseconds period{2000};
    std::chrono::milliseconds patience{1000}; // for an answer, before the others are shown without it
};

class Watch
{
public:
    // `on_round`: after each round, on the io_context's thread.
    Watch(boost::asio::io_context& io, WatchOptions options, std::function<void(AllSeen const&)> on_round);
    Watch(Watch const&) = delete;
    Watch& operator=(Watch const&) = delete;
    ~Watch();

    // Asks while somebody looks; starting again begins a round at once.
    void look(bool wanted);
    // Something has just changed: the next round now, not in its time.
    void hurry();
    void stop();

private:
    class Eye;
    void begin_round();
    void end_round();
    void answered();

    boost::asio::io_context& m_io;
    WatchOptions m_options;
    std::function<void(AllSeen const&)> m_on_round;
    AllSeen m_seen;
    std::array<std::shared_ptr<Eye>, admin::all_services.size()> m_eyes;
    boost::asio::steady_timer m_timer;
    std::chrono::steady_clock::time_point m_round_began;
    bool m_wanted = false;
    bool m_in_round = false;
    bool m_stopped = false;
};

} // namespace cm::web
