// SPDX-License-Identifier: MIT
// The message model of the link (one protocol version, Version.h): opcodes, classes, priorities, and what every message is.
//
// A message is a payload struct (Codec.h) with:
//   - `static constexpr Opcode opcode`: the high byte names its domain;
//   - `static constexpr MessageClass message_class`: what it is owed when links break.
//     The class fixes its priority; a volume type (character loads, snapshots, addon messages) may declare
//     `static constexpr Priority message_priority = Priority::p3` instead;
//   - for a request, `using Reply = ...`: a payload struct of its own, without opcode or class: it travels with the
//     request's opcode and priority, and the reply flag.
// Connection's notify, request, on and replies only take such types (the concepts below): a message without a class
// does not compile. Its name, for logs, comes from its type (message_name<T>(), to_string(Opcode)); a struct may
// override it with `static constexpr std::string_view message_name`.
//
// Messages are grouped in families, one header each (msg/<Family>.h for the protocol 3 families), each with a TypeList
// of its payload types. Registry.h is the one list of families: adding a family is its header plus one line there.
#pragma once

#include <cm/link/Codec.h>
#include <cm/link/Frame.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cm::link
{

// The opcodes of 0x00xx (control, every link). Another family
// gives its own messages their opcode in its header (e.g. `static constexpr Opcode opcode{0x1001}`).
enum class Opcode : std::uint16_t
{
    // 0x00xx: link control and acknowledgements (msg/Control.h).
    hello = 0x0001,         // request, reply Welcome: the first message of every link (with the token on a first contact)
    heartbeat = 0x0002,     // notification, both ways, every heartbeat interval
    goodbye = 0x0003,       // notification: clean stop (or drain); the other side reconnects calmly
    error = 0x0004,         // notification: a fatal error, the sender closes (error replies use the error flag instead)
    durable_ack = 0x0005,   // notification: numbered durable writes committed on disk
    write_refused = 0x0006, // notification: a numbered durable write refused
    command_ack = 0x0007,   // notification: a command acknowledged by its receiver

    // 0x01xx: supervision and processes (msg/Supervision.h gives its messages their opcodes)
};

[[nodiscard]] constexpr std::uint16_t raw(Opcode opcode) noexcept
{
    return static_cast<std::uint16_t>(opcode);
}

// What a message is owed when links break.
enum class MessageClass : std::uint8_t
{
    control,          // handshake, heartbeat, goodbye, errors: handled by the link
    command,          // carries a command id, acknowledged by CommandAck, replayed until then
    durable_numbered, // (character, epoch, seq): acknowledged by DurableAck after the commit, re-sent until then
    durable_keyed,    // an idempotency key: the reply comes after the commit; retried with the same key
    read,             // no side effect: retried freely
    resync,           // the first message of a client after Welcome: full state both ways
    state,            // the latest state wins: re-sent in full after a cut
    stream,           // chat, social events, addon messages: lost and counted, never replayed
};

// The priority of a class: P0 control and commands, P1 durable writes, P2 the rest.
[[nodiscard]] constexpr Priority default_priority(MessageClass message_class) noexcept
{
    switch (message_class)
    {
    case MessageClass::control:
    case MessageClass::command: return Priority::p0;
    case MessageClass::durable_numbered:
    case MessageClass::durable_keyed: return Priority::p1;
    case MessageClass::read:
    case MessageClass::resync:
    case MessageClass::state:
    case MessageClass::stream: return Priority::p2;
    }
    return Priority::p2;
}

template <class... T>
struct TypeList
{
};

template <class... A, class... B>
TypeList<A..., B...> concat_lists(TypeList<A...>, TypeList<B...>);

template <class T>
concept HasOpcode = requires {
    { T::opcode } -> std::convertible_to<Opcode>;
};

template <class T>
concept Classified = requires {
    { T::message_class } -> std::convertible_to<MessageClass>;
};

// A payload with an opcode and a class.
template <class T>
concept Message = Payload<T> && HasOpcode<T> && Classified<T>;

template <class T>
concept Request = Message<T> && requires { typename T::Reply; } && Payload<typename T::Reply>;

template <class T>
concept Notification = Message<T> && !requires { typename T::Reply; };

// The priority a message travels at: its own if it declares one, its class's otherwise.
template <Message T>
[[nodiscard]] constexpr Priority priority_of() noexcept
{
    if constexpr (requires {
                      { T::message_priority } -> std::convertible_to<Priority>;
                  })
        return T::message_priority;
    else
        return default_priority(T::message_class);
}

namespace detail
{

template <class T>
constexpr std::string_view signature() noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
    return __FUNCSIG__;
#else
    return __PRETTY_FUNCTION__;
#endif
}

// The unqualified name of T inside signature<T>(): "cm::link::msg::Hello" → "Hello".
template <class T>
constexpr std::string_view extract_type_name() noexcept
{
    std::string_view text = signature<T>();
#if defined(_MSC_VER) && !defined(__clang__)
    auto const begin = text.find("signature<") + 10;
    auto const end = text.rfind(">(void)");
#else
    auto const begin = text.find("T = ") + 4;
    auto const end = text.find_first_of(";]", begin);
#endif
    text = text.substr(begin, end - begin);
    for (std::string_view const prefix : {std::string_view{"struct "}, std::string_view{"class "}})
        if (text.starts_with(prefix))
            text.remove_prefix(prefix.size());
    if (auto const last = text.rfind("::"); last != std::string_view::npos)
        text.remove_prefix(last + 2);
    return text;
}

// A copy of the name in an array of its own: a constant may not point into a function's signature string.
template <class T>
constexpr auto type_name_array() noexcept
{
    constexpr std::size_t size = extract_type_name<T>().size();
    std::array<char, size> name{};
    auto const text = extract_type_name<T>();
    for (std::size_t i = 0; i < size; ++i)
        name[i] = text[i];
    return name;
}

template <class T>
inline constexpr auto type_name_storage = type_name_array<T>();

} // namespace detail

// The unqualified name of a type, from the compiler's own spelling of it (GCC, Clang, MSVC).
template <class T>
[[nodiscard]] constexpr std::string_view type_name() noexcept
{
    return {detail::type_name_storage<T>.data(), detail::type_name_storage<T>.size()};
}

// The name of a message, for logs: `T::message_name` if it declares one, the name of its type otherwise.
template <Message T>
[[nodiscard]] constexpr std::string_view message_name() noexcept
{
    if constexpr (requires {
                      { T::message_name } -> std::convertible_to<std::string_view>;
                  })
        return T::message_name;
    else
        return type_name<T>();
}

// The name of a registered message ("unknown" for an opcode no family registers): Registry.h.
[[nodiscard]] std::string_view to_string(Opcode opcode) noexcept;
[[nodiscard]] std::string_view to_string(MessageClass message_class) noexcept;
[[nodiscard]] std::string_view to_string(Priority priority) noexcept;

} // namespace cm::link
