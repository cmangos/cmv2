// SPDX-License-Identifier: MIT
// The last lines of the log of every service, kept in memory for the page: those of the supervisor's `log.follow`, from the start of
// this service on, so that who opens the page after a problem reads what came before.
//
//     tail.start();
//     tail.read({.run = 0, .after = 0});       // the first lines, and where to go on from
//     tail.read({.run = run, .after = next});  // what came since
//
// Bounded: so many lines, the finer ones (basic, detail, debug) apart so that they never push out the others. These are asked for
// only while somebody reads them. What the services write in their files does not change.
//
// On the io_context's thread, which never waits.
#pragma once

#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/object.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>

namespace cm::web
{

struct LogTailOptions
{
    std::filesystem::path data_dir;
    std::chrono::milliseconds retry{2000};          // the supervisor is away: tried again
    std::chrono::milliseconds detail_for{15'000};   // the finer lines are followed this long after the last who asked for them
    std::size_t kept = 2000;                        // lines, and as many finer ones
};

class LogTail
{
public:
    static constexpr std::size_t max_text = 4096;                      // of a line, in bytes: the rest is cut
    static constexpr std::size_t lines_at_once = 1000;                 // in an answer
    static constexpr std::size_t bytes_at_once = std::size_t{512} << 10U;

    LogTail(boost::asio::io_context& io, LogTailOptions options);
    LogTail(LogTail const&) = delete;
    LogTail& operator=(LogTail const&) = delete;
    ~LogTail();

    void start();
    void stop();

    struct Asked
    {
        std::int64_t run = 0;   // of the last answer: the numbers of another run mean nothing
        std::int64_t after = 0; // `next` of the last answer
        bool detail = false;    // the finer lines too
    };
    // {"run":1766070000123,"next":57,"more":false,"lost":false,"following":true,"lines":[{"n":57,"at":1766070000123,"from":"login",
    // "level":"info","text":"..."}]}, the oldest first. `more`: ask again at once; `lost`: some went before they were read. A line
    // with "missing":12 stands for as many that the service itself could not send.
    [[nodiscard]] boost::json::object read(Asked const& asked);

private:
    class Follow;
    struct Line
    {
        std::int64_t number = 0;
        std::int64_t at = 0; // Unix time, in milliseconds
        std::string from;
        cm::log::Level level = cm::log::Level::info;
        std::string text;
        std::uint64_t missing = 0;
    };
    struct Kept
    {
        std::deque<Line> lines;
        std::int64_t gone = 0; // the number of the last one that made room
    };

    void open();
    void closed();
    void take(boost::json::object const& event);
    void keep(Line line);
    void watch_detail();

    boost::asio::io_context& m_io;
    LogTailOptions m_options;
    std::int64_t m_run;
    std::int64_t m_last = 0;
    Kept m_main;
    Kept m_fine;
    std::shared_ptr<Follow> m_follow;
    boost::asio::steady_timer m_retry;
    boost::asio::steady_timer m_detail_over;
    bool m_detail = false;
    bool m_stopped = true;
};

} // namespace cm::web
