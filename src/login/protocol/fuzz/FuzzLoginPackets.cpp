// SPDX-License-Identifier: MIT
// Every packet decoder of the login protocol, and the realm list encoder, on any bytes. Nothing may crash or read
// out of bounds, a frame size never exceeds the data, and an encoded realm list always describes its own size.
#include "login/protocol/Protocol.h"
#include "login/protocol/RealmList.h"

#include <cm/bytes/Reader.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace cm::login;

namespace
{

class FuzzRealms final : public RealmSource
{
public:
    explicit FuzzRealms(std::vector<RealmEntry> realms) : m_realms(std::move(realms)) {}
    [[nodiscard]] std::vector<RealmEntry> realms() const override { return m_realms; }
    [[nodiscard]] std::uint8_t character_count(std::uint32_t, std::uint32_t realm_id) const override
    {
        return static_cast<std::uint8_t>(realm_id * 7);
    }

private:
    std::vector<RealmEntry> m_realms;
};

void check_frame(cm::expected<std::size_t, ParseError> const& size, std::size_t available)
{
    if (size && *size > available)
        __builtin_trap();
}

// Returns how many decoders accepted the data (keeps every result used).
std::size_t fuzz_decoders(std::span<const std::uint8_t> data)
{
    std::size_t accepted = 0;
    auto const challenge_size = challenge_frame_size(data);
    check_frame(challenge_size, data.size());
    if (challenge_size && *challenge_size > 0)
        accepted += parse_challenge(data.first(*challenge_size)).has_value() ? 1 : 0;
    accepted += parse_challenge(data).has_value() ? 1 : 0;

    for (auto const family : {ClientFamily::classic, ClientFamily::modern})
    {
        auto const proof_size = logon_proof_frame_size(data, family);
        check_frame(proof_size, data.size());
        if (proof_size && *proof_size > 0)
        {
            auto const proof = parse_logon_proof(data.first(*proof_size), family);
            // A frame the sizer accepted with the right command must decode.
            if (!proof && proof.error() == ParseError::malformed)
                __builtin_trap();
        }
        accepted += parse_logon_proof(data, family).has_value() ? 1 : 0;
    }
    accepted += parse_reconnect_proof(data).has_value() ? 1 : 0;
    accepted += parse_realm_list_request(data).has_value() ? 1 : 0;
    return accepted;
}

void fuzz_realm_list(std::span<const std::uint8_t> data)
{
    cm::bytes::Reader r{data};
    std::vector<RealmEntry> realms;
    auto const count = static_cast<unsigned>(r.u8() % 8);
    for (unsigned i = 0; i < count && r.ok(); ++i)
    {
        RealmEntry realm;
        realm.id = r.u8();
        realm.name = std::string{r.string_u8(64)};
        realm.address = std::string{r.string_u8(32)};
        realm.icon = r.u8();
        realm.flags = r.u8();
        realm.timezone = r.u8();
        realm.allowed_security = r.u8() % 5;
        realm.population = r.f32();
        realm.online = (r.u8() & 1) != 0;
        auto const builds = static_cast<unsigned>(r.u8() % 4);
        for (unsigned b = 0; b < builds; ++b)
            realm.builds.push_back(r.u16());
        realms.push_back(std::move(realm));
    }
    RealmListViewer viewer;
    viewer.account_id = r.u8();
    viewer.gm_level = r.u8() % 5;
    viewer.build = r.u16();

    FuzzRealms const source{std::move(realms)};
    auto const packet = encode_realm_list(source, viewer);
    if (packet.size() < 3 || packet[0] != 0x10)
        __builtin_trap();
    auto const declared = static_cast<std::size_t>(packet[1] | (packet[2] << 8));
    if (declared != packet.size() - 3)
        __builtin_trap();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::span<const std::uint8_t> const input{data, size};
    auto const accepted = fuzz_decoders(input);
    fuzz_realm_list(input);
    if (accepted > 6)
        __builtin_trap(); // there are only 6 decoders
    return 0;
}
