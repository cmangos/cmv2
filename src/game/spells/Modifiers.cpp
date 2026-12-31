// SPDX-License-Identifier: MIT
#include "game/spells/Modifiers.h"

#include <algorithm>
#include <limits>

namespace cm::spells
{

std::vector<Modifiers::Total> Modifiers::add(Op op, bool percent, ClassMask const& mask, std::int32_t amount)
{
    std::vector<Total> changed;
    auto const number = static_cast<std::uint8_t>(op);
    if (number >= modifier_ops(m_version) || amount == 0)
        return changed;
    for (std::uint8_t bit = 0; bit < modifier_bits(m_version); ++bit)
    {
        if ((mask[bit / 32U] >> (bit % 32U) & 1U) == 0)
            continue;
        auto const same = std::ranges::find_if(
            m_totals, [&](Total const& total) { return total.bit == bit && total.op == number && total.percent == percent; });
        if (same == m_totals.end())
        {
            m_totals.push_back({bit, number, percent, amount});
            changed.push_back(m_totals.back());
            continue;
        }
        same->value += amount;
        changed.push_back(*same);
        if (same->value == 0)
        {
            *same = m_totals.back();
            m_totals.pop_back();
        }
    }
    if (!changed.empty() && !client_counts(m_version, op))
    {
        auto const same = std::ranges::find_if(
            m_whole, [&](Whole const& one) { return one.op == number && one.percent == percent && one.mask == mask; });
        if (same == m_whole.end())
            m_whole.push_back({number, percent, mask, amount});
        else if ((same->value += amount) == 0)
        {
            *same = m_whole.back();
            m_whole.pop_back();
        }
    }
    return changed;
}

Modifiers::Sum Modifiers::sum(gamedata::Spell const& spell, Op op) const noexcept
{
    if (spell.spell_class_set == 0 || spell.spell_class_set != m_family ||
        (spell.attributes_ex_c & attribute_ex_c::no_modifiers) != 0)
        return {};
    std::int64_t flat = 0;
    std::int64_t percent = 100;
    if (!client_counts(m_version, op))
    {
        for (auto const& one : m_whole)
            if (one.op == static_cast<std::uint8_t>(op) && is_aimed_at(m_family, one.mask, spell))
                (one.percent ? percent : flat) += one.value;
    }
    else
        for (auto const& total : m_totals)
            if (total.op == static_cast<std::uint8_t>(op) && (spell.spell_class_mask[total.bit / 32U] >> (total.bit % 32U) & 1U) != 0)
                (total.percent ? percent : flat) += total.value;
    constexpr std::int64_t most = std::numeric_limits<std::int32_t>::max();
    return {static_cast<std::int32_t>(std::clamp(flat, -most, most)),
            static_cast<std::int32_t>(std::clamp<std::int64_t>(percent, 0, most))};
}

std::int32_t Modifiers::apply(gamedata::Spell const& spell, Op op, std::int32_t value) const noexcept
{
    auto const all = sum(spell, op);
    if (all.nothing())
        return value;
    constexpr std::int64_t most = std::numeric_limits<std::int32_t>::max();
    auto const moved = std::clamp(static_cast<std::int64_t>(value) + all.flat, -most, most);
    return static_cast<std::int32_t>(std::clamp(moved * all.percent / 100, -most, most));
}

double Modifiers::apply(gamedata::Spell const& spell, Op op, double value) const noexcept
{
    auto const all = sum(spell, op);
    if (all.nothing())
        return value;
    return (value + all.flat) * all.percent / 100;
}

} // namespace cm::spells
