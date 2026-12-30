// SPDX-License-Identifier: MIT
#include "game/client/packets/Objects.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace cm::client
{

namespace
{

using link::Expansion;

constexpr std::uint8_t create_object = 2;  // it comes into view
constexpr std::uint8_t create_object2 = 3; // it appears
constexpr std::uint8_t type_game_object = 5;
constexpr std::uint32_t object_type_mask = 0x21; // an object, a game object
constexpr std::uint16_t flag_transport = 0x02;
constexpr std::uint16_t flag_low_guid = 0x08;  // 2.4.3
constexpr std::uint16_t flag_extra = 0x10;     // 1.12.1: a 1; 2.4.3: HIGHGUID
constexpr std::uint16_t flag_place = 0x40;     // f32 x, y, z, orientation
constexpr std::uint16_t flag_position = 0x100; // 3.3.5a: on a transport or not
constexpr std::uint16_t flag_rotation = 0x200; // 3.3.5a

constexpr std::uint32_t unknown_mark = 0x8000'0000;

constexpr std::uint16_t update_flags(Expansion expansion, bool transport) noexcept
{
    std::uint16_t const moves = transport ? flag_transport : std::uint16_t{0};
    if (expansion == Expansion::classic)
        return static_cast<std::uint16_t>(flag_place | flag_extra | moves);
    if (expansion == Expansion::tbc)
        return static_cast<std::uint16_t>(flag_place | flag_low_guid | flag_extra | moves);
    return static_cast<std::uint16_t>(flag_place | flag_rotation | moves | (transport ? 0 : flag_position));
}

// The state of an object's animation when it is over.
constexpr std::uint32_t still = 100;       // per cent
constexpr std::uint32_t still_wotlk = 255; // of 255
constexpr std::uint32_t not_on_a_path = 0xFFFF; // 3.3.5a: the progress of what is no transport

// Its progress is told: a trapdoor has none, though its block is a transport's.
constexpr bool has_progress(std::uint8_t type) noexcept { return type == 11 || type == 15; }

constexpr double x_unit = 1 << 21;
constexpr double yz_unit = 1 << 20;

std::array<float, 4> parts(Rotation const& r) noexcept { return {r.x, r.y, r.z, r.w}; }
Rotation rotation(std::array<float, 4> const& p) noexcept { return {p[0], p[1], p[2], p[3]}; }

void write_place(bytes::Writer& w, PlacedObject const& o)
{
    w.f32(o.x);
    w.f32(o.y);
    w.f32(o.z);
}

} // namespace

std::uint64_t pack_rotation(Rotation const& r) noexcept
{
    double const sign = r.w < 0 ? -1.0 : 1.0;
    auto const part = [&](float value, double unit, int bits) {
        // 1 itself is one past the most of its bits.
        auto const whole = std::clamp(std::round(sign * static_cast<double>(value) * unit), -unit, unit - 1);
        return static_cast<std::uint64_t>(static_cast<std::int64_t>(whole)) & ((std::uint64_t{1} << bits) - 1);
    };
    return part(r.z, yz_unit, 21) | part(r.y, yz_unit, 21) << 21 | part(r.x, x_unit, 22) << 42;
}

Rotation unpack_rotation(std::uint64_t packed) noexcept
{
    auto const part = [&](int at, int bits, double unit) {
        auto const top = static_cast<std::int64_t>(packed << (64 - at - bits)); // its sign first
        return static_cast<double>(top >> (64 - bits)) / unit;
    };
    double const x = part(42, 22, x_unit);
    double const y = part(21, 21, yz_unit);
    double const z = part(0, 21, yz_unit);
    double const w = std::sqrt(std::max(0.0, 1 - x * x - y * y - z * z));
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w)};
}

