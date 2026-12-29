// SPDX-License-Identifier: MIT
#include "gamedata/SpellTables.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace cm::gamedata
{

cm::expected<std::vector<Spell>, std::string> correct(link::Expansion, Table<Spell> const&)
{
    return std::vector<Spell>{};
}

cm::expected<SpellData, std::string> SpellData::read(ClientData& client)
{
    SpellData out;
    out.version = client.version();
    std::string error;
    auto const take = [&]<class Row>(Table<Row>& into) {
        if (!error.empty())
            return;
        if (auto table = client.read<Row>())
            into = std::move(*table);
        else
            error = std::move(table.error());
    };
    take(out.client);
    take(out.cast_times);
    take(out.durations);
    take(out.radii);
    take(out.ranges);
    take(out.categories);
    take(out.totem_categories);
    take(out.difficulties);
    take(out.rune_costs);
    take(out.forms);
    take(out.abilities);
    if (!error.empty())
        return cm::unexpected(std::move(error));
    if (out.version < link::Expansion::wotlk) // one range for friends and enemies
    {
        std::vector<SpellRange> rows{out.ranges.rows().begin(), out.ranges.rows().end()};
        for (auto& row : rows)
        {
            row.least_friend = row.least;
            row.most_friend = row.most;
        }
        out.ranges = Table<SpellRange>{std::move(rows)};
    }
    auto corrections = correct(out.version, out.client);
    if (!corrections)
        return cm::unexpected(std::move(corrections.error()));
    out.corrected = Table<Spell>{std::move(*corrections)};
    out.index();
    return out;
}

void SpellData::index()
{
    abilities_by_spell.resize(abilities.size());
    std::iota(abilities_by_spell.begin(), abilities_by_spell.end(), 0U);
    std::ranges::stable_sort(abilities_by_spell, {}, [this](std::uint32_t row) { return abilities.rows()[row].spell; });
}

std::vector<SkillLineAbility const*> SpellData::abilities_of(std::uint32_t spell) const
{
    std::vector<SkillLineAbility const*> out;
    auto const found =
        std::ranges::equal_range(abilities_by_spell, spell, {}, [this](std::uint32_t row) { return abilities.rows()[row].spell; });
    for (auto const row : found)
        out.push_back(&abilities.rows()[row]);
    return out;
}

std::uint32_t SpellData::in_difficulty(Spell const& spell, std::size_t difficulty) const noexcept
{
    auto const* const row = difficulties.find(spell.difficulty);
    if (row == nullptr || difficulty >= row->spells.size() || row->spells[difficulty] <= 0)
        return spell.id;
    return static_cast<std::uint32_t>(row->spells[difficulty]);
}

std::size_t SpellData::memory() const noexcept
{
    return client.memory() + corrected.memory() + cast_times.memory() + durations.memory() + radii.memory() + ranges.memory() +
           categories.memory() + difficulties.memory() + rune_costs.memory() + forms.memory() + totem_categories.memory() +
           abilities.memory() + abilities_by_spell.capacity() * sizeof(std::uint32_t);
}

} // namespace cm::gamedata
