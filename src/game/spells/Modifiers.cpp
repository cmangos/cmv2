// SPDX-License-Identifier: MIT
#include "game/spells/Modifiers.h"

#include <algorithm>
#include <bit>
#include <limits>

namespace cm::spells
{

std::vector<Modifiers::Total> Modifiers::add(Op op, bool percent, ClassMask const& mask, std::int32_t amount, std::uint32_t counted)
{
    std::vector<Total> changed;
    auto const number = static_cast<std::uint8_t>(op);
    if (number >= modifier_ops(m_version) || amount == 0)
        return changed;
    if (counted != 0)
        m_counted.push_back({counted, op, percent, mask, amount});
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

bool Modifiers::is_for(gamedata::Spell const& spell) const noexcept
{
    return spell.spell_class_set != 0 && spell.spell_class_set == m_family && (spell.attributes_ex_c & attribute_ex_c::no_modifiers) == 0;
}

Modifiers::Whole64 Modifiers::summed(gamedata::Spell const& spell, Op op) const noexcept
{
    Whole64 out;
    auto& [flat, percent] = out;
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
    return out;
}

Modifiers::Sum Modifiers::sum(gamedata::Spell const& spell, Op op) const noexcept
{
    if (!is_for(spell))
        return {};
    auto const [flat, percent] = summed(spell, op);
    constexpr std::int64_t most = std::numeric_limits<std::int32_t>::max();
    return {static_cast<std::int32_t>(std::clamp(flat, -most, most)),
            static_cast<std::int32_t>(std::clamp<std::int64_t>(percent, 0, most))};
}

std::vector<std::uint32_t> Modifiers::counted(gamedata::Spell const& spell, Op op, std::int32_t value) const
{
    std::vector<std::uint32_t> out;
    if (value <= 0 || !is_for(spell))
        return out;
    struct One
    {
        std::uint32_t aura = 0;
        bool percent = false;
        std::int64_t value = 0;
    };
    std::vector<One> its;
    auto [flat, percent] = summed(spell, op);
    for (auto const& one : m_counted)
    {
        if (one.op != op || !is_aimed_at(m_family, one.mask, spell))
            continue;
        int bits = 0;
        for (std::size_t word = 0; word < one.mask.size(); ++word)
            bits += std::popcount(one.mask.at(word) & spell.spell_class_mask.at(word));
        its.push_back({one.aura, one.percent, std::int64_t{one.value} * (client_counts(m_version, op) ? bits : 1)});
        (one.percent ? percent : flat) -= its.back().value;
    }
    std::ranges::stable_sort(its, {}, &One::aura);
    bool const to_nothing = op == Op::cost || op == Op::cast_time;
    for (auto const& one : its)
    {
        if (to_nothing && (value + flat <= 0 || percent <= 0))
            break;
        (one.percent ? percent : flat) += one.value;
        if (!std::ranges::contains(out, one.aura))
            out.push_back(one.aura);
    }
    return out;
}

Modifiers Modifiers::without(std::uint32_t counted) const
{
    auto out = *this;
    for (auto const& one : m_counted)
        if (one.aura == counted)
            out.add(one.op, one.percent, one.mask, -one.value);
    std::erase_if(out.m_counted, [&](Counted const& one) { return one.aura == counted; });
    return out;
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
