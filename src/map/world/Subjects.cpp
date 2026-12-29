// SPDX-License-Identifier: MIT
#include "map/world/Subjects.h"

#include <stdexcept>
#include <string>

namespace cm::map::world
{

#define SUBJECT(name) void name(Subjects& to); // NOLINT(bugprone-macro-parentheses): a declaration
#include "map/world/Subjects.inc"
#undef SUBJECT

Subjects::Subjects()
{
#define SUBJECT(name) name(*this);
#include "map/world/Subjects.inc"
#undef SUBJECT
}

void Subjects::packet(client::Opcode opcode, OnPacket handler)
{
    auto const number = client::wire(opcode);
    if (!number)
        return; // this version has none
    if (m_packets.find(*number) != nullptr)
        throw std::logic_error("two subjects of the world take " + std::string{client::to_string(opcode)});
    (void)m_packets.on(opcode, handler);
}

Subjects::OnPacket Subjects::find(std::uint16_t number) const noexcept
{
    auto const* const handler = m_packets.find(number);
    return handler == nullptr ? nullptr : *handler;
}

} // namespace cm::map::world
