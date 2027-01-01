// SPDX-License-Identifier: MIT
// What comes with a spell that no row of the client ties to it: behind a Power Word: Shield, a weariness that refuses the next one for a while. Which:
// data/companions.txt, which says how it is written.
#pragma once

#include "gamedata/SpellTables.h"

#include <cm/bytes/Expected.h>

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
    enum class When : std::uint8_t
    {
        before,
        after,
        on_itself, // after, and only when it is cast on oneself
    };
    std::uint32_t spell = 0;
    When when = When::after;
};

class Companions
{
public:
    Companions() = default;
    // An error names the line.
    [[nodiscard]] static cm::expected<Companions, std::string> make(gamedata::SpellData const& data, std::string_view text);

    [[nodiscard]] std::span<Companion const> of(std::uint32_t spell) const;
    // The states of who has this aura (bits of UNIT_FIELD_AURASTATE): 2.4.3 refuses by them the spells it comes with.
    [[nodiscard]] std::uint32_t states_of(std::uint32_t aura) const;
    [[nodiscard]] std::uint32_t states() const noexcept { return m_all_states; }
    // The auras that are this one, which the client does not have.
    [[nodiscard]] std::span<std::uint32_t const> meant_by(std::uint32_t mark) const;

private:
    std::map<std::uint32_t, std::vector<Companion>> m_with;
    std::map<std::uint32_t, std::uint32_t> m_states;
    std::uint32_t m_all_states = 0;
    std::map<std::uint32_t, std::vector<std::uint32_t>> m_marks;
};

[[nodiscard]] std::string_view companions() noexcept; // the text of data/companions.txt

} // namespace cm::spells
