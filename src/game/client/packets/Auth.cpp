// SPDX-License-Identifier: MIT
#include "game/client/packets/Auth.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

std::string why(bytes::Reader const& reader, std::string_view what)
{
    return std::string{what} + (reader.error() == bytes::ReadError::too_long ? ": a field too long" : ": too short");
}

} // namespace

std::vector<std::uint8_t> write(AuthChallenge const& challenge)
{
    bytes::Writer w{40};
    if (since(Expansion::wotlk))
        w.u32(1); // the zero bits of its proof of work
    w.u32(challenge.server_seed);
    if (since(Expansion::wotlk))
        w.bytes(challenge.seeds);
    return std::move(w).take();
}

cm::expected<AuthChallenge, std::string> read_auth_challenge(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    AuthChallenge challenge;
    if (since(Expansion::wotlk))
        r.skip(4);
    challenge.server_seed = r.u32();
    if (since(Expansion::wotlk))
    {
        auto const seeds = r.bytes(challenge.seeds.size());
        std::copy(seeds.begin(), seeds.end(), challenge.seeds.begin());
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(r.ok() ? std::string{"SMSG_AUTH_CHALLENGE: bytes left"} : why(r, "SMSG_AUTH_CHALLENGE"));
    return challenge;
}

cm::expected<AuthSession, std::string> read_auth_session(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    AuthSession session;
    session.build = r.u32();
    session.login_server = r.u32();
    session.account = std::string{r.cstring(max_account_name)};
    if (since(Expansion::wotlk))
        r.skip(4); // the kind of its login server
    session.client_seed = r.u32();
    if (since(Expansion::wotlk))
        r.skip(4 + 4 + 4 + 8); // region, battlegroup, realm; its proof of work
    auto const digest = r.bytes(session.digest.size());
    if (!r.ok())
        return cm::unexpected(why(r, "CMSG_AUTH_SESSION"));
    std::copy(digest.begin(), digest.end(), session.digest.begin());
    if (r.remaining() > max_addon_block)
        return cm::unexpected(std::string{"CMSG_AUTH_SESSION: an AddOn block above its bound"});
    auto const addons = r.bytes(r.remaining());
    session.addons.assign(addons.begin(), addons.end());
    if (session.account.empty())
        return cm::unexpected(std::string{"CMSG_AUTH_SESSION: no account name"});
    return session;
}

std::vector<std::uint8_t> write(AuthSession const& session)
{
    bytes::Writer w{64 + session.addons.size()};
    w.u32(session.build);
    w.u32(session.login_server);
    w.cstring(session.account);
    if (since(Expansion::wotlk))
        w.u32(0);
    w.u32(session.client_seed);
    if (since(Expansion::wotlk))
    {
        w.u32(0);
        w.u32(0);
        w.u32(0);
        w.u64(0);
    }
    w.bytes(session.digest);
    w.bytes(session.addons);
    return std::move(w).take();
}

std::vector<std::uint8_t> session_proof(AuthSession const& session, std::uint32_t server_seed)
{
    bytes::Writer w{28};
    w.u32(session.client_seed);
    w.u32(server_seed);
    w.bytes(session.digest);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write(AuthResponse const& response)
{
    auto const code = wire(response.code);
    if (!code)
        return cm::unexpected(std::string{to_string(response.code)} + " is not in this version");
    bool const queued = response.code == ResponseCode::AUTH_WAIT_QUEUE;
    bytes::Writer w{16};
    w.u8(*code);
    if (response.full)
    {
        w.u32(0); // billing: time left
        w.u8(0);  // billing: plan flags
        w.u32(0); // billing: time rested
        if (since(Expansion::tbc))
            w.u8(response.expansion);
    }
    if (queued)
    {
        w.u32(response.queue_position);
        if (since(Expansion::wotlk))
            w.u8(0); // no free move to another realm
    }
    return std::move(w).take();
}

cm::expected<AuthResponse, std::string> read_auth_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    AuthResponse response;
    auto const number = r.u8();
    if (!r.ok())
        return cm::unexpected(why(r, "SMSG_AUTH_RESPONSE"));
    auto const code = find_response_code(number);
    if (!code)
        return cm::unexpected("SMSG_AUTH_RESPONSE: an unknown code " + std::to_string(number));
    response.code = *code;
    bool const queued = response.code == ResponseCode::AUTH_WAIT_QUEUE;
    // As the 2.4.3 client reads it: the billing fields when more than the queue's position is left.
    std::size_t const queue_bytes = queued ? (since(Expansion::wotlk) ? 5 : 4) : 0;
    if ((response.code == ResponseCode::AUTH_OK || queued) && r.remaining() > queue_bytes)
    {
        response.full = true;
        r.skip(4 + 1 + 4);
        if (since(Expansion::tbc))
            response.expansion = r.u8();
    }
    if (queued)
    {
        response.queue_position = r.u32();
        if (since(Expansion::wotlk))
            r.skip(1);
    }
    if (!r.ok())
        return cm::unexpected(why(r, "SMSG_AUTH_RESPONSE"));
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_AUTH_RESPONSE: bytes left"});
    return response;
}

} // namespace cm::client
