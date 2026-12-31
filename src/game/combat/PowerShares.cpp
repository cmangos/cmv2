// SPDX-License-Identifier: MIT
#include "game/combat/PowerShares.h"

#include "game/combat/Damage.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <format>
#include <locale>
#include <sstream>

namespace cm::combat
{

namespace
{

constexpr double most_share = 10;

constexpr std::uint64_t key_of(std::uint32_t spell, std::size_t effect) noexcept
{
    return std::uint64_t{spell} * spell_effects + effect;
}

// "0.15", or six between "/": without combo points, then with 1 to 5.
bool read_attack(std::string text, PowerShares::Row& row)
{
    auto const parts = std::ranges::count(text, '/') + 1;
    if (parts != 1 && parts != 1 + static_cast<std::ptrdiff_t>(most_points))
        return false;
    std::ranges::replace(text, '/', ' ');
    std::istringstream words{text};
    words.imbue(std::locale::classic());
    words >> row.attack;
    if (parts > 1)
        for (auto& one : row.with_points)
            words >> one;
    std::string rest;
    return !words.fail() && !(words >> rest);
}

bool makes_sense(PowerShares::Row const& row) noexcept
{
    auto const fine = [](double share) { return share >= 0 && share <= most_share; };
    return fine(row.spell) && fine(row.attack) && std::ranges::all_of(row.with_points, fine) && fine(row.dice) && row != PowerShares::Row{};
}

} // namespace

void PowerShares::set(std::uint32_t spell, std::size_t effect, Row const& row)
{
    if (effect < spell_effects)
        m_rows.insert_or_assign(key_of(spell, effect), row);
}

PowerShares::Row const* PowerShares::find(std::uint32_t spell, std::size_t effect) const noexcept
{
    auto const at = effect < spell_effects ? m_rows.find(key_of(spell, effect)) : m_rows.end();
    return at == m_rows.end() ? nullptr : &at->second;
}

cm::expected<AllPowerShares, std::string> read_power_shares(std::string_view text)
{
    AllPowerShares out;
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
        std::size_t effect = 0;
        std::string attack;
        std::string rest;
        PowerShares::Row row;
        words >> spell >> effect >> row.spell >> attack >> row.dice;
        auto const of_versions = gamedata::text::set_of(versions, true);
        if (!words || (words >> rest) || !of_versions || spell == 0 || effect < 1 || effect > spell_effects || !read_attack(attack, row) || !makes_sense(row))
            return cm::unexpected(std::format("line {}: expected \"game spell effect spell-share attack-share dice\"", number));
        for (std::size_t version = 0; version < out.size(); ++version)
            if ((*of_versions >> version & 1U) != 0)
            {
                if (out.at(version).find(spell, effect - 1) != nullptr)
                    return cm::unexpected(std::format("line {}: the spell {} has its effect {} already", number, spell, effect));
                out.at(version).set(spell, effect - 1, row);
            }
    }
    return out;
}

std::optional<PowerShare> power_share(
    link::Expansion version, PowerShares const& shares, gamedata::Spell const& spell, std::size_t effect, std::uint8_t points) noexcept
{
    if (effect >= spell_effects || (shares.empty() && version < link::Expansion::wotlk))
        return std::nullopt;
    PowerShare out;
    if (auto const* const row = shares.find(spell.id, effect))
    {
        std::size_t const with = std::min<std::size_t>(points, most_points);
        out.spell = row->spell;
        out.attack = row->attack + (with > 0 ? row->with_points.at(with - 1) : 0);
        out.attack_most = out.attack + row->dice * static_cast<double>(with);
    }
    if (out.spell == 0)
        out.spell = power_share(version, spell, effect).value_or(0);
    return out;
}

bool of_ranged_power(gamedata::Spell const& spell) noexcept
{
    constexpr std::uint8_t of_hunters = 9; // the family
    constexpr std::uint8_t of_melee = 2;
    return spell.spell_class_set == of_hunters && spell.defense_type != of_melee;
}

} // namespace cm::combat
