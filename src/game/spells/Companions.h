// SPDX-License-Identifier: MIT
// What comes with a spell that no row of the client ties to it: behind a Power Word: Shield, a weariness that refuses the next one for a while. Which:
// a table of the rules (rules/Tables.h, spell_companion), whose original is data/companions.txt.
#pragma once

#include "gamedata/SpellTables.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::spells
{

struct Companion
{
    enum class When : std::uint8_t // as the table has them
    {
        before,
        after,
        on_itself, // after, and only when it is cast on oneself
        is_it,     // it does not come: an aura that rows name and that the client does not have, and this is it
    };
    std::uint32_t spell = 0;
    When when = When::after;

    friend bool operator==(Companion const&, Companion const&) = default;
};
inline constexpr std::uint8_t last_when = static_cast<std::uint8_t>(Companion::When::is_it);
using CompanionRows = std::map<std::uint32_t, std::vector<Companion>>; // by spell, in their order

// The text data/companions.txt, that says how it is written; the error says which line.
[[nodiscard]] cm::expected<std::array<CompanionRows, link::expansion_count>, std::string> read_companions(std::string_view text);

class Companions // of the spells that the client has
{
public:
    Companions() = default;
    Companions(gamedata::SpellData const& data, CompanionRows const& rows);

    [[nodiscard]] std::span<Companion const> of(std::uint32_t spell) const;
    // The states of who has this aura (bits of UNIT_FIELD_AURASTATE): 2.4.3 refuses by them the spells it comes with.
    [[nodiscard]] std::uint32_t states_of(std::uint32_t aura) const;
    // The auras that are this one, which the client does not have.
    [[nodiscard]] std::span<std::uint32_t const> meant_by(std::uint32_t mark) const;

private:
    std::map<std::uint32_t, std::vector<Companion>> m_with;
    std::map<std::uint32_t, std::uint32_t> m_states;
    std::map<std::uint32_t, std::vector<std::uint32_t>> m_marks;
};

} // namespace cm::spells
