// SPDX-License-Identifier: MIT
#include "web/server/Sessions.h"

#include <cm/link/Keys.h>

#include <algorithm>

namespace cm::web
{

bool Sessions::is_over(Session const& session, std::int64_t now) noexcept
{
    return now - session.used_at >= idle_limit || now - session.opened_at >= longest;
}

template <class F>
void Sessions::end_if(F is_ended)
{
    for (auto at = m_sessions.begin(); at != m_sessions.end();)
    {
        if (!is_ended(at->second.session))
        {
            ++at;
            continue;
        }
        auto const key = at->first;
        at = m_sessions.erase(at);
        if (m_listener.on_end)
            m_listener.on_end(key);
    }
}

void Sessions::load(std::vector<Session> const& kept, std::int64_t now)
{
    for (auto const& one : kept)
        m_sessions[one.key] = {one, one.used_at};
    close_those_over(now);
}

cm::expected<Sessions::New, crypto::CryptoError> Sessions::open(std::int64_t account, crypto::RandomSource& random, std::int64_t now)
{
    auto const secret = crypto::random_array<32>(random);
    if (!secret)
        return cm::unexpected(secret.error());
    std::vector<Session> theirs;
    for (auto const& [key, one] : m_sessions)
        if (one.session.account == account)
            theirs.push_back(one.session);
    if (theirs.size() >= per_account)
        close(std::ranges::min_element(theirs, {}, &Session::opened_at)->key);

    New out;
    constexpr std::string_view digits = "0123456789abcdef";
    for (auto const byte : *secret)
    {
        out.token += digits[byte >> 4U];
        out.token += digits[byte & 0x0FU];
    }
    out.key = link::sha256(out.token);
    Session const session{out.key, account, now, now};
    m_sessions[out.key] = {session, now};
    if (m_listener.on_put)
        m_listener.on_put(session);
    return out;
}

std::optional<Session> Sessions::find(std::string_view token, std::int64_t now)
{
    if (token.size() != 64)
        return std::nullopt;
    auto const found = m_sessions.find(link::sha256(token));
    if (found == m_sessions.end())
        return std::nullopt;
    auto& [session, saved_at] = found->second;
    if (is_over(session, now))
    {
        close(Key{found->first});
        return std::nullopt;
    }
    session.used_at = now;
    if (now - saved_at >= saved_every)
    {
        saved_at = now;
        if (m_listener.on_put)
            m_listener.on_put(session);
    }
    return session;
}

std::optional<Session> Sessions::peek(std::string_view token, std::int64_t now) const
{
    if (token.size() != 64)
        return std::nullopt;
    auto const found = m_sessions.find(link::sha256(token));
    if (found == m_sessions.end() || is_over(found->second.session, now))
        return std::nullopt;
    return found->second.session;
}

bool Sessions::is_open(Key const& key, std::int64_t now) const
{
    auto const found = m_sessions.find(key);
    return found != m_sessions.end() && !is_over(found->second.session, now);
}

void Sessions::close(Key const& key)
{
    if (m_sessions.erase(key) != 0 && m_listener.on_end)
        m_listener.on_end(key);
}

void Sessions::close_account(std::int64_t account)
{
    end_if([account](Session const& one) { return one.account == account; });
}

void Sessions::close_those_over(std::int64_t now)
{
    end_if([now](Session const& one) { return is_over(one, now); });
}

} // namespace cm::web
