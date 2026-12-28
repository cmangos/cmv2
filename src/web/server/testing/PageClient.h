// SPDX-License-Identifier: MIT
// A browser for the tests: it speaks HTTP and WebSocket byte by byte, so that it can also say what a browser never would.
#pragma once

#include <boost/asio/buffer.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/object.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>
#include <boost/json/value.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cm::web::test
{

using Headers = std::map<std::string, std::string>; // "Host" -> "x"; an empty value: this one is not sent

// A connection, with a time limit on everything.
class Wire
{
public:
    explicit Wire(std::uint16_t port, std::string const& address = "127.0.0.1")
    {
        boost::system::error_code error;
        (void)m_socket.connect({boost::asio::ip::make_address(address), port}, error);
        m_open = !error;
    }
    [[nodiscard]] bool is_open() const noexcept { return m_open; }
    void send(std::string const& bytes)
    {
        boost::system::error_code error;
        (void)boost::asio::write(m_socket, boost::asio::buffer(bytes), error);
    }
    // More bytes in `in`; false at the end, or when nothing comes.
    bool more(std::chrono::milliseconds patience = std::chrono::seconds{10})
    {
        if (!m_open)
            return false;
        std::optional<std::size_t> got;
        m_socket.async_read_some(boost::asio::buffer(m_chunk), [&](boost::system::error_code const& error, std::size_t size) {
            m_ended = m_ended || (error && error != boost::asio::error::operation_aborted);
            got = error ? 0 : size;
        });
        m_io.restart();
        m_io.run_for(patience);
        if (!got)
        {
            boost::system::error_code ignored;
            (void)m_socket.cancel(ignored);
            m_io.restart();
            m_io.run();
        }
        in.append(m_chunk.data(), got.value_or(0));
        return got.value_or(0) != 0;
    }
    [[nodiscard]] bool ended() const noexcept { return m_ended; }

    std::string in;

private:
    std::array<char, 16384> m_chunk{}; // before the socket, which may write there until it is closed
    boost::asio::io_context m_io;
    boost::asio::ip::tcp::socket m_socket{m_io};
    bool m_open = false;
    bool m_ended = false;
};

struct Reply
{
    int status = 0; // 0: none
    std::map<std::string, std::string> headers; // names in lower case
    std::string body;

    [[nodiscard]] boost::json::value json() const
    {
        boost::system::error_code error;
        auto value = boost::json::parse(body, error);
        return error ? boost::json::value{} : value;
    }
    [[nodiscard]] std::string error() const
    {
        auto const value = json();
        auto const* object = value.if_object();
        auto const* text = object != nullptr ? object->if_contains("error") : nullptr;
        return text != nullptr && text->is_string() ? std::string{text->as_string()} : std::string{};
    }
    [[nodiscard]] std::string header(std::string const& name) const
    {
        auto const found = headers.find(name);
        return found == headers.end() ? std::string{} : found->second;
    }
};

inline Reply read_reply(Wire& wire)
{
    Reply out;
    std::size_t end = 0;
    while ((end = wire.in.find("\r\n\r\n")) == std::string::npos)
        if (!wire.more())
            return out;
    std::string_view head{wire.in.data(), end};
    bool first = true;
    while (!head.empty())
    {
        auto const stop = std::min(head.find("\r\n"), head.size());
        auto const line = head.substr(0, stop);
        head.remove_prefix(std::min(stop + 2, head.size()));
        if (std::exchange(first, false))
        {
            if (line.size() > 12)
                (void)std::from_chars(line.data() + 9, line.data() + 12, out.status);
            continue;
        }
        auto const colon = line.find(':');
        std::string name{line.substr(0, colon)};
        for (auto& c : name)
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        out.headers[name] = std::string{line.substr(std::min(colon + 2, line.size()))};
    }
    wire.in.erase(0, end + 4);
    std::size_t length = 0;
    auto const said = out.header("content-length");
    (void)std::from_chars(said.data(), said.data() + said.size(), length);
    if (out.status == 101)
        return out;
    while (wire.in.size() < length && wire.more())
        ;
    out.body = wire.in.substr(0, length);
    wire.in.erase(0, std::min(length, wire.in.size()));
    return out;
}

class Browser
{
public:
    explicit Browser(std::uint16_t at, std::string of = "127.0.0.1") : port(at), address(std::move(of)) {}

    std::uint16_t port;
    std::string address;
    std::string cookie; // "cm_session=..."

    [[nodiscard]] std::string host() const { return std::format("{}:{}", address, port); }

    // As our page would send it; `changed`: other headers, or these with another value.
    [[nodiscard]] std::string text_of(std::string const& method, std::string const& path, std::string const& body, Headers const& changed) const
    {
        Headers headers{{"Host", host()}, {"Cookie", cookie}, {"Connection", "close"}};
        if (method == "POST")
        {
            headers["Origin"] = "http://" + host();
            headers["Content-Type"] = "application/json";
            headers["X-CM-Request"] = "1";
            headers["Content-Length"] = std::to_string(body.size());
        }
        for (auto const& [name, value] : changed)
            headers[name] = value;
        auto out = std::format("{} {} HTTP/1.1\r\n", method, path);
        for (auto const& [name, value] : headers)
            if (!value.empty())
                out += std::format("{}: {}\r\n", name, value);
        return out + "\r\n" + body;
    }
    Reply send(std::string const& method, std::string const& path, std::string const& body = {}, Headers const& changed = {})
    {
        Wire wire{port, address};
        wire.send(text_of(method, path, body, changed));
        auto out = read_reply(wire);
        if (auto const set = out.header("set-cookie"); !set.empty())
            cookie = set.substr(0, set.find(';'));
        return out;
    }
    Reply get(std::string const& path, Headers const& changed = {}) { return send("GET", path, {}, changed); }
    Reply login(std::string const& name, std::string const& password, Headers const& changed = {})
    {
        return send("POST", "/api/login", boost::json::serialize(boost::json::object{{"name", name}, {"password", password}}), changed);
    }
};

// The WebSocket of a page.
class LivePage
{
public:
    explicit LivePage(Browser const& browser, Headers const& changed = {}, std::string const& path = "/ws") : m_wire(browser.port, browser.address)
    {
        Headers headers{{"Connection", "Upgrade"}, {"Upgrade", "websocket"}, {"Sec-WebSocket-Version", "13"},
            {"Sec-WebSocket-Key", "dGhlIHNhbXBsZSBub25jZQ=="}, {"Origin", "http://" + browser.host()}};
        for (auto const& [name, value] : changed)
            headers[name] = value;
        m_wire.send(browser.text_of("GET", path, {}, headers));
        opening = read_reply(m_wire);
    }

    Reply opening; // status 101: it is open

    // The next text. Nothing: closed, or too late.
    std::optional<std::string> text(std::chrono::milliseconds patience = std::chrono::seconds{15})
    {
        auto const until = std::chrono::steady_clock::now() + patience;
        while (opening.status == 101 && !close_code)
        {
            if (auto frame = take())
            {
                if (frame->first == 1)
                    return std::move(frame->second);
                if (frame->first == 8)
                    close_code = frame->second.size() < 2 ? 1005
                                                          : static_cast<unsigned char>(frame->second[0]) * 256 + static_cast<unsigned char>(frame->second[1]);
                continue; // a ping is left without an answer
            }
            auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            if (left.count() <= 0 || (!m_wire.more(left) && m_wire.ended()))
                break;
        }
        return std::nullopt;
    }
    // The next map that `is_right`.
    template <class F>
    std::optional<boost::json::object> map_where(F is_right, std::chrono::milliseconds patience = std::chrono::seconds{40})
    {
        auto const until = std::chrono::steady_clock::now() + patience;
        while (std::chrono::steady_clock::now() < until)
        {
            auto const message = text();
            if (!message)
                return std::nullopt;
            auto const all = boost::json::parse(*message);
            auto const& map = all.at("map").as_object();
            if (is_right(map))
                return map;
        }
        return std::nullopt;
    }
    // Until it is closed; its code, 1006 when it ended without one, 0 when it did not.
    int wait_for_the_end(std::chrono::milliseconds patience = std::chrono::seconds{15})
    {
        auto const until = std::chrono::steady_clock::now() + patience;
        while (!close_code && !m_wire.ended() && std::chrono::steady_clock::now() < until)
            (void)text(std::chrono::milliseconds{200});
        return close_code ? *close_code : m_wire.ended() ? 1006 : 0;
    }
    void send_text(std::string const& message)
    {
        std::string frame{static_cast<char>(0x81), static_cast<char>(0x80 | message.size())}; // short ones only
        frame.append(4, '\0'); // a mask that changes nothing
        m_wire.send(frame + message);
    }

    std::optional<int> close_code;

private:
    std::optional<std::pair<int, std::string>> take()
    {
        auto& in = m_wire.in;
        auto const byte = [&](std::size_t at) { return static_cast<std::size_t>(static_cast<unsigned char>(in[at])); };
        if (in.size() < 2)
            return std::nullopt;
        auto size = byte(1) & 0x7FU;
        std::size_t head = 2;
        if (size >= 126)
        {
            std::size_t const digits = size == 126 ? 2 : 8;
            if (in.size() < 2 + digits)
                return std::nullopt;
            size = 0;
            for (std::size_t i = 0; i < digits; ++i)
                size = size * 256 + byte(2 + i);
            head += digits;
        }
        if (in.size() < head + size)
            return std::nullopt;
        bool const is_last = (byte(0) & 0x80U) != 0;
        std::pair<int, std::string> out{static_cast<int>(byte(0) & 0x0FU), in.substr(head, size)};
        in.erase(0, head + size);
        if (out.first >= 8) // a control frame may come between two parts of a message
            return out;
        if (out.first != 0)
            m_begun = {out.first, {}};
        m_begun.second += out.second;
        if (!is_last)
            return take();
        return std::exchange(m_begun, {});
    }

    Wire m_wire;
    std::pair<int, std::string> m_begun; // a long message comes in several frames
};

} // namespace cm::web::test
