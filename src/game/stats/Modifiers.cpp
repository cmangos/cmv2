// SPDX-License-Identifier: MIT
#include "game/stats/Modifiers.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace cm::stats
{

namespace
{

// The amount ends the order: two lines that differ by nothing else still have one place each. An amount is finite
// (add), so the order is total.
bool before(Contribution const& a, Contribution const& b) noexcept
{
    return std::tie(a.channel, a.stage, a.source, a.spell, a.effect, a.amount) <
           std::tie(b.channel, b.stage, b.source, b.spell, b.effect, b.amount);
}

bool is_part(Contribution const& line) noexcept
{
    return line.stage >= Stage::of_strength;
}

bool is_known(Contribution const& line) noexcept
{
    return static_cast<std::size_t>(line.channel) < channel_count && line.stage <= Stage::of_armor &&
           std::isfinite(line.amount) && line.amount != 0.0F;
}

// A percent as a factor. A speed is slowed as the client's times are: 20 % slower takes 1.2 times as long.
double factor(Channel channel, float percent) noexcept
{
    auto const amount = static_cast<double>(percent);
    bool const speed = channel >= Channel::haste && channel < Channel::haste + 3;
    if (amount < 0 && (speed || channel == Channel::cast_speed))
        return 100.0 / (100.0 - amount);
    return std::max(0.0, (100.0 + amount) / 100.0);
}

} // namespace

void Modifiers::add(Contribution const& line)
{
    if (!is_known(line))
        return;
    auto& lines = is_part(line) ? m_parts : m_lines;
    lines.insert(std::ranges::upper_bound(lines, line, before), line);
}

void Modifiers::add(std::span<const Contribution> lines)
{
    if (lines.size() < 8) // an aura or an item: each at its place; a whole character: all of them, then in order
    {
        for (auto const& line : lines)
            add(line);
        return;
    }
    for (auto const& line : lines)
        if (is_known(line))
            (is_part(line) ? m_parts : m_lines).push_back(line);
    std::ranges::sort(m_lines, before);
    std::ranges::sort(m_parts, before);
}

std::size_t Modifiers::remove(Source source)
{
    auto const is_its = [&](Contribution const& line) { return line.source == source; };
    return std::erase_if(m_lines, is_its) + std::erase_if(m_parts, is_its);
}

void Modifiers::clear() noexcept
{
    m_lines.clear();
    m_parts.clear();
}

Totals Modifiers::totals() const noexcept
{
    Totals totals;
    for (std::size_t i = 0; i < m_lines.size();)
    {
        // The lines of a channel and a stage follow one another.
        auto const channel = m_lines[i].channel;
        auto const stage = m_lines[i].stage;
        auto& total = totals[static_cast<std::size_t>(channel)];
        double best = 0;
        double worst = 0;
        for (; i < m_lines.size() && m_lines[i].channel == channel && m_lines[i].stage == stage; ++i)
        {
            auto const amount = m_lines[i].amount;
            switch (stage)
            {
            case Stage::base: total.base += static_cast<double>(amount); break;
            case Stage::base_percent: total.base_factor *= factor(channel, amount); break;
            case Stage::bonus: (amount > 0 ? total.up : total.down) += static_cast<double>(amount); break;
            case Stage::apart: total.apart += static_cast<double>(amount); break;
            case Stage::percent:
                total.factor *= factor(channel, amount);
                if (m_lines[i].source.kind != Source::Kind::aura)
                    total.lasting_factor *= factor(channel, amount);
                break;
            default:
                best = std::max(best, static_cast<double>(amount));
                worst = std::min(worst, static_cast<double>(amount));
                break;
            }
        }
        total.up += best;
        total.down += worst;
    }
    return totals;
}

} // namespace cm::stats
