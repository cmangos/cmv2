// SPDX-License-Identifier: MIT
#include "game/client/packets/Update.h"

#include "game/client/packets/Wire.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bit>

namespace cm::client
{

namespace
{

// The update kinds and flags of a block.
constexpr std::uint8_t values_update = 0;
constexpr std::uint8_t create_object = 2;
constexpr std::uint8_t create_object_new = 3; // new in the world, not only new to who is told (CREATE_OBJECT2)
constexpr std::uint8_t out_of_range_objects = 4;
constexpr std::uint8_t type_item = 1;
constexpr std::uint8_t type_container = 2;
constexpr std::uint8_t type_player = 4;
constexpr std::uint8_t flag_self = 0x01;
constexpr std::uint8_t flag_transport = 0x02;
constexpr std::uint8_t flag_low_guid = 0x08;
constexpr std::uint8_t flag_high_guid = 0x10;
constexpr std::uint8_t flag_living = 0x20;
constexpr std::uint8_t flag_has_position = 0x40;
constexpr std::uint16_t flag_position = 0x100; // 3.3.5a: carried or not
constexpr std::uint16_t flag_rotation = 0x200; // 3.3.5a: an object's
constexpr std::size_t max_mask_blocks = 0x32;
constexpr float pitch_speed = 3.1415927f; // 3.3.5a, rad/s: as every player has

// What follows a movement in a block that creates a unit: its speeds.
template <link::Expansion E>
void write_speeds(bytes::Writer& w, std::array<float, 8> const& speeds)
{
    for (auto const i : speeds_told(E))
        w.f32(i < speeds.size() ? speeds[i] : pitch_speed);
}

// A block that creates a player, up to its values.
template <link::Expansion E>
void write_player_block(std::vector<std::uint8_t>& out, std::uint8_t kind, std::uint64_t guid, bool self,
                        MovementInfo const& movement, std::array<float, 8> const& speeds, UnitPath const* path = nullptr)
{
    out.push_back(kind);
    write_packed_guid(out, guid);
    out.push_back(type_player);
    auto const flags = static_cast<std::uint8_t>(flag_living | flag_has_position | (self ? flag_self : 0));
    if constexpr (E >= link::Expansion::wotlk)
    {
        out.push_back(flags);
        out.push_back(0);
    }
    else
        out.push_back(static_cast<std::uint8_t>(flags | flag_high_guid));
    if (path == nullptr)
        write_movement_info<E>(out, movement);
    else
    {
        auto going = movement;
        going.flags |= move_flag::spline_enabled | move_flag::forward; // without the second its client leaves it where the path begins
        write_movement_info<E>(out, going);
    }
    bytes::Writer w{path == nullptr ? std::size_t{40} : 100 + 12 * path->points.size()};
    write_speeds<E>(w, speeds);
    if (path != nullptr)
        write_path<E>(w, *path);
    if constexpr (E < link::Expansion::wotlk)
        w.u32(E < link::Expansion::tbc ? 1 : 0); // HIGHGUID: unused for a player
    append(out, w);
}

// The movement of who is on a path. Its flag says so, which no client may send, and which the reader of what they send refuses: read without it.
cm::expected<MovementInfo, std::string> read_on_path(bytes::Reader& r, std::uint32_t on_path)
{
    constexpr std::size_t longest = 128;
    auto ahead = r;
    bytes::Writer plain{longest};
    plain.u32(ahead.u32() & ~on_path);
    for (auto const byte : ahead.bytes(std::min(ahead.remaining(), longest)))
        plain.u8(byte);
    bytes::Reader without{plain.view()};
    auto motion = read_movement_info(without);
    r.skip(without.position());
    return motion;
}

} // namespace

Values::Values(Field end)
{
    auto const at = slot(end);
    std::size_t const count = at ? std::size_t{at->position} : 0;
    m_values.assign(count, 0);
    m_set.assign(count, false);
}

bool Values::set(Field field, std::uint32_t value, std::uint16_t offset)
{
    auto const at = slot(field);
    if (!at || offset >= std::max<std::uint16_t>(at->size, 1))
        return false;
    std::size_t const index = std::size_t{at->position} + offset;
    if (index >= m_values.size())
        return false;
    m_values[index] = value;
    m_set[index] = true;
    return true;
}

bool Values::set_float(Field field, float value, std::uint16_t offset)
{
    return set(field, std::bit_cast<std::uint32_t>(value), offset);
}

bool Values::set_guid(Field field, std::uint64_t guid)
{
    return set(field, static_cast<std::uint32_t>(guid), 0) && set(field, static_cast<std::uint32_t>(guid >> 32), 1);
}

void Values::write(std::vector<std::uint8_t>& out) const
{
    // The mask ends at the last field set (the client reads only what the mask names).
    std::size_t last = 0;
    for (std::size_t i = 0; i < m_set.size(); ++i)
        if (m_set[i])
            last = i + 1;
    std::size_t const blocks = (last + 31) / 32;
    bytes::Writer w{1 + 4 * blocks + 4 * last};
    w.u8(static_cast<std::uint8_t>(blocks));
    for (std::size_t b = 0; b < blocks; ++b)
    {
        std::uint32_t mask = 0;
        for (std::size_t bit = 0; bit < 32 && b * 32 + bit < last; ++bit)
            if (m_set[b * 32 + bit])
                mask |= 1u << bit;
        w.u32(mask);
    }
    for (std::size_t i = 0; i < last; ++i)
        if (m_set[i])
            w.u32(m_values[i]);
    append(out, w);
}

void write_packed_guid(std::vector<std::uint8_t>& out, std::uint64_t guid)
{
    std::uint8_t mask = 0;
    std::array<std::uint8_t, 8> bytes{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < 8; ++i)
    {
        auto const byte = static_cast<std::uint8_t>(guid >> (8 * i));
        if (byte != 0)
        {
            mask = static_cast<std::uint8_t>(mask | (1u << i));
            bytes[count++] = byte;
        }
    }
    out.push_back(mask);
    out.insert(out.end(), bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(count));
}

std::uint64_t read_packed_guid(bytes::Reader& r)
{
    std::uint64_t guid = 0;
    auto const mask = r.u8();
    for (std::size_t i = 0; i < 8; ++i)
        if (mask & (1u << i))
            guid |= std::uint64_t{r.u8()} << (8 * i);
    return guid;
}

template <link::Expansion E>
void write_update_head(std::vector<std::uint8_t>& out, std::uint32_t blocks, bool transport)
{
    bytes::Writer head{5};
    head.u32(blocks);
    if constexpr (E < link::Expansion::wotlk)
        head.u8(transport ? 1 : 0); // gone in 3.3.5a
    append(out, head);
}

template <link::Expansion E>
bool write_create_self_block(std::vector<std::uint8_t>& out, std::uint64_t guid, Movement const& m)
{
    MovementInfo info; // it stands
    info.flags = m.flags;
    info.time = m.time_ms;
    info.x = m.x;
    info.y = m.y;
    info.z = m.z;
    info.orientation = m.orientation;
    if (m.transport.guid != 0)
    {
        info.flags |= move_flag::on_transport;
        info.transport = m.transport;
    }
    write_player_block<E>(out, create_object_new, guid, true, info, m.speeds);
    return true;
}

template <link::Expansion E>
bool write_create_self_head(std::vector<std::uint8_t>& out, std::uint64_t guid, Movement const& m)
{
    write_update_head<E>(out, 1);
    return write_create_self_block<E>(out, guid, m);
}

template <link::Expansion E>
bool write_create_item_block(std::vector<std::uint8_t>& out, std::uint64_t guid, bool container, bool born)
{
    out.push_back(born ? create_object_new : create_object);
    write_packed_guid(out, guid);
    bytes::Writer w{11};
    w.u8(container ? type_container : type_item);
    if constexpr (E >= link::Expansion::wotlk)
    {
        w.u16(flag_high_guid);
        w.u32(static_cast<std::uint32_t>(guid)); // the GUID's low word, whatever the flag's name
    }
    else if constexpr (E >= link::Expansion::tbc)
    {
        w.u8(static_cast<std::uint8_t>(flag_low_guid | flag_high_guid));
        w.u32(static_cast<std::uint32_t>(guid));       // LOWGUID: the GUID's low word
        w.u32(static_cast<std::uint32_t>(guid >> 32)); // HIGHGUID: its high word
    }
    else
    {
        w.u8(flag_high_guid);
        w.u32(1);
    }
    append(out, w);
    return true;
}

template <link::Expansion E>
bool write_values_head(std::vector<std::uint8_t>& out, std::uint64_t guid)
{
    bytes::Writer head{6};
    head.u32(1); // one block
    if constexpr (E < link::Expansion::wotlk)
        head.u8(is_transport_guid(E, guid) ? 1 : 0); // gone in 3.3.5a
    head.u8(values_update);
    append(out, head);
    write_packed_guid(out, guid);
    return true;
}

template <link::Expansion E>
bool write_create_player_block(std::vector<std::uint8_t>& out, std::uint64_t guid, MovementInfo const& movement,
                               std::array<float, 8> const& speeds, UnitPath const* path)
{
    write_player_block<E>(out, create_object, guid, false, movement, speeds, path);
    return true;
}

template <link::Expansion E>
bool write_out_of_range_block(std::vector<std::uint8_t>& out, std::span<const std::uint64_t> guids)
{
    bytes::Writer w{5};
    w.u8(out_of_range_objects);
    w.u32(static_cast<std::uint32_t>(guids.size()));
    append(out, w);
    for (auto const guid : guids)
        write_packed_guid(out, guid);
    return true;
}

template bool write_create_player_block<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t,
                                                                  MovementInfo const&, std::array<float, 8> const&, UnitPath const*);
