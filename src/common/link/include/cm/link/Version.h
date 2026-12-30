// SPDX-License-Identifier: MIT
// The version of the link's protocol: one number for every message, every program, every link.
//
// No compatibility between versions: a link opens only between two programs of the same version. Alone on a machine, they
// are the same file; a node on another machine must be updated with the centre. It is checked once, by the server, on the
// first message (Hello); a peer of another version is refused, and both sides say which version each speaks and which
// program to update.
//
// To change anything on the wire (a message, a field, a bound, a value of an enumeration): change it, and increment
// protocol_version. Nothing else: no ranges, no feature list, no optional tail. The only thing never to change is the start
// of Hello and Welcome (msg::Greeting): it is what lets two versions tell each other apart.
#pragma once

#include <cstdint>

namespace cm::link
{

inline constexpr std::uint16_t protocol_version = 26;

inline constexpr std::uint16_t default_port = 3725;

} // namespace cm::link
