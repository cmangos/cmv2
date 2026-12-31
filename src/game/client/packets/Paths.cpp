// SPDX-License-Identifier: MIT
#include "game/client/packets/Paths.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <cmath>

namespace cm::client
{

namespace
{

constexpr std::uint8_t goes = 0;
constexpr std::uint8_t stops = 1;
constexpr std::uint8_t goes_and_turns = 4;
constexpr float quarter = 0.25F;

std::uint32_t running() noexcept
{
    return since(Expansion::wotlk) ? 0x1000U : 0x100U;
}

PathPoint base_of(PathPoint const& from, PathPoint const& to) noexcept
{
    if (before(Expansion::tbc))
        return to;
    return {.x = (from.x + to.x) / 2, .y = (from.y + to.y) / 2, .z = (from.z + to.z) / 2};
}

std::uint32_t packed(float lacks, unsigned bits) noexcept
{
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(lacks / quarter))) & ((1U << bits) - 1U);
}
float unpacked(std::uint32_t word, unsigned from, unsigned bits) noexcept
{
    auto const value = static_cast<std::int32_t>(word << (32U - from - bits)) >> (32U - bits);
    return static_cast<float>(value) * quarter;
}

void put_point(bytes::Writer& w, PathPoint const& p)
{
    w.f32(p.x);
    w.f32(p.y);
    w.f32(p.z);
}
PathPoint take_point(bytes::Reader& r)
{
    PathPoint p;
    p.x = r.f32();
    p.y = r.f32();
    p.z = r.f32();
    return p;
}

} // namespace

std::vector<std::uint8_t> write_unit_move(UnitMove const& move)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, move.guid);
    bytes::Writer w{48 + (4 * move.points.size())};
    if (since(Expansion::wotlk))
        w.u8(0);
    put_point(w, move.from);
    w.u32(move.id);
    if (move.points.empty())
        w.u8(stops);
    else
    {
        w.u8(move.turned ? goes_and_turns : goes);
        if (move.turned)
            w.f32(*move.turned);
        w.u32(running());
        w.u32(move.ms);
        w.u32(static_cast<std::uint32_t>(move.points.size()));
        auto const& end = move.points.back();
        put_point(w, end);
        auto const base = base_of(move.from, end);
        for (std::size_t i = 0; i + 1 < move.points.size(); ++i)
        {
            auto const& p = move.points.at(i);
            w.u32(packed(base.x - p.x, 11) | packed(base.y - p.y, 11) << 11U | packed(base.z - p.z, 10) << 22U);
        }
    }
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
    return out;
}

std::vector<std::uint8_t> write_client_control(std::uint64_t guid, bool allowed)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, guid);
    out.push_back(allowed ? 1 : 0);
    return out;
}

cm::expected<UnitMove, std::string> read_unit_move(std::span<const std::uint8_t> body)
{
    constexpr std::uint32_t most = 1000;
    bytes::Reader r{body};
    UnitMove out;
    out.guid = read_packed_guid(r);
    if (since(Expansion::wotlk))
        r.u8();
    out.from = take_point(r);
    out.id = r.u32();
    auto const kind = r.u8();
    if (kind == goes_and_turns)
        out.turned = r.f32();
    if (kind != stops)
    {
        auto const flags = r.u32();
        out.ms = r.u32();
        auto const count = r.u32();
        if (!r.ok() || flags != running() || count == 0 || count > most || (kind != goes && kind != goes_and_turns))
            return cm::unexpected(std::string{"SMSG_MONSTER_MOVE: not one of ours"});
        auto const end = take_point(r);
        auto const base = base_of(out.from, end);
        for (std::uint32_t i = 0; i + 1 < count; ++i)
        {
            auto const word = r.u32();
            out.points.push_back({.x = base.x - unpacked(word, 0, 11), .y = base.y - unpacked(word, 11, 11), .z = base.z - unpacked(word, 22, 10)});
        }
        out.points.push_back(end);
    }
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_MONSTER_MOVE: not its size"});
    return out;
}

} // namespace cm::client
