// SPDX-License-Identifier: MIT
#include "game/client/packets/Paths.h"

#include "game/client/packets/Update.h"
#include "game/client/packets/Wire.h"

#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace cm::client
{

namespace
{

using link::Expansion;

// Every version has its numbers of the flags of a path; 0: it has not that one.
struct Numbers
{
    std::uint32_t running;
    std::uint32_t flying;
    std::uint32_t falling;
    std::uint32_t cyclic;
    std::uint32_t entering;
    std::uint32_t jumping;
    std::uint32_t keeps_facing;
    std::uint32_t stance;
    std::uint32_t face_point; // these in the block that creates it alone: the move has its own byte
    std::uint32_t face_target;
    std::uint32_t face_angle;
};
constexpr Numbers before_wotlk{.running = 0x100, .flying = 0x200, .falling = 0x2, .cyclic = 0x100000, .entering = 0, .jumping = 0, .keeps_facing = 0,
    .stance = 0, .face_point = 0x10000, .face_target = 0x20000, .face_angle = 0x40000};
constexpr std::array<Numbers, 3> numbers{{before_wotlk, before_wotlk,
    {.running = 0x1000, .flying = 0x2000, .falling = 0x200, .cyclic = 0x80000, .entering = 0x100000, .jumping = 0x800, .keeps_facing = 0x4000,
        .stance = 0x200000, .face_point = 0x8000, .face_target = 0x10000, .face_angle = 0x20000}}};

constexpr std::uint8_t ends_none = 0;
constexpr std::uint8_t ends_here = 1;
constexpr std::uint8_t ends_point = 2;
constexpr std::uint8_t ends_target = 3;
constexpr std::uint8_t ends_angle = 4;
constexpr std::uint8_t by_its_own_will = 0x40;

void write_point(bytes::Writer& w, PathPoint const& p)
{
    w.f32(p.x);
    w.f32(p.y);
    w.f32(p.z);
}

PathPoint read_point(bytes::Reader& r)
{
    PathPoint p;
    p.x = r.f32();
    p.y = r.f32();
    p.z = r.f32();
    return p;
}

// What the points of a path that is not flown are counted from.
PathPoint origin(Expansion expansion, PathPoint const& from, PathPoint const& to) noexcept
{
    if (expansion < Expansion::tbc)
        return to;
    return {(from.x + to.x) * 0.5F, (from.y + to.y) * 0.5F, (from.z + to.z) * 0.5F};
}

constexpr float quarter = 0.25F;

// `away` in quarters of a yard, in this many bits, signed; nothing: too far, or no number.
std::optional<std::uint32_t> packed(float away, unsigned bits) noexcept
{
    auto const most = static_cast<float>(1U << (bits - 1));
    float const steps = std::round(away / quarter);
    if (!(steps >= -most && steps < most))
        return std::nullopt;
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(steps)) & ((1U << bits) - 1);
}

float unpacked(std::uint32_t word, unsigned shift, unsigned bits) noexcept
{
    auto const value = static_cast<std::int32_t>(word << (32 - shift - bits)) >> (32 - bits);
    return static_cast<float>(value) * quarter;
}

std::uint32_t flags_of(Numbers const& n, UnitMove const& move) noexcept
{
    return (move.walks ? 0 : n.running) | (move.flying ? n.flying : 0) | (move.falling ? n.falling : 0) | (move.cyclic ? n.cyclic | n.entering : 0) |
           (move.jump ? n.jumping : 0) | (move.keeps_facing ? n.keeps_facing : 0) | (move.stance ? n.stance : 0);
}

// Takes a flag out: whether it was there. One this version does not have: never.
bool take(std::uint32_t& flags, std::uint32_t bit) noexcept
{
    bool const set = bit != 0 && (flags & bit) == bit;
    if (set)
        flags &= ~bit;
    return set;
}

auto failed(std::string_view what)
{
    return cm::unexpected("SMSG_MONSTER_MOVE: " + std::string{what});
}

void write_facing(bytes::Writer& w, UnitMove const& move)
{
    if (move.turned)
    {
        w.u8(ends_angle);
        w.f32(*move.turned);
    }
    else if (move.faces)
    {
        w.u8(ends_target);
        w.u64(*move.faces);
    }
    else if (move.looks_at)
    {
        w.u8(ends_point);
        write_point(w, *move.looks_at);
    }
    else
        w.u8(ends_none);
}

// The points before the last, when it does not fly.
std::vector<std::uint32_t> between(Expansion expansion, UnitMove const& move)
{
    std::vector<std::uint32_t> out;
    out.reserve(move.points.size());
    auto const base = origin(expansion, move.from, move.points.back());
    for (auto const& p : std::span{move.points}.first(move.points.size() - 1))
    {
        auto const x = packed(base.x - p.x, 11);
        auto const y = packed(base.y - p.y, 11);
        auto const z = packed(base.z - p.z, 10);
        if (x && y && z)
            out.push_back(*x | (*y << 11) | (*z << 22));
    }
    return out;
}

} // namespace

