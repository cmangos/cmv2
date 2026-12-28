// SPDX-License-Identifier: MIT
// For the tests only: one test program plays its cases for every version, each case under the version it sets for
// its scope (or none, to check what reading it unset does). A program never does this: its version is set once, at
// start (cm::client::set_version), and never changes.
#pragma once

#include "game/client/Version.h"

#include <array>
#include <cstdint>
#include <optional>

namespace cm::client::testing
{

inline constexpr std::array all_versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
static_assert(all_versions.size() == link::expansion_count, "a new version is tested too");

class ScopedVersion
{
public:
    explicit ScopedVersion(std::optional<Expansion> expansion) noexcept
        : m_saved(detail::process_version)
    {
        detail::process_version = expansion ? static_cast<std::uint8_t>(*expansion) : detail::no_version;
    }

    ~ScopedVersion()
    {
        detail::process_version = m_saved;
    }

    ScopedVersion(const ScopedVersion&) = delete;
    ScopedVersion& operator=(const ScopedVersion&) = delete;

private:
    std::uint8_t m_saved;
};

} // namespace cm::client::testing
