// SPDX-License-Identifier: MIT
#include "web/server/LogTail.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Services.h>
#include <cm/admin/Socket.h>
#include <cm/link/Text.h>

#include <boost/asio/buffer.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/array.hpp>

#include <algorithm>
#include <utility>
#include <variant>

namespace cm::web
{

namespace asio = boost::asio;
namespace json = boost::json;
using boost::system::error_code;
using cm::log::Level;
using Local = asio::local::stream_protocol;

namespace
{

// At most `size` bytes, whole characters.
std::string_view cut(std::string_view text, std::size_t size) noexcept
{
    if (text.size() <= size)
        return text;
    while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0U) == 0x80U)
        --size;
    return text.substr(0, size);
}

std::int64_t integer(json::object const& from, std::string_view name) noexcept
{
    auto const* const value = from.if_contains(name);
    if (value == nullptr)
        return 0;
    error_code error;
    auto const out = value->to_number<std::int64_t>(error);
    return error ? 0 : out;
}

std::string_view text_of(json::object const& from, std::string_view name) noexcept
{
    auto const* const value = from.if_contains(name);
    return value != nullptr && value->is_string() ? std::string_view{value->get_string()} : std::string_view{};
}

} // namespace

// A connection to the supervisor and the subscription it holds.
class LogTail::Follow : public std::enable_shared_from_this<LogTail::Follow>
{
public:
    Follow(asio::io_context& io, LogTail& tail) : m_socket(io), m_tail(&tail) {}

    bool start(std::filesystem::path const& path, bool detail)
    {
        error_code error;
        admin::SocketName const name{path};
        if (!name.ok())
            return false;
        // Made or refused at once, never waited for.
        (void)m_socket.open(Local{}, error);
        if (!error)
            (void)m_socket.non_blocking(true, error);
        if (!error)
            (void)m_socket.connect(Local::endpoint{name.name()}, error);
        if (error)
            return false;
        follow(detail);
        read();
        return true;
    }

    // At another level: the new subscription is there before the old one ends, and the lines are taken from the old one until the
    // supervisor has answered for the new one: until then it may be writing some that only the old one gets.
    void follow(bool detail)
    {
        auto const old = m_sub++;
        m_next += admin::encode_request({.id = m_sub, .name = "log.follow", .args = {{"level", detail ? "debug" : "info"}}, .op = admin::Op::sub});
        if (old != 0)
            m_next += admin::encode_request({.id = of_unsub, .name = {}, .args = {}, .op = admin::Op::unsub, .sub = old});
        write();
    }

    void stop()
    {
        m_tail = nullptr;
        error_code ignored;
        (void)m_socket.close(ignored);
    }

    [[nodiscard]] bool is_accepted() const noexcept { return m_taken != 0; }

private:
    static constexpr std::int64_t of_unsub = 0;
    static constexpr std::size_t max_message = std::size_t{4} << 20U;

    void write()
    {
        if (!m_out.empty() || m_next.empty())
            return;
        m_out = std::exchange(m_next, {});
        asio::async_write(m_socket, asio::buffer(m_out), [self = shared_from_this()](error_code const& error, std::size_t) {
            self->m_out.clear();
            if (error)
                return self->lost();
            self->write();
        });
    }

    void read()
    {
        asio::async_read_until(m_socket, asio::dynamic_buffer(m_in, max_message), '\n', [self = shared_from_this()](error_code const& error, std::size_t size) {
            if (error)
                return self->lost();
            auto const message = admin::parse_message(std::string_view{self->m_in}.substr(0, size - 1));
            self->m_in.erase(0, size);
            if (!message || !self->take(*message))
                return self->lost();
            if (self->m_tail != nullptr)
                self->read();
        });
    }

    // False: the supervisor does not want it (it starts, or it is of another version).
    bool take(std::variant<admin::Reply, admin::Event> const& message)
    {
        if (auto const* const reply = std::get_if<admin::Reply>(&message))
        {
            if (reply->id == of_unsub)
                return true;
            if (reply->result && reply->id.is_int64())
                m_taken = reply->id.get_int64(); // answered in the order they were asked for
            return reply->result.has_value();
        }
        auto const& event = std::get<admin::Event>(message);
        if (event.sub == m_taken && event.data.is_object() && m_tail != nullptr)
            m_tail->take(event.data.get_object());
        return true;
    }

    void lost()
    {
        error_code ignored;
        (void)m_socket.close(ignored);
        if (auto* const tail = std::exchange(m_tail, nullptr))
            tail->closed();
    }

