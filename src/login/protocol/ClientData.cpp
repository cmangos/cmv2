// SPDX-License-Identifier: MIT
#include "login/protocol/ClientData.h"
#include "login/protocol/Builds.h"

namespace cm::login
{

namespace
{
// *** DATA TO FILL *** One row per build and OS, computed from our clients with `version_challenge`.
constexpr std::array<ClientFingerprint, 0> fingerprints{};

// The rows of Cfg_Categories.dbc: ids 1 to these.
constexpr std::uint8_t tbc_categories = 30;
constexpr std::uint8_t wotlk_categories = 37;
constexpr std::uint8_t default_category = 1;
constexpr std::uint16_t first_wotlk_build = 9000;
} // namespace

std::span<const ClientFingerprint> client_fingerprints() noexcept
{
    return fingerprints;
}

std::optional<crypto::Sha1Digest> find_fingerprint(std::uint16_t build, std::string_view os) noexcept
{
    for (auto const& row : client_fingerprints())
    {
        if (row.build == build && row.os == os)
            return row.digest;
    }
    return std::nullopt;
}

std::uint8_t realm_category(std::uint16_t build, std::uint8_t timezone) noexcept
{
    if (family_of(build) == ClientFamily::classic)
        return default_category;
    auto const last = build < first_wotlk_build ? tbc_categories : wotlk_categories;
    return timezone == 0 || timezone > last ? default_category : timezone;
}

} // namespace cm::login
