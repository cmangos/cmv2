// SPDX-License-Identifier: MIT
// Who is logged in. The browser holds the token, 256 random bits; here and in the database, only its fingerprint: what is read
// there opens nothing.
#pragma once

#include "web/db/Accounts.h"

#include <cm/bytes/Expected.h>
#include <cm/crypto/Error.h>
#include <cm/crypto/Random.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::web
{

// Dates are Unix seconds.
class Sessions
{
public:
    using Key = std::array<std::uint8_t, 32>;

    static constexpr std::int64_t idle_limit = std::int64_t{12} * 3600; // without a request; a page that only shows the map makes none
    static constexpr std::int64_t longest = std::int64_t{24} * 3600;    // from the login, whatever happens
    static constexpr std::int64_t saved_every = 600;      // its last use, in the database
    static constexpr std::size_t per_account = 16;        // one more, and the oldest ends

    // What the database is told.
    struct Listener
    {
        std::function<void(Session const&)> on_put;
        std::function<void(Key const&)> on_end;
    };
    explicit Sessions(Listener listener = {}) : m_listener(std::move(listener)) {}

    // Those of before the restart: the ones that are not over.
    void load(std::vector<Session> const& kept, std::int64_t now);

    struct New
    {
        std::string token; // 64 hexadecimal digits
        Key key{};
    };
    [[nodiscard]] cm::expected<New, crypto::CryptoError> open(std::int64_t account, crypto::RandomSource& random, std::int64_t now);

    // The session of a token, used now.
    [[nodiscard]] std::optional<Session> find(std::string_view token, std::int64_t now);
    // The same for what the page asks by itself, over and over: it is not somebody at work, and does not make the session last.
    [[nodiscard]] std::optional<Session> peek(std::string_view token, std::int64_t now) const;
    [[nodiscard]] bool is_open(Key const& key, std::int64_t now) const;

    void close(Key const& key);
    void close_account(std::int64_t account);
    void close_those_over(std::int64_t now);
    [[nodiscard]] std::size_t size() const noexcept { return m_sessions.size(); }

private:
    struct Kept
    {
        Session session;
        std::int64_t saved_at = 0; // its last use, as the database has it
    };
    [[nodiscard]] static bool is_over(Session const& session, std::int64_t now) noexcept;
    template <class F>
    void end_if(F is_ended);

    Listener m_listener;
    std::map<Key, Kept> m_sessions;
};

} // namespace cm::web
