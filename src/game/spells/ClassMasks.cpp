// SPDX-License-Identifier: MIT
#include "game/spells/ClassMasks.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <format>
#include <locale>
#include <sstream>

namespace cm::spells
{

cm::expected<void, std::string> ClassMasks::add(std::string_view text)
{
    auto written = m_written;
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string versions;
        if (!(words >> versions))
            continue;
        std::uint32_t spell = 0;
        std::uint32_t effect = 0;
        std::uint64_t bits = 0;
        std::string rest;
        words >> spell >> effect >> std::hex >> bits;
        auto const of = gamedata::text::set_of(versions, true);
        if (!words || (words >> rest) || !of || effect >= 3 || bits == 0)
            return cm::unexpected(std::format("line {}: expected \"games spell effect bits\"", number));
        if ((*of >> static_cast<unsigned>(m_version) & 1U) != 0)
            written[{spell, static_cast<std::uint8_t>(effect)}] = {static_cast<std::uint32_t>(bits), static_cast<std::uint32_t>(bits >> 32U), 0};
    }
    m_written = std::move(written);
    return {};
}

cm::expected<void, std::string> ClassMasks::add_from(std::filesystem::path const& file)
{
    auto const all = gamedata::text::content(file);
    if (!all)
        return cm::unexpected(all.error());
    if (auto done = add(*all); !done)
        return cm::unexpected(gamedata::text::shown(file) + ", " + done.error());
    return {};
}

ClassMask ClassMasks::of(gamedata::Spell const& spell, std::size_t effect) const
{
    if (m_version >= link::Expansion::wotlk)
    {
        std::array const masks{&spell.effect_spell_class_mask_a, &spell.effect_spell_class_mask_b, &spell.effect_spell_class_mask_c};
        return *masks.at(effect);
    }
    if (auto const at = m_written.find({spell.id, static_cast<std::uint8_t>(effect)}); at != m_written.end())
        return at->second;
    return {spell.effect_item_type.at(effect), 0, 0};
}

bool ClassMasks::aims_at(gamedata::Spell const& aura, std::size_t effect, gamedata::Spell const& spell) const
{
    return is_aimed_at(aura.spell_class_set, of(aura, effect), spell);
}

} // namespace cm::spells