ObjectValues object_values(PlacedObject const& o, ObjectLook const& look)
{
    ObjectValues out;
    auto const set = [&](Field field, std::uint32_t value, std::size_t offset = 0) {
        if (auto const at = slot(field); at)
            out.add(at->position + offset, value);
    };
    auto const set_float = [&](Field field, float value, std::size_t offset = 0) {
        set(field, std::bit_cast<std::uint32_t>(value), offset);
    };
    auto const set_rotation = [&](Field field, Rotation const& r) {
        auto const p = parts(r);
        for (std::size_t i = 0; i < p.size(); ++i)
            set_float(field, p[i], i);
    };

    // In the order of the fields, the same in the three versions.
    set(Field::OBJECT_FIELD_GUID, static_cast<std::uint32_t>(o.guid));
    set(Field::OBJECT_FIELD_GUID, static_cast<std::uint32_t>(o.guid >> 32), 1);
    set(Field::OBJECT_FIELD_TYPE, object_type_mask);
    set(Field::OBJECT_FIELD_ENTRY, look.entry);
    set_float(Field::OBJECT_FIELD_SCALE_X, look.scale);
    set(Field::GAMEOBJECT_DISPLAYID, look.display);
    set(Field::GAMEOBJECT_FLAGS, look.flags);
    if (since(Expansion::wotlk))
    {
        std::uint32_t const progress = has_progress(look.type) ? o.progress : not_on_a_path;
        set_rotation(Field::GAMEOBJECT_PARENTROTATION, o.path_rotation);
        set(Field::GAMEOBJECT_DYNAMIC, o.offer | progress << 16);
        set(Field::GAMEOBJECT_FACTION, look.faction);
        set(Field::GAMEOBJECT_LEVEL, look.level);
        set(Field::GAMEOBJECT_BYTES_1, look.state | std::uint32_t{look.type} << 8 | std::uint32_t{look.artkit} << 16 |
                                           still_wotlk << 24);
        return out;
    }
    set_rotation(Field::GAMEOBJECT_ROTATION, o.rotation);
    set(Field::GAMEOBJECT_STATE, look.state);
    set_float(Field::GAMEOBJECT_POS_X, o.x);
    set_float(Field::GAMEOBJECT_POS_Y, o.y);
    set_float(Field::GAMEOBJECT_POS_Z, o.z);
    set_float(Field::GAMEOBJECT_FACING, o.orientation);
    set(Field::GAMEOBJECT_DYN_FLAGS, o.offer);
    set(Field::GAMEOBJECT_FACTION, look.faction);
    set(Field::GAMEOBJECT_TYPE_ID, look.type);
    set(Field::GAMEOBJECT_LEVEL, look.level);
    set(Field::GAMEOBJECT_ARTKIT, look.artkit);
    set(Field::GAMEOBJECT_ANIMPROGRESS, still);
    return out;
}

template <link::Expansion E>
void write_create_object_head(std::vector<std::uint8_t>& out, PlacedObject const& o, std::uint8_t type)
{
    bool const transport = is_transport(type);
    out.push_back(o.appears ? create_object2 : create_object);
    write_packed_guid(out, o.guid);
    bytes::Writer w{64};
    w.u8(type_game_object);
    if constexpr (E >= Expansion::wotlk)
    {
        w.u16(update_flags(E, transport));
        if (!transport)
        {
            w.u8(0); // the packed GUID of what carries it
            write_place(w, o);
        }
        write_place(w, o);
        w.f32(o.orientation);
        if (transport)
            w.u32(o.time_ms);
        else
            w.f32(0);
        w.u64(pack_rotation(o.rotation));
    }
    else
    {
        w.u8(static_cast<std::uint8_t>(update_flags(E, transport)));
        write_place(w, o);
        w.f32(o.orientation);
        if constexpr (E == Expansion::classic)
            w.u32(1);
        else
            w.u64(o.guid); // its low word, its high word
        if (transport)
            w.u32(o.time_ms);
    }
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
}

template void write_create_object_head<Expansion::classic>(std::vector<std::uint8_t>&, PlacedObject const&, std::uint8_t);
template void write_create_object_head<Expansion::tbc>(std::vector<std::uint8_t>&, PlacedObject const&, std::uint8_t);
template void write_create_object_head<Expansion::wotlk>(std::vector<std::uint8_t>&, PlacedObject const&, std::uint8_t);

