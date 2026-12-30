// SPDX-License-Identifier: MIT
#include "map/world/Runes.h"

#include "map/world/Subjects.h"

#include <utility>

namespace cm::map::world
{

using link::Expansion;

namespace
{

constexpr std::uint8_t death_knight = 6;
constexpr auto rune_comes_back = std::chrono::seconds{10};

struct RuneSet // a death knight's
{
    spells::Runes runes{{{0}, {0}, {1}, {1}, {2}, {2}}};
    std::array<Clock::time_point, 6> back{};
};

void rune_back(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    if (auto* const its = m.registry().try_get<RuneSet>(who))
        for (std::size_t i = 0; i < its->runes.size(); ++i)
            its->runes.at(i).ready = its->runes.at(i).ready || its->back.at(i) <= m.now();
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
        r.emplace<RuneSet>(who);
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
            its->back.at(i) = m.now() + rune_comes_back;
            used.back.push_back(0);
        }
    used.after = ready_runes(its->runes);
    go.runes = std::move(used);
    m.later(m.now() + rune_comes_back, who, &rune_back);
}

void runes(Subjects& to)
{
    to.lands(&land);
}

} // namespace cm::map::world
