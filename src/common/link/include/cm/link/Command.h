// SPDX-License-Identifier: MIT
// Commands: kick, return a character, stop a process, apply an order... A command
// is a notification of class `command` that carries its command id in a member `std::uint64_t command_id`. Its
// receiver executes it once and answers CommandAck{command_id, result}; its sender replays it, with the same id,
// until that ack or until the receiver's confirmed death.
//
// Sender side (the login service kicking a session on a relay; the store returning a character):
//
//     auto commands = CommandSender::create(io.get_executor());   // replays every 3 s
//     // On each link to a receiver (its strand, in the connect or accept handler):
//     commands->bind(relay_id, connection);                       // on<CommandAck>; replays what is pending now
//     // Any thread:
//     commands->send(relay_id, msg::Kick{.session = 77, .reason = banned}, [](std::optional<msg::CommandAck> ack) {
//         // nullopt: the relay died (confirmed) before acking
//     });
//     commands->dead(relay_id);                                   // its node confirmed its death: pending dropped
//
// A command caused by a durable change is stored **in the same transaction** as that change (store::CommandBox: the
// row's id is the command id), handed to the sender after the commit, and removed from the box once acked; at
// start-up the box's rows are sent again (resend_stored below). A sender without durable state (the social service) keeps its
// commands in memory only.
//
// Receiver side (a relay, a map, a node):
//
//     ExecutedCommands executed;
//     connection->on<msg::Kick>([&](msg::Kick kick) {
//         auto const sender = connection->peer().id;
//         auto const begin = executed.begin(sender, kick.command_id);
//         if (begin.start == CommandStart::done)
//             return (void)connection->notify(begin.ack);          // already executed: acked again, the same way
//         if (begin.start == CommandStart::running)
//             return;                                             // being executed: its ack will come
//         auto ack = execute(kick);                               // CommandAck{kick.command_id, done, ...}
//         executed.finish(sender, ack);
//         (void)connection->notify(ack);
//     });
#pragma once

#include <cm/link/Codec.h>
#include <cm/link/Connection.h>
#include <cm/link/Message.h>
#include <cm/link/msg/Control.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>

