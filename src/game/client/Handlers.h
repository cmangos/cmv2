// SPDX-License-Identifier: MIT
// The handlers of the client's opcodes, for the process's version (Version.h). Built once at start, after
// the version is set: a handler is registered by name, and kept under the number this version gives it, so that
// find() is one comparison and one index, with no lookup of the name and no test of the version.
//
// Registering a name the version does not have is refused (on() fails with a clear message): the program does not
// start. Those that some versions lack are registered under the branch of their version (`if (has(Feature::arena))`).
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cm::client
{

// Handler: a callable that converts to bool when set (cm::move_only_function...).
template <typename Handler>
class HandlerTable
{
public:
    HandlerTable()
        : m_handlers(gen::opcode_by_wire.front().size())
    {
    }

    // The handler of `op` in the process's version; fails when this version has no such opcode.
    [[nodiscard]] cm::expected<void, std::string> on(Opcode op, Handler handler)
    {
        auto const number = wire(op);
        if (!number)
            return cm::unexpected(std::string{to_string(op)} + " is not in " +
                                  std::string{link::to_string(detail::process_expansion())} +
                                  ": register it under the branch of its version (has(Feature::...), since(...))");
        m_handlers[*number] = std::move(handler);
        return {};
    }

    // The handler of a number from the client: none when the version has no such opcode, or nothing handles it.
    [[nodiscard]] const Handler* find(std::uint16_t number) const noexcept
    {
        if (number >= m_handlers.size())
            return nullptr;
        auto const& handler = m_handlers[number];
        return handler ? &handler : nullptr;
    }

private:
    std::vector<Handler> m_handlers; // by the number of this version
};

} // namespace cm::client