template <link::Expansion E>
void write_create_object_block(std::vector<std::uint8_t>& out, PlacedObject const& o, ObjectLook const& look)
{
    write_create_object_head<E>(out, o, look.type);
    write_values(out, object_values(o, look).all());
}

template void write_create_object_block<Expansion::classic>(std::vector<std::uint8_t>&, PlacedObject const&,
                                                            ObjectLook const&);
template void write_create_object_block<Expansion::tbc>(std::vector<std::uint8_t>&, PlacedObject const&,
                                                        ObjectLook const&);
template void write_create_object_block<Expansion::wotlk>(std::vector<std::uint8_t>&, PlacedObject const&,
                                                          ObjectLook const&);

template <link::Expansion E>
void write_object_change(std::vector<std::uint8_t>& out, PlacedObject const& o, ObjectLook const& before,
                         ObjectLook const& now)
{
    auto const old_values = object_values(o, before);
    auto const new_values = object_values(o, now);
    auto old_one = old_values.all().begin();
    auto new_one = new_values.all().begin();
    // Both in ascending order; one that is not among them is 0.
    std::array<IndexedValue, 52> changed{};
    std::size_t count = 0;
    while (old_one != old_values.all().end() || new_one != new_values.all().end())
    {
        if (new_one == new_values.all().end() ||
            (old_one != old_values.all().end() && old_one->index < new_one->index))
            changed[count++] = {(old_one++)->index, 0};
        else if (old_one == old_values.all().end() || new_one->index < old_one->index)
            changed[count++] = *new_one++;
        else
        {
            if (old_one->value != new_one->value)
                changed[count++] = *new_one;
            ++old_one;
            ++new_one;
        }
    }
    write_values_head<E>(out, o.guid);
    write_values(out, std::span{changed}.first(count));
}

template void write_object_change<Expansion::classic>(std::vector<std::uint8_t>&, PlacedObject const&,
                                                      ObjectLook const&, ObjectLook const&);
template void write_object_change<Expansion::tbc>(std::vector<std::uint8_t>&, PlacedObject const&, ObjectLook const&,
                                                  ObjectLook const&);
template void write_object_change<Expansion::wotlk>(std::vector<std::uint8_t>&, PlacedObject const&,
                                                    ObjectLook const&, ObjectLook const&);

