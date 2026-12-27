// SPDX-License-Identifier: MIT
// Who may connect to a supervisor's local link: the children it launched, and nobody else.
//
// At launch, the supervisor issues a one-time token per identity of the child (it travels on the child's stdin,
// valid process.connect_timeout_ms: 30 s by default). The child connects with a key pair of its own and presents the
// token: the token is burnt and the key pinned to that child id and kind, which become the link identity (Peer::id =
// the child's id, Peer::role = its kind's role, Welcome.client_id). After a restart of the supervisor, the keys of the
// children it re-adopts are pinned again from its records. Only loopback addresses are admitted. Thread safe.
#pragma once

#include <cm/link/Authority.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace cm::supervise
{

class ChildAuthority final : public link::Authority
{
public:
    using Clock = link::TokenStore::Clock;

    explicit ChildAuthority(cm::log::Log& log, std::function<Clock::time_point()> now = &Clock::now);

    // A one-time token for one identity of the child about to be launched.
    [[nodiscard]] cm::expected<std::string, link::Error> invite(std::uint64_t child_id, link::ProcessKind kind,
                                                                std::chrono::milliseconds ttl);
    // Trusts a child's key (re-adoption).
    void pin(const link::Fingerprint& key, std::uint64_t child_id, link::ProcessKind kind);
    // Forgets a child: its keys and its unused tokens stop working.
    void forget(std::uint64_t child_id);

    bool admit(const boost::asio::ip::address& from) override;
    std::optional<link::Peer> find(const link::Fingerprint& key) override;
    cm::expected<link::Peer, link::Refusal> enrol(std::string_view token, const link::Fingerprint& key,
                                                  std::string_view name) override;
    void refused(const boost::asio::ip::address& from, link::Refusal reason, std::string_view detail) override;

private:
    struct Identity
    {
        std::uint64_t child_id = 0;
        link::ProcessKind kind = link::ProcessKind::map;
    };

    struct Invitation
    {
        Identity identity;
        Clock::time_point expires;
    };

    static link::Peer peer(const Identity& identity, const link::Fingerprint& key);

    cm::log::Log& m_log;
    std::function<Clock::time_point()> m_now;
    std::mutex m_mutex;
    link::TokenStore m_tokens;
    std::map<link::Sha256, Invitation> m_invitations; // token hash → identity
    std::map<link::Fingerprint, Identity> m_keys;
};

} // namespace cm::supervise