#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cm::link
{

// A command message: class `command`, a notification, with its command id (CommandAck itself is not one).
template <class T>
concept CommandMessage = Notification<T> && (T::message_class == MessageClass::command) &&
                         (raw(T::opcode) != raw(Opcode::command_ack)) && requires(T& message) {
                             { message.command_id } -> std::same_as<std::uint64_t&>;
                         };

struct CommandStats
{
    std::uint64_t sent = 0;     // first sends
    std::uint64_t replayed = 0; // sends again (a reconnection, no ack in time)
    std::uint64_t acked = 0;
    std::uint64_t stale_acks = 0; // acks for nothing pending (a replay acked twice)
    std::uint64_t abandoned = 0;  // dropped at the receiver's confirmed death
    std::size_t pending = 0;
    std::size_t targets = 0;
};

struct CommandSenderOptions
{
    std::chrono::milliseconds replay_after{3'000}; // without an ack: sent again (contract: 2-5 s)
};

class CommandSender : public std::enable_shared_from_this<CommandSender>
{
public:
    using Target = std::uint64_t; // the receiver's identity: a process id, a node id, a service id
    // The receiver's ack; nullopt: it died (confirmed) before acking, or the sender stopped.
    using AckHandler = std::function<void(std::optional<msg::CommandAck>)>;
    using Options = CommandSenderOptions;

    [[nodiscard]] static std::shared_ptr<CommandSender> create(const boost::asio::any_io_executor& executor,
                                                               Options options = {});

    CommandSender(const CommandSender&) = delete;
    CommandSender& operator=(const CommandSender&) = delete;
    ~CommandSender();

    // A command id for a command kept in memory only: increasing, above the wall clock in µs (IdempotencyKeys), so
    // a restarted sender does not reuse its ids. A stored command uses its CommandBox row id instead.
    [[nodiscard]] std::uint64_t next_id() noexcept;

    // Sends `command` to `target` (its command_id set to `id`, or to next_id() when 0) now if a link to it is
    // attached, and again every `replay_after` until acked. The same id twice: the second is ignored. Returns the id.
    template <CommandMessage T>
    std::uint64_t send(Target target, T command, AckHandler on_ack = {}, std::uint64_t id = 0);

    // Registers on<CommandAck> on `connection` (on its strand), then attach().
    void bind(Target target, const std::shared_ptr<Connection>& connection);
    // Sends through `connection` from now on; everything pending for `target` goes again at once, in id order.
    void attach(Target target, const std::shared_ptr<Connection>& connection);
    void detach(Target target);
    void acknowledged(Target target, const msg::CommandAck& ack);
    // The receiver's death is confirmed (its node reported it): its pending commands are dropped, their handlers get
    // nullopt.
    void dead(Target target);
    // No more replays; pending handlers get nullopt.
    void stop();

    [[nodiscard]] std::size_t pending() const;
    [[nodiscard]] std::size_t pending(Target target) const;
    // Calls `handler` once nothing is pending (at once if nothing is), without the lock.
    void when_empty(std::function<void()> handler);
    [[nodiscard]] CommandStats stats() const;

private:
    using Clock = std::chrono::steady_clock;
    using SendFn = std::function<cm::expected<void, Error>(Connection&)>;

    struct Pending
    {
        SendFn send;
        AckHandler on_ack;
        std::optional<Clock::time_point> last_sent;
        bool ever_sent = false;
    };

    struct TargetState
    {
        std::weak_ptr<Connection> connection;
        std::map<std::uint64_t, Pending> pending; // by id: the order they were made in
    };

    CommandSender(const boost::asio::any_io_executor& executor, Options options);

    std::uint64_t add(Target target, std::uint64_t id, SendFn send, AckHandler on_ack);
    void send_now(TargetState& state, Pending& pending, Clock::time_point now);
    void arm();
    void tick();
    void check_empty(std::vector<std::function<void()>>& later);

    boost::asio::strand<boost::asio::any_io_executor> m_strand;
    boost::asio::steady_timer m_timer;
    Options const m_options;
    mutable std::mutex m_mutex;
    std::unordered_map<Target, TargetState> m_targets;
    std::size_t m_pending = 0;
    bool m_armed = false;
    bool m_stopped = false;
    std::atomic<std::uint64_t> m_last_id{0};
    std::vector<std::function<void()>> m_when_empty;
    CommandStats m_stats;
};

enum class CommandStart : std::uint8_t
{
    run,     // new: execute it, then finish()
    running, // being executed: its ack will come, do nothing
    done,    // executed: send `ack` again
};

// What a receiver remembers of the commands it executed: (sender, command id) → the ack it sent, kept `keep`
// (10 min). A replay is acked again without being executed twice. In memory: after a restart of the receiver, a
// replay executes again (every command is idempotent). Thread safe.
class ExecutedCommands
{
public:
    using Clock = std::chrono::steady_clock;

    struct Options
    {
        std::chrono::milliseconds keep{600'000};
        std::function<Clock::time_point()> now = &Clock::now;
    };

    struct Begin
    {
        CommandStart start = CommandStart::run;
        msg::CommandAck ack; // with `done`
    };

    ExecutedCommands() : ExecutedCommands(Options{}) {}
    explicit ExecutedCommands(Options options) : m_options(std::move(options)) {}

    [[nodiscard]] Begin begin(std::uint64_t sender, std::uint64_t command_id);
    // Records the ack sent for the command (kept `keep`).
    void finish(std::uint64_t sender, const msg::CommandAck& ack);
    // A run that could not finish: forgotten, a replay executes it again.
    void abandon(std::uint64_t sender, std::uint64_t command_id);
    [[nodiscard]] std::size_t size() const;

private:
    struct Slot
    {
        bool done = false;
        msg::CommandAck ack;
    };

    void expire();

    Options m_options;
    mutable std::mutex m_mutex;
    std::map<std::pair<std::uint64_t, std::uint64_t>, Slot> m_slots;
    std::deque<std::pair<Clock::time_point, std::pair<std::uint64_t, std::uint64_t>>> m_expiry;
};

// ---- Templates ----

template <CommandMessage T>
std::uint64_t CommandSender::send(Target target, T command, AckHandler on_ack, std::uint64_t id)
{
    if (id == 0)
        id = next_id();
    command.command_id = id;
    SendFn send = [command = std::move(command)](Connection& connection) { return connection.notify(command); };
    return add(target, id, std::move(send), std::move(on_ack));
}

namespace detail
{

template <CommandMessage T>
bool resend_one(CommandSender& sender, CommandSender::Target target, std::uint64_t id,
                std::span<const std::uint8_t> payload, CommandSender::AckHandler& on_ack)
{
    auto command = decode<T>(payload);
    if (!command)
        return false;
    sender.send(target, std::move(*command), std::move(on_ack), id);
    return true;
}

} // namespace detail

// A command read back from a store::CommandBox at start-up (its opcode and payload, as stored), decoded as the one of
// `T...` with that opcode and given to `sender` under its stored id. False: no such type, or the payload does not
// decode (the row is the application's to report and remove).
template <CommandMessage... T>
bool resend_stored(CommandSender& sender, CommandSender::Target target, std::uint64_t id, std::uint16_t opcode,
                   std::span<const std::uint8_t> payload, CommandSender::AckHandler on_ack = {})
{
    bool done = false;
    (void)((raw(T::opcode) == opcode ? (done = detail::resend_one<T>(sender, target, id, payload, on_ack), true)
                                     : false) ||
           ...);
    return done;
}

} // namespace cm::link
