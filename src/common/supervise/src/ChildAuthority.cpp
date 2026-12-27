// SPDX-License-Identifier: MIT
#include <cm/supervise/ChildAuthority.h>

#include <iterator>

namespace cm::supervise
{

ChildAuthority::ChildAuthority(cm::log::Log& log, std::function<Clock::time_point()> now)
    : m_log(log), m_now(std::move(now))
{
}

link::Peer ChildAuthority::peer(const Identity& identity, const link::Fingerprint& key)
{
    link::Peer peer;
    peer.id = identity.child_id;
    peer.role = link::peer_role(identity.kind);
    peer.name = std::string{link::to_string(identity.kind)} + " " + std::to_string(identity.child_id);
    peer.key = key;
    return peer;
}

cm::expected<std::string, link::Error> ChildAuthority::invite(std::uint64_t child_id, link::ProcessKind kind,
                                                              std::chrono::milliseconds ttl)
{
    std::lock_guard const lock{m_mutex};
    auto const now = m_now();
    m_tokens.purge(now);
    std::erase_if(m_invitations, [&](auto const& entry) { return entry.second.expires <= now; });
    auto const expires = now + ttl;
    auto token = m_tokens.issue(link::peer_role(kind), expires);
    if (!token)
        return token;
    m_invitations[link::hash_token(*token)] = Invitation{{child_id, kind}, expires};
    return token;
}

void ChildAuthority::pin(const link::Fingerprint& key, std::uint64_t child_id, link::ProcessKind kind)
{
    std::lock_guard const lock{m_mutex};
    m_keys[key] = Identity{child_id, kind};
}

void ChildAuthority::forget(std::uint64_t child_id)
{
    std::lock_guard const lock{m_mutex};
    std::erase_if(m_keys, [&](auto const& entry) { return entry.second.child_id == child_id; });
    std::erase_if(m_invitations, [&](auto const& entry) { return entry.second.identity.child_id == child_id; });
}

bool ChildAuthority::admit(const boost::asio::ip::address& from)
{
    return from.is_loopback();
}

std::optional<link::Peer> ChildAuthority::find(const link::Fingerprint& key)
{
    std::lock_guard const lock{m_mutex};
    auto const it = m_keys.find(key);
    if (it == m_keys.end())
        return std::nullopt;
    return peer(it->second, key);
}

cm::expected<link::Peer, link::Refusal> ChildAuthority::enrol(std::string_view token, const link::Fingerprint& key,
                                                              std::string_view)
{
    std::lock_guard const lock{m_mutex};
    auto const role = m_tokens.redeem(token, m_now());
    if (!role)
        return cm::unexpected(role.error());
    auto const it = m_invitations.find(link::hash_token(token));
    if (it == m_invitations.end() || *role != link::peer_role(it->second.identity.kind))
        return cm::unexpected(link::Refusal::unknown_token); // the child was forgotten since
    auto const identity = it->second.identity;
    m_invitations.erase(it);
    m_keys[key] = identity;
    return peer(identity, key);
}

void ChildAuthority::refused(const boost::asio::ip::address& from, link::Refusal reason, std::string_view detail)
{
    m_log.print(reason == link::Refusal::version_mismatch ? cm::log::Level::error : cm::log::Level::warning,
                "supervision link: connection from {} refused: {}{}{}", from.to_string(), link::to_string(reason),
                detail.empty() ? "" : ": ", detail);
}

} // namespace cm::supervise
