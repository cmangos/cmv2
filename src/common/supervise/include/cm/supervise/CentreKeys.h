// SPDX-License-Identifier: MIT
// The keys of the centre on disk: private files (cm/paths/Private.h, PKCS#8 PEM) in <data>/keys/.
//
//   centre.key      the centre's server key: the login service, the store and the social service listen with it; the game side
//                   pins its one fingerprint
//   login.key, store.key, social.key, web.key, relay.key, map.key   the client key of each, for the links it opens to the others and to the supervisor
//   supervisor.key  the supervisor's, on its supervision link (loopback): its services pin it from their launch block, so it
//                   must survive a restart of the supervisor (the services reconnect to the new one)
//
// The supervisor makes every missing one before it launches a service, and writes their fingerprints in each launch block
// (ServiceRuntime.h). A service run alone makes its own two (centre.key and its client key) when they are missing, and reads the
// fingerprints of the others from their files when they are there.
//
// Making a file never replaces one: of two programs making the same key at once, both end with the first one written.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Supervision.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cm::supervise
{

enum class CentreKey : std::uint8_t
{
    centre,     // the centre's server key
    supervisor, // the supervision link
    login,      // client keys
    store,
    social,
    web,
    relay,
    map,
};

// "centre.key", "supervisor.key", "login.key"...
[[nodiscard]] std::string_view key_file_name(CentreKey key) noexcept;
// <data_dir>/keys
[[nodiscard]] std::filesystem::path keys_dir(std::filesystem::path const& data_dir);
// <data_dir>/keys/<file>
[[nodiscard]] std::filesystem::path key_path(std::filesystem::path const& data_dir, CentreKey key);
// The client key of a service of the centre (login, store, social, web, relay, map).
[[nodiscard]] std::optional<CentreKey> client_key_of(link::ProcessKind kind) noexcept;

// Creates <data_dir>/keys, private, if it is missing.
[[nodiscard]] cm::expected<void, std::string> make_keys_dir(std::filesystem::path const& data_dir);

struct LoadedKey
{
    link::KeyPair key;
    bool created = false; // made now (it was missing)
};

// Reads a key file; makes it when it is missing (`create`), never replacing one. A file open to other users, or that is not an
// Ed25519 private key, is an error, and is left as it is.
[[nodiscard]] cm::expected<LoadedKey, std::string> load_key(std::filesystem::path const& file, bool create);

} // namespace cm::supervise
