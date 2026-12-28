// SPDX-License-Identifier: MIT
#include "web/server/Watch.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Socket.h>

#include <boost/asio/buffer.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace cm::web
{

namespace asio = boost::asio;
using boost::system::error_code;
using Local = asio::local::stream_protocol;

// One service, on one connection kept from a round to the next.
class Watch::Eye : public std::enable_shared_from_this<Watch::Eye>
{
public:
    Eye(asio::io_context& io, std::filesystem::path socket, Seen& seen, std::function<void()> on_answer)
        : m_path(std::move(socket)), m_socket(io), m_seen(&seen), m_on_answer(std::move(on_answer))
    {
    }

    [[nodiscard]] bool owes_an_answer() const noexcept { return m_owes; }

    void ask()
    {
        if (!m_socket.is_open())
            if (auto const why = open())
                return lost(*why);
        m_owes = true;
        admin::Request const request{.id = ++m_id, .name = std::string{watched_command}, .args = {{"brief", true}}};
        m_out = admin::encode_request(request);
        asio::async_write(m_socket, asio::buffer(m_out), [self = shared_from_this()](error_code const& error, std::size_t) {
            if (error)
                return self->lost(error.message());
            asio::async_read_until(self->m_socket, asio::dynamic_buffer(self->m_in, max_answer), '\n',
                [self](error_code const& failed, std::size_t size) {
                    if (failed)
                        return self->lost(failed.message());
                    self->read(size);
                });
        });
    }

    void stop()
    {
        m_seen = nullptr;
        error_code ignored;
        (void)m_socket.close(ignored);
    }

private:
    static constexpr std::size_t max_answer = std::size_t{1} << 20U;

    // A local connection is made or refused at once; one that nobody takes any more (a stuck service) must not hold us either.
    std::optional<std::string> open()
    {
        error_code error;
        admin::SocketName const name{m_path};
        if (!name.ok())
            return "its folder cannot be entered";
        (void)m_socket.open(Local{}, error);
        if (!error)
            (void)m_socket.non_blocking(true, error);
        if (!error)
            (void)m_socket.connect(Local::endpoint{name.name()}, error);
        if (error)
            return error.message();
        return std::nullopt;
    }

    void lost(std::string const& why)
    {
        m_owes = false;
        m_in.clear();
        error_code ignored;
        (void)m_socket.close(ignored);
        if (m_seen == nullptr)
            return;
        m_seen->answer = Seen::Answer::away;
        m_seen->why = why;
        m_on_answer();
    }

    void read(std::size_t size)
    {
        auto const reply = admin::parse_reply(std::string_view{m_in}.substr(0, size - 1));
        m_in.erase(0, size);
        if (!reply)
            return lost("its answer cannot be read");
        m_owes = false;
        if (m_seen == nullptr)
            return;
        m_seen->answer = Seen::Answer::fresh;
        m_seen->at = std::chrono::steady_clock::now();
        m_seen->why.clear();
        if (reply->result && reply->result->is_object())
            m_seen->data = reply->result->get_object();
        else
        {
            // It is there, and says it cannot: the supervisor that starts.
            m_seen->answer = Seen::Answer::silent;
            m_seen->why = reply->result ? "its answer cannot be read" : reply->result.error().message;
        }
        m_on_answer();
    }

    std::filesystem::path m_path;
    std::string m_out;
    std::string m_in; // written by a read until the socket is closed: made before it
    Local::socket m_socket;
    Seen* m_seen; // null once stopped
    std::function<void()> m_on_answer;
    std::int64_t m_id = 0;
    bool m_owes = false;
};

Watch::Watch(asio::io_context& io, WatchOptions options, std::function<void(AllSeen const&)> on_round)
    : m_io(io), m_options(std::move(options)), m_on_round(std::move(on_round)), m_timer(io)
{
    for (std::size_t i = 0; i < m_eyes.size(); ++i)
    {
        m_seen.at(i).service = admin::all_services.at(i);
        m_eyes.at(i) = std::make_shared<Eye>(
            m_io, admin::socket_path(m_options.data_dir, admin::all_services.at(i)), m_seen.at(i), [this] { answered(); });
    }
}

Watch::~Watch() // NOLINT(bugprone-exception-escape): a socket that cannot be closed is the end
{
    stop();
}

void Watch::look(bool wanted)
{
    if (m_wanted == wanted || m_stopped)
        return;
    m_wanted = wanted;
    if (wanted && !m_in_round)
        begin_round();
}

void Watch::hurry()
{
    if (m_wanted && !m_in_round && !m_stopped)
        begin_round(); // its timer takes the place of the one that waited
}

void Watch::stop()
{
    if (m_stopped)
        return;
    m_stopped = true;
    m_timer.cancel();
    for (auto const& eye : m_eyes)
        eye->stop();
}

void Watch::begin_round()
{
    m_in_round = true;
    m_round_began = std::chrono::steady_clock::now();
    m_timer.expires_at(m_round_began + m_options.patience);
    m_timer.async_wait([this](error_code const& error) {
        if (!error && m_in_round)
            end_round();
    });
    std::array<bool, admin::all_services.size()> asked{};
    for (std::size_t i = 0; i < m_eyes.size(); ++i)
        if (asked.at(i) = !m_eyes.at(i)->owes_an_answer(); asked.at(i))
            m_seen.at(i).answer = Seen::Answer::none_yet; // of all of them first: one may answer at once that it is away
    for (std::size_t i = 0; i < m_eyes.size(); ++i)
        if (asked.at(i))
            m_eyes.at(i)->ask();
}

// During the round or long after it. Those that owe an answer from an earlier round are not waited for.
void Watch::answered()
{
    if (m_in_round && !m_stopped &&
        std::ranges::none_of(m_seen, [](auto const& one) { return one.answer == Seen::Answer::none_yet; }))
        end_round();
}

void Watch::end_round()
{
    m_in_round = false;
    for (std::size_t i = 0; i < m_eyes.size(); ++i)
        if (m_eyes.at(i)->owes_an_answer())
        {
            m_seen.at(i).answer = Seen::Answer::silent;
            m_seen.at(i).why = "it does not answer";
        }
    m_on_round(m_seen);
    if (!m_wanted || m_stopped)
        return;
    m_timer.expires_at(std::max(m_round_began + m_options.period, std::chrono::steady_clock::now()));
    m_timer.async_wait([this](error_code const& error) {
        if (!error && m_wanted && !m_stopped && !m_in_round)
            begin_round();
    });
}

} // namespace cm::web