cm::expected<ReadObject, std::string> read_create_object_block(std::span<const std::uint8_t> body)
{
    auto const failed = [](std::string_view what) {
        return cm::unexpected("SMSG_UPDATE_OBJECT: an object's block: " + std::string{what});
    };
    auto const expansion = detail::process_expansion();
    bool const wotlk = since(Expansion::wotlk);
    bytes::Reader r{body};
    ReadObject out;
    auto& o = out.object;
    auto const kind = r.u8();
    o.appears = kind == create_object2;
    auto const packed = r.u8();
    for (int i = 0; i < 8; ++i)
        if ((packed >> i & 1) != 0)
            o.guid |= std::uint64_t{r.u8()} << (8 * i);
    auto const type = r.u8();
    auto const update = wotlk ? r.u16() : std::uint16_t{r.u8()};
    if (!r.ok() || (kind != create_object && kind != create_object2) || type != type_game_object)
        return failed("not one");
    bool const transport = (update & flag_transport) != 0;
    if (update != update_flags(expansion, transport))
        return failed("other update flags");
    if (wotlk && !transport)
    {
        if (r.u8() != 0)
            return failed("it rides something");
        for (int i = 0; i < 3; ++i)
            r.f32();
    }
    o.x = r.f32();
    o.y = r.f32();
    o.z = r.f32();
    o.orientation = r.f32();
    if (wotlk && !transport && r.f32() != 0)
        return failed("a corpse's orientation");
    if (!wotlk && (since(Expansion::tbc) ? r.u64() != o.guid : r.u32() != 1))
        return failed("another GUID");
    if (transport)
        o.time_ms = r.u32();
    if (wotlk)
        o.rotation = unpack_rotation(r.u64());

    // The values: a mask of one word holds them all.
    if (r.u8() != 1 || !r.ok())
        return failed("other mask blocks");
    auto const mask = r.u32();
    std::array<std::uint32_t, 32> values{};
    for (std::size_t i = 0; i < values.size(); ++i)
        if ((mask >> i & 1) != 0)
            values[i] = r.u32();
    if (!r.ok())
        return failed("cut short");
    auto const take = [&](Field field, std::size_t offset = 0) {
        auto const at = slot(field);
        return at ? std::exchange(values[at->position + offset], 0U) : 0U;
    };
    auto const take_float = [&](Field field, std::size_t offset = 0) {
        return std::bit_cast<float>(take(field, offset));
    };
    auto const take_rotation = [&](Field field) {
        std::array<float, 4> p{};
        for (std::size_t i = 0; i < p.size(); ++i)
            p[i] = take_float(field, i);
        return rotation(p);
    };
    auto const guid = take(Field::OBJECT_FIELD_GUID) | std::uint64_t{take(Field::OBJECT_FIELD_GUID, 1)} << 32;
    if (guid != o.guid || take(Field::OBJECT_FIELD_TYPE) != object_type_mask)
        return failed("another object's values");
    auto& look = out.look;
    look.entry = take(Field::OBJECT_FIELD_ENTRY);
    look.scale = take_float(Field::OBJECT_FIELD_SCALE_X);
    look.display = take(Field::GAMEOBJECT_DISPLAYID);
    look.flags = take(Field::GAMEOBJECT_FLAGS);
    look.faction = take(Field::GAMEOBJECT_FACTION);
    look.level = take(Field::GAMEOBJECT_LEVEL);
    if (wotlk)
    {
        o.path_rotation = take_rotation(Field::GAMEOBJECT_PARENTROTATION);
        auto const dynamic = take(Field::GAMEOBJECT_DYNAMIC);
        o.offer = static_cast<std::uint16_t>(dynamic);
        auto const bytes = take(Field::GAMEOBJECT_BYTES_1);
        look.state = static_cast<std::uint8_t>(bytes);
        look.type = static_cast<std::uint8_t>(bytes >> 8);
        look.artkit = static_cast<std::uint8_t>(bytes >> 16);
        if (has_progress(look.type))
            o.progress = static_cast<std::uint16_t>(dynamic >> 16);
        if (bytes >> 24 != still_wotlk || (!has_progress(look.type) && dynamic >> 16 != not_on_a_path))
            return failed("in movement");
    }
    else
    {
        o.rotation = take_rotation(Field::GAMEOBJECT_ROTATION);
        look.state = static_cast<std::uint8_t>(take(Field::GAMEOBJECT_STATE));
        look.type = static_cast<std::uint8_t>(take(Field::GAMEOBJECT_TYPE_ID));
        look.artkit = static_cast<std::uint8_t>(take(Field::GAMEOBJECT_ARTKIT));
        o.offer = static_cast<std::uint16_t>(take(Field::GAMEOBJECT_DYN_FLAGS));
        if (take(Field::GAMEOBJECT_ANIMPROGRESS) != still)
            return failed("in movement");
        // Its place, told a second time.
        bool const same = take_float(Field::GAMEOBJECT_POS_X) == o.x && take_float(Field::GAMEOBJECT_POS_Y) == o.y &&
                          take_float(Field::GAMEOBJECT_POS_Z) == o.z &&
                          take_float(Field::GAMEOBJECT_FACING) == o.orientation;
        if (!same)
            return failed("two places");
    }
    if (is_transport(look.type) != transport)
        return failed("another type's flags");
    if (std::ranges::any_of(values, [](std::uint32_t v) { return v != 0; }))
        return failed("other values");
    out.size = r.position();
    return out;
}

cm::expected<ObjectQuery, std::string> read_object_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ObjectQuery query;
    query.entry = r.u32();
    query.guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_GAMEOBJECT_QUERY: not 12 bytes"});
    return query;
}