std::vector<std::uint8_t> write_unit_move(UnitMove const& move)
{
    auto const expansion = detail::process_expansion();
    auto const& n = numbers.at(static_cast<std::size_t>(expansion));
    bool const wotlk = since(Expansion::wotlk);
    std::vector<std::uint8_t> out;
    write_packed_guid(out, move.guid);
    if (move.transport != 0)
        write_packed_guid(out, move.transport);
    if (wotlk)
    {
        if (move.transport != 0)
            out.push_back(move.seat);
        out.push_back(move.leaves_vehicle ? by_its_own_will : 0);
    }
    bytes::Writer w{64 + 12 * move.points.size()};
    write_point(w, move.from);
    w.u32(move.id);
    if (move.points.empty())
    {
        w.u8(ends_here);
        append(out, w);
        return out;
    }
    write_facing(w, move);
    w.u32(flags_of(n, move));
    if (wotlk && move.stance)
    {
        w.u8(move.stance->which);
        w.u32(move.stance->start_ms);
    }
    w.u32(move.ms);
    if (wotlk && move.jump)
    {
        w.f32(move.jump->fall);
        w.u32(move.jump->start_ms);
    }
    if (move.flying)
    {
        w.u32(static_cast<std::uint32_t>(move.points.size()));
        for (auto const& p : move.points)
            write_point(w, p);
    }
    else
    {
        auto const others = between(expansion, move);
        w.u32(static_cast<std::uint32_t>(others.size() + 1));
        write_point(w, move.points.back());
        for (auto const one : others)
            w.u32(one);
    }
    append(out, w);
    return out;
}

