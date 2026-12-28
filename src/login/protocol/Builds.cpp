// SPDX-License-Identifier: MIT
#include "login/protocol/Builds.h"

#include <array>

namespace cm::login
{

namespace
{
// Public release numbers of each client build.
constexpr std::array<BuildInfo, 11> accepted_builds{{
    {5875, 1, 12, 1, ' '},
    {6005, 1, 12, 2, ' '},
    {6141, 1, 12, 3, ' '},
    {8606, 2, 4, 3, ' '},
    {9947, 3, 1, 3, ' '},
    {10505, 3, 2, 2, 'a'},
    {11159, 3, 3, 0, 'a'},
    {11403, 3, 3, 2, ' '},
    {11723, 3, 3, 3, 'a'},
    {12340, 3, 3, 5, 'a'},
    {13930, 3, 3, 5, 'a'}, // 3.3.5a for mainland China; every later build is accepted with this version
}};
} // namespace

std::optional<BuildInfo> find_accepted_build(std::uint16_t build) noexcept
{
    auto const& open_ended = accepted_builds.back();
    if (build >= open_ended.build)
    {
        auto info = open_ended;
        info.build = build;
        return info;
    }
    for (auto const& info : accepted_builds)
    {
        if (info.build == build)
            return info;
    }
    return std::nullopt;
}

} // namespace cm::login
