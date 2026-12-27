// SPDX-License-Identifier: MIT
// The Authority of a centre service that nobody enrols with (the store, the social service): who may open a link to it, and as
// what. One definition for the services (L5):
//
//   - the centre's other services: pinned by their client key at start (the launch block, or their key files);
//   - the game side's processes (relays, maps): from the peer registry the login service pushes (PeerRegistry, 0x0C01), with
//     their process id and their realm. A process may come before the registry that names it: lib/link answers it
//     `unavailable` and it retries (the race of §7), never counted towards a ban. A game key that leaves the registry,
//     or changes process, role or realm, is returned by update(): the service cuts its links (Goodbye{revoked}).
//
// Header only. Thread safe: the listener asks from the connections' strands.
#pragma once

#include <cm/link/Authority.h>
#include <cm/link/msg/StoreCentre.h>

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cm::link
{

// A relay or a map of the registry.
struct RegisteredProcess
{
    std::uint64_t id = 0; // its process id
    PeerRole role = PeerRole::map;
    std::uint8_t realm = 0;
    std::string name;
    Fingerprint key;
};

class PeerAuthority : public Authority
{
public:
    // A service of the centre, known by its client key (`id`: the id the service knows it by on its links).
    void pin_centre(const Fingerprint& key, PeerRole role, std::uint64_t id, std::string name)
    {
        std::lock_guard const lock{m_mutex};
        m_centre[key] = Peer{id, role, std::move(name), key};
    }

    // The registry, whole; an older version than the last one taken is ignored (false). `gone`: the game keys that
    // left it, or whose process, role or realm changed: their links are to be cut.
    bool update(const msg::PeerRegistry& registry, std::vector<Fingerprint>& gone)
    {
        std::lock_guard const lock{m_mutex};
        if (m_received && registry.version < m_version)
            return false;
        std::map<Fingerprint, RegisteredProcess> next;
        for (const auto& peer : registry.peers)
        {
            if (peer.role != PeerRole::map && peer.role != PeerRole::relay)
                continue; // the centre's services are pinned at start; nodes only talk to the login service
            const Fingerprint key{peer.key};
            next[key] = RegisteredProcess{peer.id, peer.role, peer.realm, peer.name, key};
        }
        for (const auto& [key, process] : m_game)
        {
            const auto it = next.find(key);
            if (it == next.end() || it->second.id != process.id || it->second.role != process.role ||
                it->second.realm != process.realm)
                gone.push_back(key);
        }
        m_game = std::move(next);
        m_by_id.clear();
        for (const auto& [key, process] : m_game)
            m_by_id.emplace(process.id, key);
        m_version = registry.version;
        m_received = true;
        return true;
    }

    // A live process by its id (one of its keys: a process with two identities has two entries in the registry).
    [[nodiscard]] std::optional<RegisteredProcess> process(std::uint64_t id) const
    {
        std::lock_guard const lock{m_mutex};
        const auto it = m_by_id.find(id);
        if (it == m_by_id.end())
            return std::nullopt;
        return m_game.at(it->second);
    }

    [[nodiscard]] std::uint64_t version() const
    {
        std::lock_guard const lock{m_mutex};
        return m_version;
    }

    [[nodiscard]] std::size_t size() const
    {
        std::lock_guard const lock{m_mutex};
        return m_game.size();
    }

    // Connections refused (an unknown key, the race with the registry: never a ban).
    [[nodiscard]] std::uint64_t refusals() const
    {
        std::lock_guard const lock{m_mutex};
        return m_refusals;
    }

    std::optional<Peer> find(const Fingerprint& key) override
    {
        std::lock_guard const lock{m_mutex};
        if (const auto it = m_centre.find(key); it != m_centre.end())
            return it->second;
        if (const auto it = m_game.find(key); it != m_game.end())
            return Peer{it->second.id, it->second.role, it->second.name, key};
        return std::nullopt;
    }

    // Nobody enrols here: there is no token.
    cm::expected<Peer, Refusal> enrol(std::string_view, const Fingerprint&, std::string_view) override
    {
        return cm::unexpected(Refusal::unknown_token);
    }

    void refused(const boost::asio::ip::address&, Refusal, std::string_view) override
    {
        std::lock_guard const lock{m_mutex};
        ++m_refusals;
    }

private:
    mutable std::mutex m_mutex;
    std::map<Fingerprint, Peer> m_centre;
    std::map<Fingerprint, RegisteredProcess> m_game;
    std::multimap<std::uint64_t, Fingerprint> m_by_id;
    std::uint64_t m_version = 0;
    bool m_received = false;
    std::uint64_t m_refusals = 0;
};

} // namespace cm::link