cm::expected<UnitMove, std::string> read_unit_move(std::span<const std::uint8_t> body, bool aboard)
{
    auto const expansion = detail::process_expansion();
    auto const& n = numbers.at(static_cast<std::size_t>(expansion));
    bool const wotlk = since(Expansion::wotlk);
    bytes::Reader r{body};
    UnitMove move;
    move.guid = read_packed_guid(r);
    if (aboard)
    {
        move.transport = read_packed_guid(r);
        if (r.ok() && move.transport == 0)
            return failed("nothing carries it");
        if (wotlk)
            move.seat = r.u8();
    }
    if (wotlk)
    {
        auto const leaves = r.u8();
        if (leaves != 0 && leaves != by_its_own_will)
            return failed("other bits before its place");
        move.leaves_vehicle = leaves != 0;
    }
    move.from = read_point(r);
    move.id = r.u32();
    auto const ends = r.u8();
    if (ends == ends_point)
        move.looks_at = read_point(r);
    else if (ends == ends_target)
        move.faces = r.u64();
    else if (ends == ends_angle)
        move.turned = r.f32();
    else if (ends != ends_none && ends != ends_here)
        return failed("an end of no kind");
    if (ends != ends_here)
    {
        auto flags = r.u32();
        move.walks = !take(flags, n.running);
        move.flying = take(flags, n.flying);
        move.falling = take(flags, n.falling);
        move.cyclic = take(flags, n.cyclic | n.entering);
        move.keeps_facing = take(flags, n.keeps_facing);
        if (take(flags, n.stance))
        {
            auto& stance = move.stance.emplace();
            stance.which = r.u8();
            stance.start_ms = r.u32();
        }
        move.ms = r.u32();
        if (take(flags, n.jumping))
        {
            auto& jump = move.jump.emplace();
            jump.fall = r.f32();
            jump.start_ms = r.u32();
        }
        auto const count = r.u32();
        if (flags != 0)
            return failed("other path flags");
        if (!r.ok() || count == 0 || count > max_path_points)
            return failed("no point, too many, or cut short");
        if (move.flying)
            for (std::uint32_t i = 0; i < count; ++i)
                move.points.push_back(read_point(r));
        else
        {
            auto const end = read_point(r);
            auto const middle = origin(expansion, move.from, end);
            for (std::uint32_t i = 1; i < count; ++i)
            {
                auto const word = r.u32();
                move.points.push_back({middle.x - unpacked(word, 0, 11), middle.y - unpacked(word, 11, 11), middle.z - unpacked(word, 22, 10)});
            }
            move.points.push_back(end);
        }
    }
    if (!r.ok())
        return failed("cut short");
    if (!r.at_end())
        return failed("bytes after it");
    return move;
}

UnitPath under_way(UnitMove const& move, float orientation, std::uint32_t passed_ms)
{
    UnitPath path;
    path.id = move.id;
    path.duration_ms = move.ms;
    path.passed_ms = passed_ms;
    path.running = !move.walks;
    path.flying = move.flying;
    path.cyclic = move.cyclic;
    if (move.turned)
    {
        path.facing = PathFacing::angle;
        path.angle = *move.turned;
    }
    else if (move.faces)
    {
        path.facing = PathFacing::target;
        path.target = *move.faces;
    }
    else if (move.looks_at)
    {
        path.facing = PathFacing::point;
        path.point = *move.looks_at;
    }
    if (move.points.empty())
        return path;
    path.points.reserve(move.points.size() + 4);
    path.entering = move.cyclic && passed_ms < move.ms;
    if (move.cyclic && !path.entering)
        path.points.push_back(move.points.back()); // round and round: what it left first is not on it
    else
    {
        path.points.push_back({move.from.x - std::cos(orientation), move.from.y - std::sin(orientation), move.from.z}); // a yard behind it
        path.points.push_back(move.from);
    }
    path.points.insert(path.points.end(), move.points.begin(), move.points.end());
    if (!move.cyclic)
        path.points.push_back(move.points.back());
    else
    {
        path.points.push_back(move.points.front());
        path.points.push_back(move.points.at(move.points.size() > 1 ? 1 : 0));
        if (move.ms != 0)
            path.passed_ms = passed_ms % move.ms;
    }
    if (!move.cyclic || path.entering)
        path.end = path.points.back();
    return path;
}

template <Expansion E>
void write_path(bytes::Writer& w, UnitPath const& path)
{
    constexpr auto const& n = numbers[static_cast<std::size_t>(E)];
    constexpr bool wotlk = E >= Expansion::wotlk;
    std::uint32_t const facing = path.facing == PathFacing::angle    ? n.face_angle
                                 : path.facing == PathFacing::target ? n.face_target
                                 : path.facing == PathFacing::point  ? n.face_point
                                                                     : 0;
    w.u32(facing | (path.running ? n.running : 0) | (path.flying ? n.flying : 0) | (path.cyclic ? n.cyclic : 0) | (path.entering ? n.entering : 0));
    if (path.facing == PathFacing::angle)
        w.f32(path.angle);
    else if (path.facing == PathFacing::target)
        w.u64(path.target);
    else if (path.facing == PathFacing::point)
        write_point(w, path.point);
    w.u32(path.passed_ms);
    w.u32(path.duration_ms);
    w.u32(path.id);
    if constexpr (wotlk)
    {
        w.f32(1); // the duration's factor, and the next one's
        w.f32(1);
        w.f32(0); // no jump: its fall, its start
        w.u32(0);
    }
    w.u32(static_cast<std::uint32_t>(path.points.size()));
    for (auto const& p : path.points)
        write_point(w, p);
    if constexpr (wotlk)
        w.u8(path.flying ? 1 : 0); // the curve: straight lines, or smooth
    write_point(w, path.end);
}

