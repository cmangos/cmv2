// SPDX-License-Identifier: MIT
// The version of the process: one program serves every version, and each process of the game runs one, given at its start
// and never changed after.
//
// The relay alone has clients of several versions: it sets none for itself, and says whose version it is around what it does for
// each (VersionOf). What forgets to say it stops, as a process without a version does.
//
// The version is not exposed: code asks since(x) (this version or a later one), before(x) (an earlier one) or
// has(Feature::...), always an order, never an equality, so that a version added later never falls silently into the
// wrong branch. Each is a load and a comparison of a value set at start: cheap, but a hot loop chooses once, at start
// (a function, a table, a strategy for the version), and then tests nothing per entity and per tick.
//
// The tables of the process's version (wire, present, find_opcode...) are in tables/gen/Tables.h; the handlers of
// the opcodes in Handlers.h. Before set_version, any of them stops the process with a clear message (a bug
// of the program's start, not a state of the network).
#pragma once

#include "game/client/Features.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <string>

namespace cm::client
{

namespace detail
{

inline constexpr std::uint8_t no_version = 0xFF;

// The process's version, as a value of Expansion; no_version until set_version. Written once, at start.
inline constinit std::uint8_t process_version = no_version;
// That of the client this thread works for; no_version: the process's.
inline constinit thread_local std::uint8_t thread_version = no_version;

// Writes what was read before the version was set, and aborts (out of line: the callers keep only a branch).
[[noreturn]] void version_not_set(const char* what) noexcept;

[[nodiscard]] inline Expansion process_expansion() noexcept
{
    auto const version = thread_version != no_version ? thread_version : process_version;
    if (version == no_version) [[unlikely]]
        version_not_set("the process's version");
    return static_cast<Expansion>(version);
}

} // namespace detail

// Sets the process's version, once, before anything reads it. A second call fails, whatever its value: the version of
// a process never changes.
[[nodiscard]] cm::expected<void, std::string> set_version(Expansion expansion);

// While it lives, this thread works for a client of this version.
class VersionOf
{
public:
    explicit VersionOf(Expansion expansion) noexcept : m_before(detail::thread_version) { detail::thread_version = static_cast<std::uint8_t>(expansion); }
    ~VersionOf() { detail::thread_version = m_before; }
    VersionOf(VersionOf const&) = delete;
    VersionOf& operator=(VersionOf const&) = delete;

private:
    std::uint8_t m_before;
};

// Whether set_version was called (a program's start checks it; the game's code never needs to).
[[nodiscard]] inline bool version_is_set() noexcept
{
    return detail::process_version != detail::no_version;
}

// This version is `expansion` or a later one.
[[nodiscard]] inline bool since(Expansion expansion) noexcept
{
    return detail::process_expansion() >= expansion;
}

// This version is earlier than `expansion`.
[[nodiscard]] inline bool before(Expansion expansion) noexcept
{
    return detail::process_expansion() < expansion;
}

// This version has the novelty (Features.h).
[[nodiscard]] inline bool has(Feature feature) noexcept
{
    return since(introduced_in(feature));
}

} // namespace cm::client
