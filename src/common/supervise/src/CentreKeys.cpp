// SPDX-License-Identifier: MIT
#include <cm/supervise/CentreKeys.h>

#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>

#include <format>
#include <system_error>
#include <utility>

namespace cm::supervise
{

namespace
{

constexpr std::size_t max_key_file = std::size_t{16} << 10U;

} // namespace

std::string_view key_file_name(CentreKey key) noexcept
{
    switch (key)
    {
    case CentreKey::centre: return "centre.key";
    case CentreKey::supervisor: return "supervisor.key";
    case CentreKey::login: return "login.key";
    case CentreKey::store: return "store.key";
    case CentreKey::social: return "social.key";
    case CentreKey::web: return "web.key";
    case CentreKey::relay: return "relay.key";
    case CentreKey::map: return "map.key";
    }
    return "unknown.key";
}

std::filesystem::path keys_dir(std::filesystem::path const& data_dir)
{
    return data_dir / "keys";
}

std::filesystem::path key_path(std::filesystem::path const& data_dir, CentreKey key)
{
    return keys_dir(data_dir) / key_file_name(key);
}

std::optional<CentreKey> client_key_of(link::ProcessKind kind) noexcept
{
    switch (kind)
    {
    case link::ProcessKind::login: return CentreKey::login;
    case link::ProcessKind::store: return CentreKey::store;
    case link::ProcessKind::social: return CentreKey::social;
    case link::ProcessKind::web: return CentreKey::web;
    case link::ProcessKind::relay: return CentreKey::relay;
    case link::ProcessKind::map: return CentreKey::map;
    }
    return std::nullopt;
}

cm::expected<void, std::string> make_keys_dir(std::filesystem::path const& data_dir)
{
    return cm::paths::make_private_dir(keys_dir(data_dir));
}

cm::expected<LoadedKey, std::string> load_key(std::filesystem::path const& file, bool create)
{
    auto const shown = cm::paths::to_utf8(file);
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        std::error_code error;
        if (std::filesystem::exists(file, error))
        {
            auto const pem = cm::paths::read_private(file, max_key_file);
            if (!pem)
                return cm::unexpected(pem.error());
            auto key = link::KeyPair::from_pem(*pem);
            if (!key)
                return cm::unexpected(
                    std::format("{} is not an Ed25519 private key ({}); it is left as it is", shown, key.error().message));
            return LoadedKey{std::move(*key), false};
        }
        if (error)
            return cm::unexpected(std::format("cannot look at {}: {}", shown, error.message()));
        if (!create)
            return cm::unexpected(shown + " is missing");
        auto key = link::KeyPair::generate();
        if (!key)
            return cm::unexpected("cannot make a key pair: " + key.error().message);
        auto const pem = key->private_pem();
        if (!pem)
            return cm::unexpected("cannot write the key pair: " + pem.error().message);
        auto const written = cm::paths::create_private(file, *pem);
        if (!written)
            return cm::unexpected(written.error());
        if (*written)
            return LoadedKey{std::move(*key), true};
        // Another program made it first: read theirs.
    }
    return cm::unexpected("cannot read or make " + shown);
}

} // namespace cm::supervise