template bool write_create_player_block<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t,
                                                              MovementInfo const&, std::array<float, 8> const&, UnitPath const*);
template bool write_create_player_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t,
                                                                MovementInfo const&, std::array<float, 8> const&, UnitPath const*);
template bool write_out_of_range_block<link::Expansion::classic>(std::vector<std::uint8_t>&,
                                                                 std::span<const std::uint64_t>);
template bool write_out_of_range_block<link::Expansion::tbc>(std::vector<std::uint8_t>&,
                                                             std::span<const std::uint64_t>);
template bool write_out_of_range_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&,
                                                               std::span<const std::uint64_t>);

template <link::Expansion E>
void write_create_still_block(std::vector<std::uint8_t>& out, Still const& what)
{
    out.push_back(what.appears ? create_object_new : create_object);
    write_packed_guid(out, what.guid);
    bytes::Writer w{48};
    auto const place = [&] {
        w.f32(what.x);
        w.f32(what.y);
        w.f32(what.z);
    };
    w.u8(what.type_id);
    if constexpr (E >= link::Expansion::wotlk)
    {
        w.u16(flag_position | flag_has_position);
        w.u8(0); // the packed GUID of what carries it
        place();
        place();
        w.f32(what.orientation);
        w.f32(what.orientation);
    }
    else
    {
        w.u8(E == link::Expansion::classic ? flag_high_guid | flag_has_position : flag_low_guid | flag_high_guid | flag_has_position);
        place();
        w.f32(what.orientation);
        if constexpr (E == link::Expansion::classic)
            w.u32(1);
        else
            w.u64(what.guid); // its low word, its high word
    }
    auto const all = w.view();
    out.insert(out.end(), all.begin(), all.end());
}