std::vector<std::uint8_t> write_object_query(ObjectQuery const& query)
{
    bytes::Writer w{12};
    w.u32(query.entry);
    w.u64(query.guid);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_object_query_response(ObjectAnswer const& a)
{
    if ((a.entry & unknown_mark) != 0)
        return cm::unexpected("SMSG_GAMEOBJECT_QUERY_RESPONSE: the entry " + std::to_string(a.entry) +
                              " is too large");
    bytes::Writer w{160 + a.name.size() + a.icon.size() + a.opening.size() + a.closing.size()};
    if (!a.known)
    {
        w.u32(a.entry | unknown_mark);
        return std::move(w).take();
    }
    w.u32(a.entry);
    w.u32(a.type);
    w.u32(a.display);
    auto const most = max_name_text();
    w.cstring(fit(a.name, most));
    for (int i = 0; i < 3; ++i)
        w.u8(0);
    w.cstring(fit(a.icon, most));
    if (since(Expansion::tbc))
    {
        w.cstring(fit(a.opening, most));
        w.cstring(fit(a.closing, most));
    }
    for (auto const field : a.fields)
        w.u32(field);
    if (since(Expansion::tbc))
        w.f32(a.size);
    if (since(Expansion::wotlk))
        for (auto const item : a.quest_items)
            w.u32(item);
    if (!w.ok())
        return cm::unexpected("SMSG_GAMEOBJECT_QUERY_RESPONSE: the texts of " + std::to_string(a.entry) +
                              " cannot be written");
    return std::move(w).take();
}

cm::expected<ObjectAnswer, std::string> read_object_query_response(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ObjectAnswer a;
    a.entry = r.u32();
    if (r.ok() && (a.entry & unknown_mark) != 0)
    {
        a.entry &= ~unknown_mark;
        a.known = false;
        if (!r.at_end())
            return cm::unexpected(std::string{"SMSG_GAMEOBJECT_QUERY_RESPONSE: bytes after an unknown object"});
        return a;
    }
    auto const longest_text = max_name_text();
    a.type = r.u32();
    a.display = r.u32();
    a.name = std::string{r.cstring(longest_text)};
    for (int i = 0; i < 3; ++i)
        r.cstring(longest_text);
    a.icon = std::string{r.cstring(longest_text)};
    if (since(Expansion::tbc))
    {
        a.opening = std::string{r.cstring(longest_text)};
        a.closing = std::string{r.cstring(longest_text)};
    }
    for (auto& field : a.fields)
        field = r.u32();
    if (since(Expansion::tbc))
        a.size = r.f32();
    if (since(Expansion::wotlk))
        for (auto& item : a.quest_items)
            item = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_GAMEOBJECT_QUERY_RESPONSE: not as written"});
    return a;
}

cm::expected<std::uint64_t, std::string> read_object_use(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_GAMEOBJ_USE: not a GUID"});
    return guid;
}

std::vector<std::uint8_t> write_object_guid(std::uint64_t guid)
{
    bytes::Writer w{8};
    w.u64(guid);
    return std::move(w).take();
}

cm::expected<PageQuery, std::string> read_page_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    PageQuery query;
    query.page = r.u32();
    // 1.12.1: with or without what is read.
    if (!(before(Expansion::tbc) && r.ok() && r.at_end()))
        query.read = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_PAGE_TEXT_QUERY: not a page and a GUID"});
    return query;
}

std::vector<std::uint8_t> write_page_query(PageQuery const& query)
{
    bytes::Writer w{12};
    w.u32(query.page);
    w.u64(query.read);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_page(std::uint32_t page, std::string_view text, std::uint32_t next)
{
    text = fit(first_string(text), max_page_text());
    bytes::Writer w{9 + text.size()};
    w.u32(page);
    w.cstring(text);
    w.u32(next);
    return std::move(w).take();
}

cm::expected<PageAnswer, std::string> read_page(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    PageAnswer a;
    a.page = r.u32();
    a.text = std::string{r.cstring(body.size())};
    a.next = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_PAGE_TEXT_QUERY_RESPONSE: not as written"});
    return a;
}

} // namespace cm::client
