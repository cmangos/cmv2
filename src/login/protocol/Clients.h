// SPDX-License-Identifier: MIT
// The clients an account may use: any, unless it was limited to some of them ("classic", "classic wotlk"...).
#pragma once

#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cm::login
{

class AllowedClients
{
public:
    // Any client, those of a later version of this program included.
    AllowedClients() = default;

    [[nodiscard]] bool any() const noexcept { return m_set == 0; }
    [[nodiscard]] bool allows(link::Expansion client) const noexcept { return any() || (m_set & bit(client)) != 0; }
    // The client of this build; false for a build that is not accepted, unless any client is.
    [[nodiscard]] bool allows_build(std::uint16_t build) const noexcept;

    // "classic tbc", in the order of the expansions; empty: any.
    [[nodiscard]] std::string text() const;
    // The words an administrator writes, between commas or spaces: "classic,wotlk", "vanilla", or "any" alone. Nothing when one
    // is not a client, or when there is none.
    [[nodiscard]] static std::optional<AllowedClients> parse(std::string_view words);
    // As text() gave it. A word that is not known (written by hand, or by a later version) allows no client: never more than
    // what was meant.
    [[nodiscard]] static AllowedClients stored(std::string_view text);

    [[nodiscard]] bool operator==(AllowedClients const&) const = default;

private:
    static constexpr std::uint8_t unknown = 0x80;
    [[nodiscard]] static constexpr std::uint8_t bit(link::Expansion client) noexcept
    {
        return static_cast<std::uint8_t>(1U << static_cast<unsigned>(client));
    }
    static_assert(link::expansion_count < 8);

    std::uint8_t m_set = 0; // 0: any
};

} // namespace cm::login