template void write_create_still_block<link::Expansion::classic>(std::vector<std::uint8_t>&, Still const&);
template void write_create_still_block<link::Expansion::tbc>(std::vector<std::uint8_t>&, Still const&);
template void write_create_still_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&, Still const&);
template void write_update_head<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint32_t, bool);
template void write_update_head<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint32_t, bool);
template void write_update_head<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint32_t, bool);
template bool write_create_self_block<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t,
                                                                Movement const&);
template bool write_create_self_block<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t,
                                                            Movement const&);
template bool write_create_self_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t,
                                                              Movement const&);
template bool write_create_item_block<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t, bool, bool);
template bool write_create_item_block<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t, bool, bool);
template bool write_create_item_block<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t, bool, bool);
template bool write_create_self_head<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t,
                                                               Movement const&);
template bool write_create_self_head<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t, Movement const&);
template bool write_create_self_head<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t,
                                                             Movement const&);
template bool write_values_head<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t);
template bool write_values_head<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t);
template bool write_values_head<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t);

void write_values_block(std::vector<std::uint8_t>& out, std::uint64_t guid)
{
    out.push_back(values_update);
    write_packed_guid(out, guid);
}

void write_values(std::vector<std::uint8_t>& out, std::span<const IndexedValue> words)
{
    std::size_t const last = words.empty() ? 0 : std::size_t{words.back().index} + 1;
    std::size_t const blocks = (last + 31) / 32;
    auto const start = out.size();
    out.resize(start + 1 + 4 * blocks + 4 * words.size());
    auto* p = out.data() + start;
    *p++ = static_cast<std::uint8_t>(blocks);
    auto* const mask = p;
    std::fill(mask, mask + 4 * blocks, std::uint8_t{0});
    for (auto const& w : words)
        mask[(w.index / 32) * 4 + (w.index % 32) / 8] |= static_cast<std::uint8_t>(1u << (w.index % 8));
    p += 4 * blocks;
    for (auto const& w : words)
    {
        for (std::size_t i = 0; i < 4; ++i)
            *p++ = static_cast<std::uint8_t>(w.value >> (8 * i));
    }
}

