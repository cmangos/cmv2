// SPDX-License-Identifier: MIT
#include "game/client/packets/Units.h"

#include "game/client/packets/Wire.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace cm::client
{

namespace
{

using link::Expansion;

constexpr std::uint8_t create_object = 2;  // it comes into view
constexpr std::uint8_t create_object2 = 3; // it appears
constexpr std::uint8_t type_unit = 3;
constexpr std::uint8_t flag_target = 0x04;
constexpr std::uint8_t flag_extra = 0x10; // 1.12.1: a 1; 2.4.3: HIGHGUID
constexpr std::uint8_t flag_living = 0x20;
constexpr std::uint8_t flag_position = 0x40;
constexpr std::uint8_t flag_vehicle = 0x80;
constexpr std::uint32_t high_guid = 11; // 2.4.3: what the official servers wrote most
constexpr std::uint8_t most_mask_blocks = 0x32;

// Every version has its numbers of the flags of a path.
struct Numbers
{
    std::uint32_t running;
    std::uint32_t flying;
    std::uint32_t cyclic;
    std::uint32_t face_point;
    std::uint32_t face_target;
    std::uint32_t face_angle;
};
constexpr std::array<Numbers, 3> numbers{{
    {0x100, 0x200, 0x100000, 0x10000, 0x20000, 0x40000},
    {0x100, 0x200, 0x100000, 0x10000, 0x20000, 0x40000},
    {0x1000, 0x2000, 0x80000, 0x8000, 0x10000, 0x20000},
}};

// The movement flags of unit_motion's bits, in their order; 0: the version is not told of it.
constexpr std::array<std::uint32_t, 8> motion_flags(Expansion expansion) noexcept
{
    return {expansion < Expansion::wotlk ? move_flag::walk : 0, move_flag::root, move_flag::levitating,
            move_flag::swimming, move_flag::can_fly, expansion < Expansion::tbc ? 0 : move_flag::flying,
            move_flag::water_walking, move_flag::hover};
}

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

} // namespace

template <link::Expansion E>
void write_create_unit_block(std::vector<std::uint8_t>& out, CreatedUnit const& u, UnitPath const* path)
{
    constexpr auto const& n = numbers[static_cast<std::size_t>(E)];
    constexpr bool wotlk = E >= Expansion::wotlk;

    out.push_back(u.appears ? create_object2 : create_object);
    write_packed_guid(out, u.guid);
    out.push_back(type_unit);
    auto update = static_cast<std::uint8_t>(flag_living | flag_position | (u.target != 0 ? flag_target : 0));
    if constexpr (wotlk)
    {
        update = static_cast<std::uint8_t>(update | (u.vehicle != 0 ? flag_vehicle : 0));
        out.push_back(update);
        out.push_back(0);
    }
    else
        out.push_back(static_cast<std::uint8_t>(update | flag_extra));
    bytes::Writer w{160 + (path != nullptr ? 12 * path->points.size() : 0)};

    std::uint32_t flags = path != nullptr ? move_flag::spline_enabled | move_flag::forward : 0;
    constexpr auto motions = motion_flags(E);
    for (std::size_t i = 0; i < motions.size(); ++i)
        if ((u.motion & (1U << i)) != 0)
            flags |= motions[i];
    w.u32(to_wire(E, flags));
    if constexpr (wotlk)
        w.u16(0);
    else if constexpr (E == Expansion::tbc)
        w.u8(0);
    w.u32(u.time_ms);
    w.f32(u.x);
    w.f32(u.y);
    w.f32(u.z);
    w.f32(u.orientation);
    if (pitched(E, flags, 0))
        w.f32(u.pitch);
    w.u32(0); // not falling
    for (auto const i : speeds_told(E))
        w.f32(u.speeds[i]);

    if (path != nullptr)
    {
        std::uint32_t const facing = path->facing == PathFacing::angle    ? n.face_angle
                                     : path->facing == PathFacing::target ? n.face_target
                                     : path->facing == PathFacing::point  ? n.face_point
                                                                          : 0;
        w.u32(facing | (path->running ? n.running : 0) | (path->flying ? n.flying : 0) |
              (path->cyclic ? n.cyclic : 0));
        if (path->facing == PathFacing::angle)
            w.f32(path->angle);
        else if (path->facing == PathFacing::target)
            w.u64(path->target);
        else if (path->facing == PathFacing::point)
            write_point(w, path->point);
        w.u32(path->passed_ms);
        w.u32(path->duration_ms);
        w.u32(path->id);
        if constexpr (wotlk)
        {
            w.f32(1); // the duration's factor, and the next one's
            w.f32(1);
            w.f32(0); // no jump: its fall, its start
            w.u32(0);
        }
        w.u32(static_cast<std::uint32_t>(path->points.size()));
        for (auto const& p : path->points)
            write_point(w, p);
        if constexpr (wotlk)
            w.u8(path->flying ? 1 : 0); // the curve: straight lines, or smooth
        write_point(w, path->end);
    }

    if constexpr (E == Expansion::classic)
        w.u32(1);
    else if constexpr (E == Expansion::tbc)
        w.u32(high_guid);
    append(out, w);
    if (u.target != 0)
        write_packed_guid(out, u.target);
    if constexpr (wotlk)
        if (u.vehicle != 0)
        {
            bytes::Writer v{8};
            v.u32(u.vehicle);
            v.f32(u.orientation);
            append(out, v);
        }
}

template void write_create_unit_block<Expansion::classic>(std::vector<std::uint8_t>&, CreatedUnit const&,
                                                          UnitPath const*);
template void write_create_unit_block<Expansion::tbc>(std::vector<std::uint8_t>&, CreatedUnit const&, UnitPath const*);
template void write_create_unit_block<Expansion::wotlk>(std::vector<std::uint8_t>&, CreatedUnit const&,
                                                        UnitPath const*);

std::vector<IndexedValue> creature_values(CreatureLook const& look)
{
    std::vector<IndexedValue> out;
    out.reserve(40);
    // 0 is what the client has of a field it is not told of; a field the version lacks is not told.
    auto const set = [&](Field field, std::uint32_t value, std::uint16_t offset = 0) {
        if (auto const at = slot(field); at && value != 0)
            out.push_back({static_cast<std::uint16_t>(at->position + offset), value});
    };
    auto const set_float = [&](Field field, float value) { set(field, std::bit_cast<std::uint32_t>(value)); };

    out.push_back({0, 0}); // the GUID: write_creature_values
    out.push_back({1, 0});
    set(Field::OBJECT_FIELD_TYPE, 0x09); // an object, a unit
    set(Field::OBJECT_FIELD_ENTRY, look.entry);
    set_float(Field::OBJECT_FIELD_SCALE_X, look.scale);

    constexpr std::uint8_t mana = 0;
    constexpr std::uint8_t rage = 1;
    constexpr std::uint8_t energy = 3;
    std::uint8_t const power = look.unit_class == 1 ? rage : look.unit_class == 4 ? energy : mana;
    set(Field::UNIT_FIELD_BYTES_0, (std::uint32_t{look.unit_class} << 8) | (std::uint32_t{look.gender} << 16) |
                                       (std::uint32_t{power} << 24));
    set(Field::UNIT_FIELD_HEALTH, look.health);
    set(Field::UNIT_FIELD_MAXHEALTH, look.max_health);
    set(Field::UNIT_FIELD_POWER1, look.mana);
    set(Field::UNIT_FIELD_MAXPOWER1, look.max_mana);
    if (since(Expansion::wotlk))
        set(Field::UNIT_FIELD_BASE_MANA, look.max_mana);
    // Every living creature has its focus and its happiness full, whatever its power, and in 3.3.5a its
    // energy.
    constexpr std::uint32_t full = 100;
    constexpr std::uint32_t happy = 1'000'000;
    set(Field::UNIT_FIELD_POWER3, full);
    set(Field::UNIT_FIELD_MAXPOWER3, full);
    if (since(Expansion::wotlk) || power == energy)
    {
        set(Field::UNIT_FIELD_POWER4, full);
        set(Field::UNIT_FIELD_MAXPOWER4, full);
    }
    set(Field::UNIT_FIELD_POWER5, happy);
    set(Field::UNIT_FIELD_MAXPOWER5, happy);

    set(Field::UNIT_FIELD_LEVEL, look.level);
    set(Field::UNIT_FIELD_FACTIONTEMPLATE, look.faction);
    for (std::size_t i = 0; i < look.weapons.size(); ++i)
    {
        auto const hand = static_cast<std::uint16_t>(i);
        auto const& weapon = look.weapons[i];
        if (since(Expansion::wotlk))
        {
            set(Field::UNIT_VIRTUAL_ITEM_SLOT_ID, weapon.item, hand);
            continue;
        }
        if (weapon.display == 0)
            continue;
        // 2.4.3 puts the subclass it sounds as before its material, and what comes after in the next word.
        std::array<std::uint8_t, 6> const bytes =
            since(Expansion::tbc)
                ? std::array<std::uint8_t, 6>{weapon.item_class, weapon.item_subclass, weapon.sound_subclass,
                                              weapon.material, weapon.inventory_type, weapon.sheath}
                : std::array<std::uint8_t, 6>{weapon.item_class, weapon.item_subclass, weapon.material,
                                              weapon.inventory_type, weapon.sheath, 0};
        auto const info = static_cast<std::uint16_t>(2 * hand);
        set(Field::UNIT_VIRTUAL_ITEM_SLOT_DISPLAY, weapon.display, hand);
        set(Field::UNIT_VIRTUAL_ITEM_INFO,
            bytes[0] | (std::uint32_t{bytes[1]} << 8) | (std::uint32_t{bytes[2]} << 16) |
                (std::uint32_t{bytes[3]} << 24),
            info);
        set(Field::UNIT_VIRTUAL_ITEM_INFO, bytes[4] | (std::uint32_t{bytes[5]} << 8),
            static_cast<std::uint16_t>(info + 1));
    }
    set(Field::UNIT_FIELD_FLAGS, look.unit_flags);
    set(Field::UNIT_FIELD_FLAGS_2, look.unit_flags_2);
    set(Field::UNIT_FIELD_BASEATTACKTIME, look.attack_ms, 0); // both hands
    set(Field::UNIT_FIELD_BASEATTACKTIME, look.attack_ms, 1);
    set_float(Field::UNIT_FIELD_BOUNDINGRADIUS, look.bounding_radius);
    set_float(Field::UNIT_FIELD_COMBATREACH, look.combat_reach);
    set(Field::UNIT_FIELD_DISPLAYID, look.display);
    set(Field::UNIT_FIELD_NATIVEDISPLAYID, look.native_display);
    set(Field::UNIT_FIELD_MOUNTDISPLAYID, look.mount_display);
    set(Field::UNIT_FIELD_BYTES_1, look.stand_state);
    set(Field::UNIT_DYNAMIC_FLAGS, look.dynamic_flags);
    set_float(Field::UNIT_MOD_CAST_SPEED, 1);
    set(Field::UNIT_NPC_FLAGS, look.npc_flags);
    set(Field::UNIT_NPC_EMOTESTATE, look.emote_state);
    // Beside the weapon it draws: nothing in 1.12.1, 0x10 (its limit of debuffs) in 2.4.3, its PvP state in 3.3.5a.
    std::uint32_t const beside = since(Expansion::wotlk) ? look.pvp_flags : since(Expansion::tbc) ? 0x10U : 0U;
    set(Field::UNIT_FIELD_BYTES_2, look.sheath_state | (beside << 8));
    set_float(Field::UNIT_FIELD_HOVERHEIGHT, look.hover_height);

    std::ranges::sort(out, {}, &IndexedValue::index);
    return out;
}

void write_creature_values(std::vector<std::uint8_t>& out, std::uint64_t guid, std::span<const IndexedValue> values)
{
    auto const start = out.size();
    write_values(out, values);
    // The GUID's two words are the first after the mask.
    std::size_t const at = start + 1 + std::size_t{4} * out[start];
    for (std::size_t i = 0; i < 8 && at + i < out.size(); ++i)
        out[at + i] = static_cast<std::uint8_t>(guid >> (8 * i));
}

cm::expected<ReadUnit, std::string> read_create_unit_block(std::span<const std::uint8_t> body)
{
    auto const failed = [](std::string_view what) {
        return cm::unexpected("SMSG_UPDATE_OBJECT: a creature's block: " + std::string{what});
    };
    auto const expansion = detail::process_expansion();
    auto const& n = numbers[static_cast<std::size_t>(expansion)];
    bool const wotlk = since(Expansion::wotlk);
    bytes::Reader r{body};
    ReadUnit out;
    auto& u = out.unit;
    auto const kind = r.u8();
    u.appears = kind == create_object2;
    u.guid = read_packed_guid(r);
    auto const type = r.u8();
    auto const update = wotlk ? r.u16() : std::uint16_t{r.u8()};
    auto const always = static_cast<std::uint16_t>(flag_living | flag_position | (wotlk ? 0 : flag_extra));
    if (!r.ok() || (kind != create_object && kind != create_object2) || type != type_unit)
        return failed("not one");
    if ((update & always) != always || (update & ~(always | flag_target | (wotlk ? flag_vehicle : 0))) != 0)
        return failed("other update flags");
    auto const wire_flags = r.u32();
    auto flags = expansion < Expansion::tbc ? of_classic(wire_flags) : wire_flags;
    if (to_wire(expansion, flags) != wire_flags)
        return failed("other movement flags");
    auto const flags2 = wotlk ? r.u16() : since(Expansion::tbc) ? std::uint16_t{r.u8()} : std::uint16_t{0};
    if ((flags & move_flag::spline_enabled) != 0)
    {
        out.moves = true;
        if ((flags & move_flag::forward) == 0)
            return failed("a path without going forward");
        flags &= ~(move_flag::spline_enabled | move_flag::forward);
    }
    bool const with_pitch = pitched(expansion, flags, 0);
    auto const motions = motion_flags(expansion);
    for (std::size_t i = 0; i < motions.size(); ++i)
        if ((flags & motions[i]) != 0)
        {
            u.motion = static_cast<std::uint8_t>(u.motion | (1U << i));
            flags &= ~motions[i];
        }
    if (flags != 0 || flags2 != 0)
        return failed("other movement flags");
    u.time_ms = r.u32();
    u.x = r.f32();
    u.y = r.f32();
    u.z = r.f32();
    u.orientation = r.f32();
    if (with_pitch)
        u.pitch = r.f32();
    if (r.u32() != 0)
        return failed("it falls");
    for (auto const i : speeds_told(expansion))
        u.speeds[i] = r.f32();
    if (out.moves)
    {
        auto& p = out.path;
        auto how = r.u32();
        auto const take = [&how](std::uint32_t bit) {
            bool const set = (how & bit) != 0;
            how &= ~bit;
            return set;
        };
        p.running = take(n.running);
        p.flying = take(n.flying);
        p.cyclic = take(n.cyclic);
        if (take(n.face_angle))
        {
            p.facing = PathFacing::angle;
            p.angle = r.f32();
        }
        else if (take(n.face_target))
        {
            p.facing = PathFacing::target;
            p.target = r.u64();
        }
        else if (take(n.face_point))
        {
            p.facing = PathFacing::point;
            p.point = read_point(r);
        }
        if (how != 0)
            return failed("other path flags");
        p.passed_ms = r.u32();
        p.duration_ms = r.u32();
        p.id = r.u32();
        if (wotlk)
        {
            bool const plain = r.f32() == 1.0F && r.f32() == 1.0F && r.f32() == 0.0F && r.u32() == 0;
            if (!plain)
                return failed("a path with a jump, or cut short");
        }
        auto const count = r.u32();
        if (!r.ok() || count > max_path_points)
            return failed("too many points, or cut short");
        for (std::uint32_t i = 0; i < count && r.ok(); ++i)
            p.points.push_back(read_point(r));
        if (wotlk && (r.u8() != 0) != p.flying)
            return failed("a curve that is not its flag's");
        p.end = read_point(r);
    }
    if (!wotlk)
        r.u32();
    if ((update & flag_target) != 0)
        u.target = read_packed_guid(r);
    if ((update & flag_vehicle) != 0 && wotlk)
    {
        u.vehicle = r.u32();
        r.f32();
    }
    auto const blocks = r.u8();
    if (!r.ok() || blocks > most_mask_blocks)
        return failed("too many mask blocks, or cut short");
    std::array<std::uint32_t, most_mask_blocks> mask{};
    for (std::size_t b = 0; b < blocks; ++b)
        mask[b] = r.u32();
    for (std::size_t i = 0; i < std::size_t{blocks} * 32; ++i)
        if ((mask[i / 32] >> (i % 32) & 1U) != 0)
            out.values.push_back({static_cast<std::uint16_t>(i), r.u32()});
    if (!r.ok())
        return failed("cut short");
    out.size = r.position();
    return out;
}

} // namespace cm::client