    std::string m_in; // before the socket, which may write there until it is closed
    std::string m_out;
    std::string m_next;
    Local::socket m_socket;
    LogTail* m_tail; // null once stopped
    std::int64_t m_sub = 0;   // the last one asked for
    std::int64_t m_taken = 0; // the last one accepted: its lines are taken
};

LogTail::LogTail(asio::io_context& io, LogTailOptions options)
    : m_io(io), m_options(std::move(options)),
      m_run(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()), m_retry(io), m_detail_over(io)
{
}

LogTail::~LogTail() // NOLINT(bugprone-exception-escape): a socket that cannot be closed is the end
{
    stop();
}

void LogTail::start()
{
    m_stopped = false;
    open();
}

void LogTail::stop()
{
    if (std::exchange(m_stopped, true))
        return;
    m_retry.cancel();
    m_detail_over.cancel();
    if (auto const follow = std::exchange(m_follow, nullptr))
        follow->stop();
}

void LogTail::open()
{
    if (m_stopped)
        return;
    m_follow = std::make_shared<Follow>(m_io, *this);
    if (!m_follow->start(admin::socket_path(m_options.data_dir, admin::Service::supervisor), m_detail))
        closed();
}

void LogTail::closed()
{
    m_follow.reset();
    m_retry.expires_after(m_options.retry);
    m_retry.async_wait([this](error_code const& error) {
        if (!error)
            open();
    });
}

void LogTail::take(json::object const& event)
{
    if (text_of(event, "kind") != "lines")
        return;
    auto const from = std::string{cut(text_of(event, "process"), 64)};
    if (auto const missing = integer(event, "lost"); missing > 0)
        keep({.at = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(),
            .from = from, .level = Level::warning, .text = {}, .missing = static_cast<std::uint64_t>(missing)});
    auto const* const lines = event.if_contains("lines");
    if (lines == nullptr || !lines->is_array())
        return;
    for (auto const& one : lines->get_array())
        if (auto const* const line = one.if_object())
            keep({.at = integer(*line, "time_ms"), .from = from, .level = log::parse_level(text_of(*line, "level")).value_or(Level::info),
                // Names typed by strangers are in there: one line stays one line.
                .text = link::printable_text(cut(text_of(*line, "text"), max_text))});
}

void LogTail::keep(Line line)
{
    line.number = ++m_last;
    auto& [lines, gone] = line.level > Level::info ? m_fine : m_main;
    lines.push_back(std::move(line));
    if (lines.size() > m_options.kept)
    {
        gone = lines.front().number;
        lines.pop_front();
    }
}

void LogTail::watch_detail()
{
    m_detail_over.expires_after(m_options.detail_for);
    m_detail_over.async_wait([this](error_code const& error) {
        if (error || m_stopped)
            return;
        m_detail = false;
        if (m_follow)
            m_follow->follow(false);
    });
}

json::object LogTail::read(Asked const& asked)
{
    if (asked.detail && !m_stopped)
    {
        if (!std::exchange(m_detail, true) && m_follow)
            m_follow->follow(true);
        watch_detail();
    }
    auto const after = asked.run == m_run ? std::clamp(asked.after, std::int64_t{0}, m_last) : 0;
    auto const first = [after](Kept const& kept) { return std::ranges::upper_bound(kept.lines, after, {}, &Line::number); };
    auto main = first(m_main);
    auto fine = asked.detail ? first(m_fine) : m_fine.lines.end();
    json::array lines;
    std::size_t bytes = 0;
    auto next = after;
    while (main != m_main.lines.end() || fine != m_fine.lines.end())
    {
        if (lines.size() == lines_at_once || bytes >= bytes_at_once)
            break;
        bool const is_main = fine == m_fine.lines.end() || (main != m_main.lines.end() && main->number < fine->number);
        auto const& line = is_main ? *main++ : *fine++;
        next = line.number;
        bytes += line.text.size() + 100;
        json::object out{{"n", line.number}, {"at", line.at}, {"from", line.from}, {"level", log::to_string(line.level)}, {"text", line.text}};
        if (line.missing != 0)
            out["missing"] = line.missing;
        lines.push_back(std::move(out));
    }
    bool const more = main != m_main.lines.end() || fine != m_fine.lines.end();
    return {{"run", m_run}, {"next", more ? next : m_last}, {"more", more},
        {"lost", after != 0 && (after < m_main.gone || (asked.detail && after < m_fine.gone))}, {"following", m_follow && m_follow->is_accepted()},
        {"lines", std::move(lines)}};
}

} // namespace cm::web