cm::expected<UpdatedValues, std::string> read_values_update(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    UpdatedValues u;
    auto const blocks = r.u32();
    if (before(Expansion::wotlk))
        r.u8(); // transport
    auto const kind = r.u8();
    if (!r.ok() || blocks != 1 || kind != values_update)
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: not one block of values"});
    u.guid = read_packed_guid(r);
    auto const mask_blocks = r.u8();
    if (mask_blocks > max_mask_blocks)
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: too many mask blocks"});
    std::vector<std::uint32_t> words(mask_blocks);
    for (auto& word : words)
        word = r.u32();
    u.values.assign(std::size_t{mask_blocks} * 32, 0);
    u.set.assign(u.values.size(), false);
    for (std::size_t i = 0; i < u.values.size(); ++i)
    {
        if (words[i / 32] & (1u << (i % 32)))
        {
            u.values[i] = r.u32();
            u.set[i] = true;
        }
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: cut short, or bytes after its block"});
    return u;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_create_active_player(
    std::uint64_t guid, Movement const& m, Values const& values)
{
    if ((values.count() + 31) / 32 > max_mask_blocks)
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: too many fields"});
    std::vector<std::uint8_t> out;
    out.reserve(512);
    switch (detail::process_expansion())
    {
    case Expansion::classic:
        write_create_self_head<Expansion::classic>(out, guid, m);
        break;
    case Expansion::tbc:
        write_create_self_head<Expansion::tbc>(out, guid, m);
        break;
    case Expansion::wotlk:
        write_create_self_head<Expansion::wotlk>(out, guid, m);
        break;
    }
    values.write(out);
    return out;
}

cm::expected<UpdateBlocks, std::string> read_update_blocks(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const blocks = r.u32();
    auto const transport = before(Expansion::wotlk) ? r.u8() : std::uint8_t{0};
    if (!r.ok() || blocks == 0 || blocks > 1000 || transport > 1)
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: no block, or a head that no server writes"});
    UpdateBlocks out;
    for (std::uint32_t b = 0; b < blocks; ++b)
    {
        auto const kind = r.u8();
        if (r.ok() && kind == out_of_range_objects && b == 0)
        {
            auto const count = r.u32();
            if (!r.ok() || count > 10000)
                return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: too many objects out of range"});
            for (std::uint32_t i = 0; i < count && r.ok(); ++i)
                out.out_of_range.push_back(read_packed_guid(r));
            continue;
        }
        if (!r.ok() || (kind != create_object && kind != create_object_new))
            return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: a block that creates nothing"});
        CreatedObject o;
        o.guid = read_packed_guid(r);
        o.type_id = r.u8();
        o.flags = since(Expansion::wotlk) ? r.u16() : std::uint16_t{r.u8()};
        bool const placed = since(Expansion::wotlk) && (o.flags & flag_position) != 0; // a corpse
        if ((o.flags & ~(flag_self | flag_low_guid | flag_high_guid | flag_living | flag_has_position | flag_transport | flag_rotation | (placed ? flag_position : 0))) != 0)
            return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: update flags of no player and no item"});
        if (o.flags & flag_living)
        {
            auto const on_path = to_wire(detail::process_expansion(), move_flag::spline_enabled);
            o.moves = (bytes::Reader{r}.u32() & on_path) != 0;
            auto const motion = o.moves ? read_on_path(r, on_path) : read_movement_info(r);
            if (!motion)
                return cm::unexpected("SMSG_UPDATE_OBJECT: " + motion.error());
            o.motion = *motion;
            o.movement.time_ms = motion->time;
            o.movement.x = motion->x;
            o.movement.y = motion->y;
            o.movement.z = motion->z;
            o.movement.orientation = motion->orientation;
            for (auto const i : speeds_told(detail::process_expansion())) // those not told, left as they are
                if (auto const speed = r.f32(); i < o.movement.speeds.size())
                    o.movement.speeds[i] = speed;
            if (o.moves)
            {
                auto path = read_path(r);
                if (!path)
                    return cm::unexpected("SMSG_UPDATE_OBJECT: " + path.error());
                o.path = std::move(*path);
            }
        }
        else if (o.flags & flag_has_position)
        {
            if (placed && read_packed_guid(r) != 0)
                return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: something carries it: not written here"});
            if (placed)
                r.skip(12); // its place, once more
            o.movement.x = r.f32();
            o.movement.y = r.f32();
            o.movement.z = r.f32();
            o.movement.orientation = r.f32();
            if (placed)
                r.f32();
        }
        if (o.flags & flag_low_guid)
            r.u32();
        if (o.flags & flag_high_guid)
            r.u32();
        if (o.flags & flag_transport)
            o.path_ms = r.u32();
        if (o.flags & flag_rotation)
            r.u64();
        auto const mask_blocks = r.u8();
        if (mask_blocks > max_mask_blocks)
            return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: too many mask blocks"});
        std::vector<std::uint32_t> words(mask_blocks);
        for (auto& word : words)
            word = r.u32();
        o.values.assign(std::size_t{mask_blocks} * 32, 0);
        o.set.assign(o.values.size(), false);
        for (std::size_t i = 0; i < o.values.size(); ++i)
        {
            if (words[i / 32] & (1u << (i % 32)))
            {
                o.values[i] = r.u32();
                o.set[i] = true;
            }
        }
        if (!r.ok())
            return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: cut short"});
        out.created.push_back(std::move(o));
    }
    if (!r.ok())
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: cut short"});
    if (!r.at_end())
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: bytes after its blocks"});
    bool const has_one = std::ranges::any_of(out.created, [](CreatedObject const& one) { return is_transport_guid(detail::process_expansion(), one.guid); });
    if (before(Expansion::wotlk) && (transport != 0) != has_one)
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: its head is wrong about the transports"});
    return out;
}

cm::expected<std::vector<CreatedObject>, std::string> read_create_objects(std::span<const std::uint8_t> body)
{
    auto blocks = read_update_blocks(body);
    if (!blocks)
        return cm::unexpected(blocks.error());
    if (!blocks->out_of_range.empty())
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: a block that creates nothing"});
    return std::move(blocks->created);
}

cm::expected<CreatedObject, std::string> read_create_active_player(std::span<const std::uint8_t> body)
{
    auto objects = read_create_objects(body);
    if (!objects)
        return cm::unexpected(objects.error());
    auto const its = std::ranges::find_if(*objects, [](CreatedObject const& one) { return one.type_id == type_player && (one.flags & flag_self) != 0; });
    if (its == objects->end())
        return cm::unexpected(std::string{"SMSG_UPDATE_OBJECT: no block creates the active player"});
    return std::move(*its);
}

} // namespace cm::client
