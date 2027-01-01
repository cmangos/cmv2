// SPDX-License-Identifier: MIT
// A game client from its login to its characters: it says what the real ones say, and reads of each answer what they read.
#pragma once

#include "game/client/Version.h"
#include "game/client/crypt/HeaderCrypt.h"
#include "game/client/packets/Addons.h"
#include "game/client/packets/Auth.h"
#include "game/client/packets/CharCreate.h"
#include "game/client/packets/CharEnum.h"
#include "game/client/packets/Compress.h"
#include "game/client/packets/Frame.h"
#include "game/client/packets/Movement.h"
#include "game/client/packets/Ping.h"
#include "game/client/packets/Update.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "login/protocol/SessionProof.h"
#include "login/server/tests/Wire.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace cm::relay::test
{

using namespace std::chrono_literals;
using client::Opcode;
using client::ResponseCode;
using client::VersionOf;
using link::Expansion;
using Bytes = std::vector<std::uint8_t>;

inline constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

[[nodiscard]] inline std::uint16_t build_of(Expansion version)
{
    return std::array<std::uint16_t, 3>{5875, 8606, 12340}.at(static_cast<std::size_t>(version));
}
[[nodiscard]] inline std::int64_t realm_of(Expansion version)
{
    return static_cast<std::int64_t>(version) + 1;
}

inline client::CharCreate maria(std::string name = "Maria")
{
    return {.name = std::move(name), .race = 1, .class_id = 1, .gender = 0, .skin = 1, .face = 0, .hair_style = 0, .hair_colour = 2, .facial_hair = 0, .outfit = 0};
}

// A client of the game: its login, then its realm.
class Player
{
public:
    // Its password is the account's name, or this one.
    Player(Expansion version, std::string const& account, std::uint16_t login_port, std::uint16_t game_port, std::string const& password = {})
        : m_version(version), m_game_port(game_port), m_login_wire(login_port), m_login(build_of(version), account, password.empty() ? account : password),
          m_answers(login::test::tcp_login(m_login_wire, m_login)), m_logged_in(m_answers.in(m_login))
    {
    }

    [[nodiscard]] bool logged_in() const noexcept { return m_logged_in; }
    // How far its login went, for a failure.
    [[nodiscard]] std::string login_said() const
    {
        auto const answer = m_answers.answer();
        return std::format("{}, {}", m_login_wire.connected() ? "connected" : "no connection",
            answer ? std::format("{} {}", m_answers.proof ? "its proof was answered" : "its challenge was answered", static_cast<int>(*answer)) : "no answer");
    }

    [[nodiscard]] std::optional<login::test::ParsedRealmList> realms() { return login::test::realm_list(m_login_wire, m_login); }
    [[nodiscard]] Expansion version() const noexcept { return m_version; }

    // To its realm; the answer.
    struct Entry
    {
        std::optional<ResponseCode> code; // nothing: closed without a word
        std::uint8_t expansion = 0;
        std::uint32_t seed = 0;
        std::size_t addons = 0;
    };
    struct How
    {
        bool encrypted = true;           // how it reads the answer: as one that logged in
        bool wrong_proof = false;
        std::uint32_t client_seed = 77;
        std::uint32_t build = 0; // another one than its own
        std::chrono::milliseconds wait = 30s;
    };
    Entry enter(How const& how) { return enter(how, m_game_port); }
    Entry enter() { return enter(How{}, m_game_port); }
    Entry enter(How const& how, std::uint16_t port)
    {
        VersionOf const scope{m_version};
        Entry out;
        m_crypt.reset();
        m_decoder.emplace(client::Sender::server, std::size_t{1} << 20U);
        m_wire = std::make_unique<login::test::Wire>(port);
        if (!m_wire->connected())
            return out;
        auto const hello = packet(5s);
        if (!hello || !named(*hello, Opcode::SMSG_AUTH_CHALLENGE) || hello->body.size() < 4)
            return out;
        // What this client reads of it, whatever follows.
        auto const word = [&](std::size_t at) {
            return std::uint32_t{hello->body.at(at)} | std::uint32_t{hello->body.at(at + 1)} << 8U | std::uint32_t{hello->body.at(at + 2)} << 16U |
                   std::uint32_t{hello->body.at(at + 3)} << 24U;
        };
        out.seed = word(m_version == Expansion::wotlk ? 4 : 0);
        challenge_size = hello->body.size();
        client::AuthSession session;
        session.build = how.build != 0 ? how.build : build_of(m_version);
        session.account = m_login.account();
        session.client_seed = how.client_seed;
        auto const proof = login::make_session_proof(session.account, m_login.session_key(), session.client_seed, out.seed);
        std::copy(proof.begin() + 8, proof.end(), session.digest.begin());
        if (how.wrong_proof)
            session.digest[3] ^= 1;
        std::vector<client::AddonEntry> const addons{{"Blizzard_AuctionUI", 1, 0x4C1C776D, 0}, {"Blizzard_RaidUI", 0, 0, 0}};
        session.addons = client::write_addon_block(addons).value();
        last_session = client::client_packet(Opcode::CMSG_AUTH_SESSION, client::write(session), nullptr).value();
        m_wire->send(last_session);
        if (how.encrypted)
        {
            m_crypt = std::make_unique<client::HeaderCrypt>(client::HeaderCrypt::make(m_login.session_key(), client::CryptSide::client).value());
            m_decoder->set_crypt(&*m_crypt);
        }
        while (auto const next = packet(how.wait))
        {
            if (named(*next, Opcode::SMSG_ADDON_INFO))
                out.addons = client::read_addon_info(next->body).value().size();
            if (!named(*next, Opcode::SMSG_AUTH_RESPONSE))
                continue;
            auto const answer = client::read_auth_response(next->body);
            if (!answer) // Boost.Test is for one thread, and several players may enter at once
                throw std::runtime_error(answer.error());
            out.code = answer->code;
            out.expansion = answer->expansion;
            break;
        }
        return out;
    }

    void send(Opcode opcode, Bytes const& body = {})
    {
        VersionOf const scope{m_version};
        m_wire->send(client::client_packet(opcode, body, m_crypt.get()).value());
    }
    void send_raw(Bytes const& bytes) { m_wire->send(bytes); }
    // The next packet of this kind; the others are passed over.
    [[nodiscard]] std::optional<Bytes> wait_for(Opcode opcode, std::chrono::milliseconds timeout = 40s)
    {
        VersionOf const scope{m_version};
        auto const until = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < until)
        {
            auto next = packet(std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now()));
            if (!next)
                return std::nullopt;
            if (named(*next, opcode))
                return std::move(next->body);
        }
        return std::nullopt;
    }

    // Its characters; nothing when the list failed.
    [[nodiscard]] std::optional<std::vector<client::CharEnumEntry>> list()
    {
        send(Opcode::CMSG_CHAR_ENUM);
        return read_list();
    }
    [[nodiscard]] std::optional<std::vector<client::CharEnumEntry>> read_list()
    {
        auto const body = wait_for(Opcode::SMSG_CHAR_ENUM);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{m_version};
        auto list = client::read_char_enum(*body);
        if (!list)
            return std::nullopt;
        return std::move(*list);
    }
    [[nodiscard]] ResponseCode result(Opcode opcode)
    {
        auto const body = wait_for(opcode);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{m_version};
        return client::read_char_result(*body).value();
    }
    ResponseCode create(client::CharCreate const& wanted)
    {
        send(Opcode::CMSG_CHAR_CREATE, client::write(wanted));
        return result(Opcode::SMSG_CHAR_CREATE);
    }
    ResponseCode remove(std::uint64_t guid)
    {
        send(Opcode::CMSG_CHAR_DELETE, client::write_char_delete(guid));
        return result(Opcode::SMSG_CHAR_DELETE);
    }
    client::CharRenamed rename(std::uint64_t guid, std::string const& name)
    {
        send(Opcode::CMSG_CHAR_RENAME, client::write(client::CharRename{guid, name}));
        return read_renamed();
    }
    client::CharRenamed read_renamed()
    {
        auto const body = wait_for(Opcode::SMSG_CHAR_RENAME);
        BOOST_REQUIRE(body.has_value());
        VersionOf const scope{m_version};
        return client::read_char_renamed(*body).value();
    }
    // Why it does not enter the world.
    std::uint8_t play(std::uint64_t guid)
    {
        send(Opcode::CMSG_PLAYER_LOGIN, client::write_char_delete(guid)); // one GUID
        auto const body = wait_for(Opcode::SMSG_CHARACTER_LOGIN_FAILED);
        BOOST_REQUIRE((body && body->size() == 1));
        return body->front();
    }
    // --- In the world ---

    struct Where
    {
        float x = -8949.95F; // where the humans begin
        float y = -132.493F;
        float z = 83.5312F;
    };
    // Asks to enter; its own creation, as it is told of it. Nothing: it did not come in.
    std::optional<client::CreatedObject> enter_world(std::uint64_t guid, std::chrono::milliseconds timeout = 40s)
    {
        send(Opcode::CMSG_PLAYER_LOGIN, client::write_player_login(guid));
        return arrival(timeout);
    }
    std::set<std::uint64_t> came_along; // those that came with its own creation: its items, who was there already
    std::optional<client::CreatedObject> arrival(std::chrono::milliseconds timeout = 40s)
    {
        auto const body = wait_for(Opcode::SMSG_UPDATE_OBJECT, timeout);
        if (!body)
            return std::nullopt;
        VersionOf const scope{m_version};
        came_along.clear();
        if (auto const all = client::read_create_objects(*body))
            for (auto const& one : *all)
                if ((one.flags & 1) == 0)
                    came_along.insert(one.guid);
        auto self = client::read_create_active_player(*body);
        return self ? std::optional{std::move(*self)} : std::nullopt;
    }
    // `ms`: its own clock.
    void move(std::uint64_t guid, Where const& to, std::uint32_t ms, Opcode opcode = Opcode::MSG_MOVE_HEARTBEAT, std::uint32_t flags = 0)
    {
        VersionOf const scope{m_version};
        client::MovementInfo info;
        info.flags = flags;
        info.time = ms;
        info.x = to.x;
        info.y = to.y;
        info.z = to.z;
        send(opcode, client::write_movement(info, guid));
    }
    // What it said before is done, once this is answered.
    [[nodiscard]] bool heard(std::chrono::milliseconds timeout = 40s)
    {
        send(Opcode::CMSG_QUERY_TIME);
        return wait_for(Opcode::SMSG_QUERY_TIME_RESPONSE, timeout).has_value();
    }
    // To its characters again, whoever wanted it.
    [[nodiscard]] bool comes_out(std::chrono::milliseconds timeout = 40s) { return wait_for(Opcode::SMSG_LOGOUT_COMPLETE, timeout).has_value(); }

    [[nodiscard]] bool is_closed(std::chrono::milliseconds timeout = 20s) { return m_wire->wait_closed(timeout); }
    [[nodiscard]] bool connected() const { return m_wire && m_wire->connected(); }
    void leave() { m_wire.reset(); }

    std::size_t challenge_size = 0;
    Bytes last_session; // CMSG_AUTH_SESSION as it was sent

    // Whatever comes next.
    [[nodiscard]] std::optional<client::Packet> next(std::chrono::milliseconds timeout) { return packet(timeout); }

