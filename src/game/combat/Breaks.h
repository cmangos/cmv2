// SPDX-License-Identifier: MIT
// The damage that what holds somebody bears before it breaks: a fear, a root...
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace cm::combat
{

using BreakTable = std::map<std::uint32_t, std::uint32_t>; // by the level of who is held
// A text of ours (data/control_breaks.txt), for each version.
[[nodiscard]] cm::expected<std::array<BreakTable, link::expansion_count>, std::string> read_break_table(std::string_view text);
// In the middle. Between two levels of the table, a straight line; 0 when it is empty.
[[nodiscard]] double damage_borne(BreakTable const& table, std::uint8_t level);

} // namespace cm::combat
