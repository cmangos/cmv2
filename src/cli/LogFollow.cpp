// SPDX-License-Identifier: MIT
// `cm log follow <target> [--level <level>]`: the lines of the processes as they are logged, a subscription log.follow to the
// supervisor. It ends at Ctrl-C or when it is asked to end (code 0), when the supervisor leaves (code 1), or when nobody reads what
// it prints. The standard input is never read: it runs as well under an init system.
#include "cli/Cli.h"
#include "cli/Terminal.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Socket.h>
#include <cm/link/Text.h>
#include <cm/paths/Paths.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <csignal>
#include <format>
#include <functional>

namespace cm::cli
{

namespace asio = boost::asio;
namespace json = boost::json;
using boost::system::error_code;

namespace
{

constexpr std::string_view usage_text =
    "usage: cm log follow supervisor|login|store|social|web|relay|map|all [--level error|warning|info|basic|detail|debug]";

constexpr std::array<std::string_view, 6> levels{"error", "warning", "info", "basic", "detail", "debug"};

// Every text from elsewhere is made printable.
std::string text_of(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    if (value == nullptr)
        return {};
    return link::printable_text(value->is_string() ? std::string{std::string_view{value->get_string()}} : json::serialize(*value));
}

std::int64_t integer_of(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    return value != nullptr && value->is_int64() ? value->get_int64() : 0;
}

int wrong(std::string_view why)
{
    say(stderr, "cm: log follow: {}\n{}", why, usage_text);
    return exit_usage;
}

} // namespace

std::string LogFollowPrinter::render(json::object const& event)
{
    auto const process = text_of(event, "process");
    auto const kind = text_of(event, "kind");
    if (kind == "lines")
    {
        std::string out;
        if (auto const lost = integer_of(event, "lost"); lost > 0)
            out += note(process, std::format("{} line{} lost", lost, lost == 1 ? "" : "s"));
        auto const* lines = event.if_contains("lines");
        if (lines == nullptr || !lines->is_array())
            return out;
        for (auto const& one : lines->get_array())
            if (auto const* line = one.if_object())
            {
                auto const ms = integer_of(*line, "time_ms");
                out += std::format("{:<{}}  {}.{:03} {:<7} {}\n", process, width(process), local_time(ms / 1000), ms % 1000,
                    text_of(*line, "level"), text_of(*line, "text"));
            }
        return out;
    }
    if (kind == "followed")
        return note(process, m_followed.insert(process).second ? "followed" : "followed again");
    if (kind == "unlinked")
        return note(process, "its link is gone: followed again when it comes back");
    if (kind == "ended")
        return note(process, "ended");
    if (kind == "failed")
        return note(process, "cannot be followed: " + text_of(event, "detail"));
    return {};
}

std::string LogFollowPrinter::note(std::string_view process, std::string_view text)
{
    return std::format("{:<{}}  -- {}\n", process, width(process), text);
}

std::size_t LogFollowPrinter::width(std::string_view process)
{
    m_width = std::max(m_width, process.size());
    return m_width;
}

int run_log_follow(std::span<const std::string> words, Options const& options)
{
    if (words.empty() || words.front().starts_with("--"))
        return wrong("which process? a target is missing");
    auto args = parse_log_target(words.front());
    if (!args)
        return wrong(args.error());
    std::string level = "info";
    for (std::size_t i = 1; i < words.size(); ++i)
    {
        std::string_view const word = words[i];
        if (word != "--level" && !word.starts_with("--level="))
            return wrong(std::format("unexpected argument '{}'", word));
        if (word == "--level" && i + 1 == words.size())
            return wrong("--level takes a level");
        level = word == "--level" ? words[++i] : std::string{word.substr(8)};
        if (std::ranges::find(levels, level) == levels.end())
            return wrong(std::format("unknown level '{}'", level));
    }
    (*args)["level"] = level;

    // Before the socket: Windows writes in it until the socket is closed, even once nobody waits for the read.
    std::string input;
    asio::io_context io;
    // Before the connection: a Ctrl-C is never missed.
    asio::signal_set signals{io, SIGINT, SIGTERM};
#ifdef _WIN32
    signals.add(SIGBREAK);
#endif
    asio::local::stream_protocol::socket socket{io};
    auto const path = admin::socket_path(options.data_dir, admin::Service::supervisor);
    error_code error = asio::error::invalid_argument;
    {
        admin::SocketName const name{path};
        if (name.ok())
            (void)socket.connect(asio::local::stream_protocol::endpoint{name.name()}, error);
    }
    admin::Request request{1, "log.follow", std::move(*args)};
    request.op = admin::Op::sub;
    if (!error)
        asio::write(socket, asio::buffer(admin::encode_request(request)), error);
    if (error)
    {
        say(stderr, "cm: the supervisor is not running: no answer on {}", cm::paths::to_utf8(path));
        return exit_unreachable;
    }

    LogFollowPrinter printer;
    int code = exit_ok;
    signals.async_wait([&](error_code const& signal_error, int) {
        if (!signal_error)
            io.stop();
    });
    auto const end = [&](std::string_view why) {
        say(stderr, "cm: {}", why);
        code = exit_refused;
        io.stop();
    };
    std::function<void()> const read_next = [&] {
        asio::async_read_until(socket, asio::dynamic_buffer(input, admin::max_reply_size + 1), '\n',
            [&](error_code const& read_error, std::size_t size) {
                if (read_error)
                    return end(read_error == asio::error::eof ? "the supervisor stopped" : "the supervisor left: " + read_error.message());
                auto const message = admin::parse_message(std::string_view{input}.substr(0, size - 1));
                input.erase(0, size);
                if (!message)
                    return end("unreadable message from the supervisor: " + message.error());
                if (auto const* reply = std::get_if<admin::Reply>(&*message); reply != nullptr && !reply->result)
                    return end(std::format("{} ({})", reply->result.error().message, reply->result.error().code));
                if (auto const* event = std::get_if<admin::Event>(&*message))
                    if (auto const* data = event->data.if_object(); data != nullptr && !put(stdout, printer.render(*data)))
                        return io.stop(); // nobody reads any more
                read_next();
            });
    };
    read_next();
    io.run();
    return code;
}

} // namespace cm::cli