template void write_path<Expansion::classic>(bytes::Writer&, UnitPath const&);
template void write_path<Expansion::tbc>(bytes::Writer&, UnitPath const&);
template void write_path<Expansion::wotlk>(bytes::Writer&, UnitPath const&);

cm::expected<UnitPath, std::string> read_path(bytes::Reader& r)
{
    auto const& n = numbers.at(static_cast<std::size_t>(detail::process_expansion()));
    bool const wotlk = since(Expansion::wotlk);
    UnitPath p;
    auto flags = r.u32();
    p.running = take(flags, n.running);
    p.flying = take(flags, n.flying);
    p.cyclic = take(flags, n.cyclic);
    p.entering = take(flags, n.entering);
    if (take(flags, n.face_angle))
    {
        p.facing = PathFacing::angle;
        p.angle = r.f32();
    }
    else if (take(flags, n.face_target))
    {
        p.facing = PathFacing::target;
        p.target = r.u64();
    }
    else if (take(flags, n.face_point))
    {
        p.facing = PathFacing::point;
        p.point = read_point(r);
    }
    if (flags != 0)
        return cm::unexpected(std::string{"other path flags"});
    p.passed_ms = r.u32();
    p.duration_ms = r.u32();
    p.id = r.u32();
    if (wotlk)
    {
        bool const plain = r.f32() == 1.0F && r.f32() == 1.0F && r.f32() == 0.0F && r.u32() == 0;
        if (!plain)
            return cm::unexpected(std::string{"a path with a jump, or cut short"});
    }
    auto const count = r.u32();
    if (!r.ok() || count > max_path_points)
        return cm::unexpected(std::string{"too many points, or cut short"});
    for (std::uint32_t i = 0; i < count && r.ok(); ++i)
        p.points.push_back(read_point(r));
    if (wotlk && (r.u8() != 0) != p.flying)
        return cm::unexpected(std::string{"a curve that is not its flag's"});
    p.end = read_point(r);
    if (!r.ok())
        return cm::unexpected(std::string{"a path cut short"});
    return p;
}

std::vector<std::uint8_t> write_client_control(std::uint64_t guid, bool allowed)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, guid);
    out.push_back(allowed ? 1 : 0);
    return out;
}

cm::expected<ClientControl, std::string> read_client_control(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ClientControl out;
    out.guid = read_packed_guid(r);
    out.allowed = r.u8() != 0;
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_CLIENT_CONTROL_UPDATE: not a packed GUID and a byte"});
    return out;
}

cm::expected<PathDone, std::string> read_path_done(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    PathDone out;
    if (since(Expansion::wotlk))
        out.guid = read_packed_guid(r);
    auto movement = read_movement_info(r);
    if (!movement)
        return cm::unexpected(std::move(movement).error());
    out.movement = *movement;
    out.id = r.u32();
    if (before(Expansion::tbc))
        out.progress = r.f32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_MOVE_SPLINE_DONE: not the size of this version"});
    return out;
}

std::vector<std::uint8_t> write_path_done(PathDone const& done)
{
    auto out = write_movement(done.movement, done.guid);
    bytes::Writer w{8};
    w.u32(done.id);
    if (before(Expansion::tbc))
        w.f32(done.progress);
    append(out, w);
    return out;
}

} // namespace cm::client
