// SPDX-License-Identifier: MIT
#include "game/client/packets/Death.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

namespace
{

constexpr std::uint8_t a_fall = 2;
constexpr std::uint32_t no_map = 0xFFFFFFFF;
constexpr std::uint8_t create_object = 2;
constexpr std::uint8_t type_corpse = 7;

void write_xyz(bytes::Writer& w, WorldPlace const& at)
{
    w.f32(at.x);
    w.f32(at.y);
    w.f32(at.z);
}

} // namespace

std::vector<std::uint8_t> write_fall_damage(std::uint64_t guid, std::uint32_t damage)
{
    bytes::Writer w{21};
    w.u64(guid);
    w.u8(a_fall);
    w.u32(damage);
    w.u32(0);
    w.u32(0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_stop_mirror_timer(std::uint32_t which)
{
    bytes::Writer w{4};
    w.u32(which);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_reclaim_delay(std::uint32_t ms)
{
    bytes::Writer w{4};
    w.u32(ms);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_release_place(std::optional<WorldPlace> const& graveyard)
{
    bytes::Writer w{16};
    w.u32(graveyard ? graveyard->map : no_map);
    write_xyz(w, graveyard.value_or(WorldPlace{}));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_pre_resurrect(std::uint64_t guid)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, guid);
    return out;
}

std::vector<std::uint8_t> write_corpse_place(std::optional<WorldPlace> const& corpse)
{
    bytes::Writer w{25};
    w.u8(corpse ? 1 : 0);
    if (corpse)
    {
        w.u32(corpse->map);
        write_xyz(w, *corpse);
        w.u32(corpse->map);
        if (since(Expansion::wotlk))
            w.u32(0);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_resurrect_request(ResurrectOffer const& offer)
{
    bytes::Writer w{32};
    w.u64(offer.from);
    w.u32(static_cast<std::uint32_t>(offer.name.size() + 1));
    for (auto const c : offer.name)
        w.u8(static_cast<std::uint8_t>(c));
    w.u8(0);
    w.u8(offer.by_a_healer ? 1 : 0);
    w.u8(offer.after_the_delay ? 1 : 0);
    return std::move(w).take();
}

cm::expected<ResurrectAnswer, std::string> read_resurrect_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ResurrectAnswer out;
    out.from = r.u64();
    out.accepted = r.u8() != 0;
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_RESURRECT_RESPONSE: not nine bytes"});
    return out;
}

cm::expected<std::uint64_t, std::string> read_reclaim_corpse(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_RECLAIM_CORPSE: not a GUID"});
    return guid;
}

cm::expected<MoveOrderAck, std::string> read_water_walk_ack(std::span<const std::uint8_t> body)
{
    if (body.size() < 4)
        return cm::unexpected(std::string{"CMSG_MOVE_WATER_WALK_ACK: cut short"});
    return read_move_order_ack(body.first(body.size() - 4));
}

template <link::Expansion E>
void write_create_corpse_block(std::vector<std::uint8_t>& out, std::uint64_t guid, float x, float y, float z, float orientation)
{
    out.push_back(create_object);
    write_packed_guid(out, guid);
    bytes::Writer w{48};
    WorldPlace const at{.map = 0, .x = x, .y = y, .z = z};
    w.u8(type_corpse);
    if constexpr (E >= link::Expansion::wotlk)
    {
        w.u16(0x140);
        w.u8(0); // the packed GUID of what carries it
        write_xyz(w, at);
        write_xyz(w, at);
        w.f32(orientation);
        w.f32(orientation);
    }
    else
    {
        w.u8(E == link::Expansion::classic ? 0x50 : 0x58);
        write_xyz(w, at);
        w.f32(orientation);
        if constexpr (E == link::Expansion::classic)
            w.u32(1);
        else
            w.u64(guid);
    }
    auto const all = w.view();
    out.insert(out.end(), all.begin(), all.end());
}

template void write_create_corpse_block<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t, float, float, float, float);
template void write_create_corpse_block<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t, float, float, float, float);
template void write_create_corpse_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t, float, float, float, float);

// --- The tests ---

cm::expected<std::optional<WorldPlace>, std::string> read_corpse_place(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    std::optional<WorldPlace> out;
    if (r.u8() != 0)
    {
        auto& at = out.emplace();
        at.map = r.u32();
        at.x = r.f32();
        at.y = r.f32();
        at.z = r.f32();
        r.u32();
        if (since(Expansion::wotlk))
            r.u32();
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"MSG_CORPSE_QUERY: cut short, or too long"});
    return out;
}

std::vector<std::uint8_t> write_resurrect_response(ResurrectAnswer const& answer)
{
    bytes::Writer w{9};
    w.u64(answer.from);
    w.u8(answer.accepted ? 1 : 0);
    return std::move(w).take();
}

} // namespace cm::client
