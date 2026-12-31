// SPDX-License-Identifier: MIT
// Which spells of its class an effect is for: those a talent changes (Modifiers.h), those that set another aura off or that it makes stronger. 3.3.5a's client has it whole. Those before it have a half of it
// at the best, and nothing at all for one such effect in six in 1.12.1, two in three in 2.4.3: the server alone knew. Whoever runs the server may
// write what is missing in spell_masks.txt, beside client.db; none comes with the server. A line for each effect; # begins a remark:
//
//     tbc 12519 0 4001000a0000        the games (vanilla, tbc; * for both), the spell (each rank), its effect from 0, the bits in hexadecimal
//
// An effect that has none is for no spell.
#pragma once

#include "game/spells/Modifiers.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace cm::spells
{

class ClassMasks
{
public:
    explicit ClassMasks(link::Expansion version = link::Expansion::classic) noexcept : m_version{version} {}

    // An error names the line; nothing is taken then.
    [[nodiscard]] cm::expected<void, std::string> add(std::string_view text);
    [[nodiscard]] cm::expected<void, std::string> add_from(std::filesystem::path const& file);

    [[nodiscard]] ClassMask of(gamedata::Spell const& spell, std::size_t effect) const;
    // Whether this effect of an aura is for that spell: what the auras 109 (a spell on whom one's spell hits) and 112 (more against one who is
    // frozen, nearly dead...) ask first. Unlike a modifier it goes by the family of the aura, and leaves no spell out.
    [[nodiscard]] bool aims_at(gamedata::Spell const& aura, std::size_t effect, gamedata::Spell const& spell) const;

private:
    link::Expansion m_version;
    std::map<std::pair<std::uint32_t, std::uint8_t>, ClassMask> m_written;
};

} // namespace cm::spells