private:
    static bool named(client::Packet const& packet, Opcode opcode) { return packet.opcode == client::wire(opcode); }
    // As the real ones: a compressed update is read as the plain one. Each of the official servers' size, or it fails.
    client::Packet inflated(client::Packet packet)
    {
        VersionOf const scope{m_version};
        if (named(packet, Opcode::SMSG_UPDATE_OBJECT) && client::goes_compressed(Opcode::SMSG_UPDATE_OBJECT, packet.body.size()))
            throw std::runtime_error("a large update that is not compressed");
        if (!named(packet, Opcode::SMSG_COMPRESSED_UPDATE_OBJECT))
            return packet;
        auto plain = client::read_compressed_update(packet.body, std::size_t{1} << 20U);
        if (!plain || !client::goes_compressed(Opcode::SMSG_UPDATE_OBJECT, plain->size()))
            throw std::runtime_error(plain ? "a small update that is compressed" : plain.error());
        return {.opcode = client::wire(Opcode::SMSG_UPDATE_OBJECT).value(), .body = std::move(*plain)};
    }
    std::optional<client::Packet> packet(std::chrono::milliseconds timeout)
    {
        auto const until = std::chrono::steady_clock::now() + timeout;
        for (;;)
        {
            auto next = m_decoder->next();
            if (!next)
                throw std::runtime_error(next.error());
            if (*next)
                return inflated(std::move(**next));
            auto const left = std::chrono::duration_cast<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            if (left <= 0ms)
                return std::nullopt;
            auto const bytes = m_wire->read_until([](auto const came) { return !came.empty(); }, left);
            if (bytes.empty())
                return std::nullopt;
            m_decoder->feed(bytes);
        }
    }

    Expansion m_version;
    std::uint16_t m_game_port;
    login::test::Wire m_login_wire;
    login::test::TestClient m_login;
    login::test::TcpLogin m_answers;
    bool m_logged_in = false;
    std::unique_ptr<login::test::Wire> m_wire;
    std::unique_ptr<client::HeaderCrypt> m_crypt; // where the decoder finds it, wherever this goes
    std::optional<client::Decoder> m_decoder;
};

} // namespace cm::relay::test
