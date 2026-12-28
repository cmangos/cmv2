// SPDX-License-Identifier: MIT
#include "login/protocol/SessionProof.h"

#include "login/protocol/Builds.h"

#include <cm/crypto/Sha1.h>

#include <algorithm>
#include <format>

namespace cm::login
{

namespace
{

std::array<std::uint8_t, 4> le32(std::uint32_t value) noexcept
{
    return {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8),
        static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 24)};
}

std::optional<crypto::Sha1Digest> digest_of(std::string_view account, crypto::srp6::SessionKey const& key,
    std::span<const std::uint8_t> client_seed, std::span<const std::uint8_t> server_seed)
{
    constexpr std::array<std::uint8_t, 4> zero{};
    crypto::Sha1 sha;
    sha.update(account).update(zero).update(client_seed).update(server_seed).update(key);
    auto digest = sha.finish();
    if (!digest)
        return std::nullopt;
    return *digest;
}

} // namespace

std::optional<std::string> client_family_of(std::uint16_t build)
{
    auto const info = find_accepted_build(build);
    if (!info)
        return std::nullopt;
    std::string_view const game = info->major == 1   ? "classic"
                                  : info->major == 2 ? "tbc"
                                  : info->major == 3 ? "wotlk"
                                                     : "client";
    return std::format("{}-{}.{}.{}", game, info->major, info->minor, info->bugfix);
}

bool knows_family(std::string_view family) noexcept
{
    return family.starts_with("classic-") || family.starts_with("tbc-") || family.starts_with("wotlk-");
}

bool check_session_proof(std::string_view family, std::string_view account, crypto::srp6::SessionKey const& key,
    std::span<const std::uint8_t> proof)
{
    if (!knows_family(family) || proof.size() != session_proof_size)
        return false;
    auto const expected = digest_of(account, key, proof.subspan(0, 4), proof.subspan(4, 4));
    return expected && std::ranges::equal(*expected, proof.subspan(8, crypto::sha1_size));
}

std::vector<std::uint8_t> make_session_proof(std::string_view account, crypto::srp6::SessionKey const& key,
    std::uint32_t client_seed, std::uint32_t server_seed)
{
    auto const client = le32(client_seed);
    auto const server = le32(server_seed);
    std::vector<std::uint8_t> out(client.begin(), client.end());
    out.insert(out.end(), server.begin(), server.end());
    if (auto const digest = digest_of(account, key, client, server))
        out.insert(out.end(), digest->begin(), digest->end());
    return out;
}

} // namespace cm::login
