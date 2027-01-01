// SPDX-License-Identifier: MIT
#include "game/spells/Companions.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <array>
#include <format>
#include <locale>
#include <sstream>
#include <utility>

namespace cm::spells
{

namespace
{

constexpr std::array whens{std::pair{std::string_view{"before"}, Companion::When::before}, std::pair{std::string_view{"after"}, Companion::When::after},
    std::pair{std::string_view{"itself"}, Companion::When::on_itself}};

constexpr std::string_view a_mark = "mark";

struct Line
{
    std::string games;
    std::string what;
    std::vector<std::uint32_t> first;  // before the word between
    std::vector<std::uint32_t> second; // after it
};

cm::expected<Line, std::string> parted(std::istringstream& words, std::string games)
{
    Line out{.games = std::move(games), .what = {}, .first = {}, .second = {}};
    words >> out.what;
    bool const marks = out.what == a_mark;
    if (!marks && std::ranges::find(whens, std::string_view{out.what}, &decltype(whens)::value_type::first) == whens.end())
        return cm::unexpected(std::format("expected before, after, itself or mark, not \"{}\"", out.what));
    std::string_view const between = marks ? "is" : "with";
    bool passed = false;
    for (std::string word; words >> word;)
    {
        if (word == between && !passed)
        {
            passed = true;
            continue;
        }
        std::uint32_t spell = 0;
        if (std::istringstream number{word}; !(number >> spell) || !number.eof() || spell == 0)
            return cm::unexpected(std::format("not a spell: \"{}\"", word));
        (passed ? out.second : out.first).push_back(spell);
    }
    if (out.first.empty() || out.second.empty())
        return cm::unexpected(std::format("spells are missing beside \"{}\"", between));
    return out;
}

} // namespace

cm::expected<std::array<CompanionRows, link::expansion_count>, std::string> read_companions(std::string_view text)
{
    std::array<CompanionRows, link::expansion_count> out;
    std::istringstream lines{std::string{text}};
    std::size_t count = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++count;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string games;
        if (!(words >> games))
            continue;
        auto const of = gamedata::text::set_of(games, true);
        if (!of)
            return cm::unexpected(std::format("line {}: no such game: \"{}\"", count, games));
        auto const its = parted(words, std::move(games));
        if (!its)
            return cm::unexpected(std::format("line {}: {}", count, its.error()));
        for (std::size_t version = 0; version < out.size(); ++version)
        {
            if (((*of >> version) & 1U) == 0)
                continue;
            auto& rows = out.at(version);
            if (its->what == a_mark)
            {
                for (auto const spell : its->first)
                    for (auto const meant : its->second)
                        rows[spell].push_back({.spell = meant, .when = Companion::When::is_it});
                continue;
            }
            auto const when = std::ranges::find(whens, std::string_view{its->what}, &decltype(whens)::value_type::first)->second;
            for (auto const spell : its->second)
                for (auto const other : its->first)
                    rows[spell].push_back({.spell = other, .when = when});
        }
    }
    return out;
}

Companions::Companions(gamedata::SpellData const& data, CompanionRows const& rows)
{
    for (auto const& [spell, all] : rows)
        for (auto const& one : all)
        {
            if (data.find(one.spell) == nullptr)
                continue;
            if (one.when == Companion::When::is_it)
            {
                m_marks[spell].push_back(one.spell);
                continue;
            }
            auto const* const row = data.find(spell);
            if (row == nullptr)
                continue;
            m_with[spell].push_back(one);
            for (auto const state : {row->exclude_caster_aura_state, row->exclude_target_aura_state})
                if (state >= 1 && state <= 32)
                    m_states[one.spell] |= 1U << (state - 1U);
        }
}

std::span<Companion const> Companions::of(std::uint32_t spell) const
{
    auto const at = m_with.find(spell);
    return at == m_with.end() ? std::span<Companion const>{} : std::span<Companion const>{at->second};
}

std::uint32_t Companions::states_of(std::uint32_t aura) const
{
    auto const at = m_states.find(aura);
    return at == m_states.end() ? 0 : at->second;
}

std::span<std::uint32_t const> Companions::meant_by(std::uint32_t mark) const
{
    auto const at = m_marks.find(mark);
    return at == m_marks.end() ? std::span<std::uint32_t const>{} : std::span<std::uint32_t const>{at->second};
}

} // namespace cm::spells
