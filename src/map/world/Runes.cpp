// SPDX-License-Identifier: MIT
#include "map/world/Runes.h"

#include "map/world/Stats.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cm::map::world
{

using link::Expansion;

namespace
{

constexpr std::uint8_t death_knight = 6;

struct RuneSet // a death knight's
{
    spells::Runes runes{{{0}, {0}, {1}, {1}, {2}, {2}}};
    std::array<Clock::time_point, 6> back{};
    std::array<float, 4> a_second{0.1F, 0.1F, 0.1F, 0.1F}; // of each kind
};

void rune_back(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    if (auto* const its = m.registry().try_get<RuneSet>(who))
        for (std::size_t i = 0; i < its->runes.size(); ++i)
            its->runes.at(i).ready = its->runes.at(i).ready || its->back.at(i) <= m.now();
}

// For the part of one that lacks.
Clock::duration time_for(double part, float a_second)
{
    constexpr float slowest = 0.001F; // it comes back, whatever acts on it
    return std::chrono::milliseconds{std::llround(part * 1000 / std::max(a_second, slowest))};
}

std::uint8_t ready_runes(spells::Runes const& runes)
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < runes.size(); ++i)
        out = static_cast<std::uint8_t>(out | (runes.at(i).ready ? 1U << i : 0U));
    return out;
}

void land(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    if (client::since(Expansion::wotlk) && r.get<Character>(who).identity.class_id == death_knight)
    {
        auto& its = r.emplace<RuneSet>(who);
        if (auto const* const stats = stats_of(m, who))
            its.a_second = stats->rune_regen;
    }
}

} // namespace

std::optional<spells::Runes> runes_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<RuneSet>(who);
    return its == nullptr ? std::nullopt : std::optional{its->runes};
}

void take_runes(MapCopy& m, entt::entity who, std::array<std::uint8_t, 3> const& asked, client::SpellGo& go)
{
    auto* const its = m.registry().try_get<RuneSet>(who);
    if (its == nullptr || asked == std::array<std::uint8_t, 3>{})
        return;
    client::RunesUsed used{.before = ready_runes(its->runes), .after = 0, .back = {}};
    auto const taken = spells::choose_runes(its->runes, asked).value_or(0);
    for (std::size_t i = 0; i < its->runes.size(); ++i)
        if ((taken >> i & 1U) != 0)
        {
            its->runes.at(i).ready = false;
            its->back.at(i) = m.now() + time_for(1, its->a_second.at(its->runes.at(i).kind));
            m.later(its->back.at(i), who, &rune_back);
            used.back.push_back(0);
        }
    used.after = ready_runes(its->runes);
    go.runes = std::move(used);
}

void pace_runes(MapCopy& m, entt::entity who, std::array<float, 4> const& a_second)
{
    auto* const its = m.registry().try_get<RuneSet>(who);
    if (its == nullptr || its->a_second == a_second)
        return;
    for (std::size_t i = 0; i < its->runes.size(); ++i)
    {
        auto const kind = its->runes.at(i).kind;
        auto& back = its->back.at(i);
        if (its->runes.at(i).ready || back <= m.now() || its->a_second.at(kind) == a_second.at(kind))
            continue;
        auto const lacks = std::chrono::duration<double>(back - m.now()) / time_for(1, its->a_second.at(kind));
        back = m.now() + time_for(lacks, a_second.at(kind));
        m.later(back, who, &rune_back);
    }
    its->a_second = a_second;
}

void runes(Subjects& to)
{
    to.lands(&land);
}

} // namespace cm::map::world
