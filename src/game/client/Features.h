// SPDX-License-Identifier: MIT
// What each expansion brought, and the families of clients: the facts behind since/before/has (Version.h),
// without a version.
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cm::client
{

using link::Expansion;

// The novelties of the expansions: a branch on a version says why it exists (has(Feature::arena)), rather than
// comparing versions. One line per novelty in `features`, in the order of the enumeration.
enum class Feature : std::uint8_t
{
    arena,        // arena teams and matches
    flight,       // flying mounts
    vehicles,     // vehicles and their seats
    achievements, // achievements and criteria
};

struct FeatureSince
{
    Feature feature;
    Expansion since;
    std::string_view name;
};

inline constexpr std::array features{
    FeatureSince{Feature::arena, Expansion::tbc, "arena"},
    FeatureSince{Feature::flight, Expansion::tbc, "flight"},
    FeatureSince{Feature::vehicles, Expansion::wotlk, "vehicles"},
    FeatureSince{Feature::achievements, Expansion::wotlk, "achievements"},
};

[[nodiscard]] consteval bool features_in_order() noexcept
{
    for (std::size_t i = 0; i < features.size(); ++i)
        if (static_cast<std::size_t>(features[i].feature) != i)
            return false;
    return true;
}
static_assert(features_in_order(), "one line of `features` per Feature, in the order of the enumeration");

// The expansion that brought a novelty.
[[nodiscard]] constexpr Expansion introduced_in(Feature feature) noexcept
{
    return features[static_cast<std::size_t>(feature)].since;
}

[[nodiscard]] constexpr std::string_view to_string(Feature feature) noexcept
{
    return features[static_cast<std::size_t>(feature)].name;
}

// A family of clients: one protocol, one build of the client. Each plays the content of one expansion.
enum class Family : std::uint8_t
{
    classic_1_12_1,
    tbc_2_4_3,
    wotlk_3_3_5,
};

[[nodiscard]] constexpr Expansion expansion_of(Family family) noexcept
{
    switch (family)
    {
    case Family::classic_1_12_1: return Expansion::classic;
    case Family::tbc_2_4_3: return Expansion::tbc;
    case Family::wotlk_3_3_5: return Expansion::wotlk;
    }
    return Expansion::classic;
}

// As the realms name it: "classic-1.12.1", "tbc-2.4.3", "wotlk-3.3.5".
[[nodiscard]] constexpr std::string_view to_string(Family family) noexcept
{
    switch (family)
    {
    case Family::classic_1_12_1: return "classic-1.12.1";
    case Family::tbc_2_4_3: return "tbc-2.4.3";
    case Family::wotlk_3_3_5: return "wotlk-3.3.5";
    }
    return "unknown";
}

// The family of an expansion by default (today, its only one).
[[nodiscard]] constexpr Family default_family(Expansion expansion) noexcept
{
    switch (expansion)
    {
    case Expansion::classic: return Family::classic_1_12_1;
    case Expansion::tbc: return Family::tbc_2_4_3;
    case Expansion::wotlk: return Family::wotlk_3_3_5;
    }
    return Family::classic_1_12_1;
}

} // namespace cm::client
