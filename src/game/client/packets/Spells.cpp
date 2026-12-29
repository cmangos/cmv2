// SPDX-License-Identifier: MIT
#include "game/client/packets/Spells.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>

#include <algorithm>
#include <bit>
#include <cmath>

namespace cm::client
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

Expansion version() noexcept
{
    if (since(Expansion::wotlk))
        return Expansion::wotlk;
    return since(Expansion::tbc) ? Expansion::tbc : Expansion::classic;
}

constexpr std::size_t text_size = 128;
constexpr std::uint8_t aim_follows = 0x02;
constexpr std::uint32_t object_bits_classic = 0x8A02;
constexpr std::uint32_t object_bits = 0x18A02;
constexpr std::uint32_t item_bits = target_flag::item | target_flag::trade_item;
constexpr std::uint8_t classic_done = 0;
constexpr std::uint8_t classic_refused = 2;
constexpr std::uint32_t held_bit = 0x80000000;
constexpr std::size_t rune_count = 6;
constexpr std::size_t most_runes = 8;

template <std::unsigned_integral T>
void put(Bytes& out, T value)
{
    for (std::size_t i = 0; i < sizeof(T); ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void put(Bytes& out, float value)
{
    put(out, std::bit_cast<std::uint32_t>(value));
}
// Whom a packet is about: whole in 1.12.1, packed since.
void put_unit(Bytes& out, std::uint64_t guid)
{
    if (before(Expansion::tbc))
        put(out, guid);
    else
        write_packed_guid(out, guid);
}
// A spell's id, two bytes before 3.3.5a. False: it does not fit.
[[nodiscard]] bool put_spell(Bytes& out, std::uint32_t spell)
{
    if (since(Expansion::wotlk))
        put(out, spell);
    else if (spell > 0xFFFF)
        return false;
    else
        put(out, static_cast<std::uint16_t>(spell));
    return true;
}
cm::unexpected<std::string> too_big(char const* packet)
{
    return cm::unexpected(std::string{packet} + ": a spell above 65535");
}
cm::unexpected<std::string> not_here(char const* packet)
{
    return cm::unexpected(std::string{packet} + ": this version has not got it");
}

template <class T>
cm::expected<T, std::string> whole(bytes::Reader const& r, T value, char const* name)
{
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{name} + ": not its size");
    return value;
}

void put_place(Bytes& out, SpellPlace const& place)
{
    if (since(Expansion::wotlk))
        write_packed_guid(out, place.transport);
    put(out, place.x);
    put(out, place.y);
    put(out, place.z);
}
SpellPlace place_of(bytes::Reader& r)
{
    SpellPlace place;
    if (since(Expansion::wotlk))
        place.transport = read_packed_guid(r);
    place.x = r.f32();
    place.y = r.f32();
    place.z = r.f32();
    return place;
}
bool finite(SpellPlace const& place)
{
    return std::isfinite(place.x) && std::isfinite(place.y) && std::isfinite(place.z);
}

void put_targets(Bytes& out, SpellTargets const& targets)
{
    bool const classic = before(Expansion::tbc);
    if (classic)
        put(out, static_cast<std::uint16_t>(targets.mask));
    else
        put(out, targets.mask);
    if ((targets.mask & (classic ? object_bits_classic : object_bits)) != 0)
        write_packed_guid(out, targets.object);
    if ((targets.mask & item_bits) != 0)
        write_packed_guid(out, targets.item);
    if ((targets.mask & target_flag::from_place) != 0)
        put_place(out, targets.from);
    if ((targets.mask & target_flag::to_place) != 0)
        put_place(out, targets.to);
    if ((targets.mask & target_flag::text) != 0)
        for (std::size_t i = 0; i < text_size; ++i)
            out.push_back(i < targets.text.size() ? static_cast<std::uint8_t>(targets.text[i]) : std::uint8_t{0});
}
SpellTargets targets_of(bytes::Reader& r)
{
    bool const classic = before(Expansion::tbc);
    SpellTargets out;
    out.mask = classic ? r.u16() : r.u32();
    if ((out.mask & (classic ? object_bits_classic : object_bits)) != 0)
        out.object = read_packed_guid(r);
    if ((out.mask & item_bits) != 0)
        out.item = read_packed_guid(r);
    if ((out.mask & target_flag::from_place) != 0)
        out.from = place_of(r);
    if ((out.mask & target_flag::to_place) != 0)
        out.to = place_of(r);
    if ((out.mask & target_flag::text) != 0)
    {
        for (auto const c : r.bytes(text_size))
            out.text.push_back(static_cast<char>(c));
        out.text.resize(std::min(out.text.find('\0'), out.text.size()));
    }
    return out;
}

// What a client says of the end of a request: the flags of 3.3.5a, the targets, the aim.
cm::expected<void, std::string> read_end(bytes::Reader& r, CastRequest& cast, char const* name)
{
    std::uint8_t const flags = since(Expansion::wotlk) ? r.u8() : std::uint8_t{0};
    cast.targets = targets_of(r);
    if (!finite(cast.targets.from) || !finite(cast.targets.to))
        return cm::unexpected(std::string{name} + ": a place that is none");
    if ((flags & aim_follows) == 0)
        return {};
    MissileAim aim;
    aim.pitch = r.f32();
    aim.speed = r.f32();
    if (!std::isfinite(aim.pitch) || !std::isfinite(aim.speed))
        return cm::unexpected(std::string{name} + ": an aim that is none");
    if (r.u8() != 0)
    {
        static_cast<void>(r.u32()); // MSG_MOVE_STOP
        Moved moved;
        moved.guid = read_packed_guid(r);
        auto movement = read_movement_info(r);
        if (!movement)
            return cm::unexpected(std::string{name} + ": " + movement.error());
        moved.movement = *movement;
        aim.movement = moved;
    }
    cast.aim = aim;
    return {};
}
void put_end(Bytes& out, CastRequest const& cast)
{
    if (since(Expansion::wotlk))
        out.push_back(cast.aim ? aim_follows : std::uint8_t{0});
    put_targets(out, cast.targets);
    if (before(Expansion::wotlk) || !cast.aim)
        return;
    put(out, cast.aim->pitch);
    put(out, cast.aim->speed);
    out.push_back(cast.aim->movement ? 1 : 0);
    if (cast.aim->movement)
    {
        put(out, std::uint32_t{0x0B7});
        write_packed_guid(out, cast.aim->movement->guid);
        write_movement_info(out, cast.aim->movement->movement);
    }
}

void put_head(Bytes& out, CastHead const& head, bool go)
{
    write_packed_guid(out, head.source);
    write_packed_guid(out, head.caster);
    if (since(Expansion::wotlk))
    {
        out.push_back(head.count);
        put(out, head.spell);
        put(out, head.flags);
        return;
    }
    put(out, head.spell);
    if (!go && since(Expansion::tbc))
        out.push_back(head.count);
    put(out, static_cast<std::uint16_t>(head.flags));
}
CastHead head_of(bytes::Reader& r, bool go)
{
    CastHead head;
    head.source = read_packed_guid(r);
    head.caster = read_packed_guid(r);
    if (since(Expansion::wotlk))
    {
        head.count = r.u8();
        head.spell = r.u32();
        head.flags = r.u32();
        return head;
    }
    head.spell = r.u32();
    if (!go && since(Expansion::tbc))
        head.count = r.u8();
    head.flags = r.u16();
    return head;
}

// The flags as they go: a part that is there says so, one that is not does not. `also`: those of the parts one of the two
// packets has alone; in the other, they are flags like any other.
template <class Packet>
std::uint32_t flags_of(Packet const& packet, std::uint32_t also)
{
    auto flags = packet.head.flags & ~(cast_flag::ammunition | cast_flag::power | cast_flag::runes | also);
    flags |= packet.ammunition ? cast_flag::ammunition : 0;
    if (before(Expansion::wotlk))
        return flags & 0xFFFF;
    flags |= packet.power_left ? cast_flag::power : 0;
    flags |= packet.runes ? cast_flag::runes : 0;
    return flags;
}

bool fits(std::optional<RunesUsed> const& runes)
{
    return !runes || (runes->before < (1U << rune_count) && runes->after < (1U << rune_count) &&
                      runes->back.size() == static_cast<std::size_t>(std::popcount(static_cast<std::uint8_t>(runes->before & ~runes->after))));
}
template <class Packet>
void put_power_and_runes(Bytes& out, Packet const& packet)
{
    if (before(Expansion::wotlk))
        return;
    if (packet.power_left)
        put(out, *packet.power_left);
    if (packet.runes)
    {
        out.push_back(packet.runes->before);
        out.push_back(packet.runes->after);
        out.insert(out.end(), packet.runes->back.begin(), packet.runes->back.end());
    }
}
template <class Packet>
void read_power_and_runes(bytes::Reader& r, Packet& packet)
{
    if (before(Expansion::wotlk))
        return;
    if ((packet.head.flags & cast_flag::power) != 0)
        packet.power_left = r.u32();
    if ((packet.head.flags & cast_flag::runes) != 0)
    {
        RunesUsed runes;
        runes.before = r.u8();
        runes.after = r.u8();
        for (std::size_t i = 0; i < rune_count; ++i)
            if (((runes.before & ~runes.after) >> i & 1) != 0)
                runes.back.push_back(r.u8());
        packet.runes = std::move(runes);
    }
}
void put_ammunition(Bytes& out, std::optional<Ammunition> const& ammunition)
{
    if (!ammunition)
        return;
    put(out, ammunition->display);
    put(out, ammunition->inventory_type);
}
std::optional<Ammunition> ammunition_of(bytes::Reader& r, std::uint32_t flags)
{
    if ((flags & cast_flag::ammunition) == 0)
        return std::nullopt;
    Ammunition out;
    out.display = r.u32();
    out.inventory_type = r.u32();
    return out;
}
void put_pair(Bytes& out, std::pair<std::uint32_t, std::uint32_t> const& pair)
{
    put(out, pair.first);
    put(out, pair.second);
}
std::pair<std::uint32_t, std::uint32_t> pair_of(bytes::Reader& r)
{
    auto const first = r.u32();
    return {first, r.u32()};
}

} // namespace

cm::expected<CastRequest, std::string> read_cast_spell(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    CastRequest out;
    if (since(Expansion::wotlk))
    {
        out.count = r.u8();
        out.spell = r.u32();
    }
    else
    {
        out.spell = r.u32();
        if (since(Expansion::tbc))
            out.count = r.u8();
    }
    if (auto const done = read_end(r, out, "CMSG_CAST_SPELL"); !done)
        return cm::unexpected(done.error());
    return whole(r, std::move(out), "CMSG_CAST_SPELL");
}

cm::expected<ItemUse, std::string> read_use_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemUse out;
    out.bag = r.u8();
    out.slot = r.u8();
    if (since(Expansion::wotlk))
    {
        out.cast.count = r.u8();
        out.cast.spell = r.u32();
        out.item = r.u64();
        out.glyph = r.u32();
    }
    else
    {
        out.which = r.u8();
        if (since(Expansion::tbc))
        {
            out.cast.count = r.u8();
            out.item = r.u64();
        }
    }
    if (auto const done = read_end(r, out.cast, "CMSG_USE_ITEM"); !done)
        return cm::unexpected(done.error());
    return whole(r, std::move(out), "CMSG_USE_ITEM");
}

cm::expected<CastCancel, std::string> read_cancel_cast(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    CastCancel out;
    if (since(Expansion::wotlk))
        out.count = r.u8();
    out.spell = r.u32();
    return whole(r, out, "CMSG_CANCEL_CAST");
}

cm::expected<std::uint32_t, std::string> read_cancel_spell(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const spell = r.u32();
    return whole(r, spell, "the spell to cancel");
}

std::vector<std::uint8_t> write_cast_spell(CastRequest const& request)
{
    Bytes out;
    if (since(Expansion::wotlk))
        out.push_back(request.count);
    put(out, request.spell);
    if (since(Expansion::tbc) && before(Expansion::wotlk))
        out.push_back(request.count);
    put_end(out, request);
    return out;
}

std::vector<std::uint8_t> write_use_item(ItemUse const& use)
{
    Bytes out{use.bag, use.slot};
    if (since(Expansion::wotlk))
    {
        out.push_back(use.cast.count);
        put(out, use.cast.spell);
        put(out, use.item);
        put(out, use.glyph);
    }
    else
    {
        out.push_back(use.which);
        if (since(Expansion::tbc))
        {
            out.push_back(use.cast.count);
            put(out, use.item);
        }
    }
    put_end(out, use.cast);
    return out;
}

std::vector<std::uint8_t> write_cancel_cast(CastCancel const& cancel)
{
    Bytes out;
    if (since(Expansion::wotlk))
        out.push_back(cancel.count);
    put(out, cancel.spell);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_spell_start(SpellStart const& start)
{
    if (!fits(start.runes))
        return cm::unexpected(std::string{"SMSG_SPELL_START: runes that do not fit"});
    bool const immunity = start.immunity && since(Expansion::wotlk);
    auto head = start.head;
    head.flags = flags_of(start, cast_flag::immunity) | (immunity ? cast_flag::immunity : 0);
    Bytes out;
    put_head(out, head, false);
    put(out, start.cast_ms);
    put_targets(out, start.targets);
    put_power_and_runes(out, start);
    put_ammunition(out, start.ammunition);
    if (immunity)
        put_pair(out, *start.immunity);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_spell_go(SpellGo const& go)
{
    if (go.hits.size() > 255 || go.misses.size() > 255)
        return cm::unexpected(std::string{"SMSG_SPELL_GO: more than 255 targets"});
    if (!fits(go.runes))
        return cm::unexpected(std::string{"SMSG_SPELL_GO: runes that do not fit"});
    bool const wotlk = since(Expansion::wotlk);
    auto head = go.head;
    head.flags = flags_of(go, cast_flag::flight | cast_flag::chain);
    if (wotlk)
        head.flags |= (go.flight ? cast_flag::flight : 0) | (go.chain ? cast_flag::chain : 0);
    Bytes out;
    put_head(out, head, true);
    if (since(Expansion::tbc))
        put(out, go.server_ms);
    out.push_back(static_cast<std::uint8_t>(go.hits.size()));
    for (auto const hit : go.hits)
        put(out, hit);
    out.push_back(static_cast<std::uint8_t>(go.misses.size()));
    for (auto const& miss : go.misses)
    {
        put(out, miss.target);
        out.push_back(static_cast<std::uint8_t>(miss.why));
        if (miss.why == Miss::reflected)
            out.push_back(miss.reflected);
    }
    put_targets(out, go.targets);
    put_power_and_runes(out, go);
    if (wotlk && go.flight)
    {
        put(out, go.flight->first);
        put(out, go.flight->second);
    }
    put_ammunition(out, go.ammunition);
    if (wotlk && go.chain)
        put_pair(out, *go.chain);
    if (wotlk && (go.targets.mask & target_flag::to_place) != 0)
        out.push_back(go.place_number);
    return out;
}

cm::expected<SpellStart, std::string> read_spell_start(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    SpellStart out;
    out.head = head_of(r, false);
    out.cast_ms = r.u32();
    out.targets = targets_of(r);
    read_power_and_runes(r, out);
    out.ammunition = ammunition_of(r, out.head.flags);
    if (since(Expansion::wotlk) && (out.head.flags & cast_flag::immunity) != 0)
        out.immunity = pair_of(r);
    return whole(r, std::move(out), "SMSG_SPELL_START");
}

cm::expected<SpellGo, std::string> read_spell_go(std::span<const std::uint8_t> body)
{
    bool const wotlk = since(Expansion::wotlk);
    bytes::Reader r{body};
    SpellGo out;
    out.head = head_of(r, true);
    if (since(Expansion::tbc))
        out.server_ms = r.u32();
    for (auto left = r.u8(); left > 0 && r.ok(); --left)
        out.hits.push_back(r.u64());
    for (auto left = r.u8(); left > 0 && r.ok(); --left)
    {
        SpellMiss miss;
        miss.target = r.u64();
        miss.why = static_cast<Miss>(r.u8());
        if (miss.why == Miss::reflected)
            miss.reflected = r.u8();
        out.misses.push_back(miss);
    }
    out.targets = targets_of(r);
    read_power_and_runes(r, out);
    if (wotlk && (out.head.flags & cast_flag::flight) != 0)
    {
        auto const pitch = r.f32();
        out.flight = {pitch, r.u32()};
    }
    out.ammunition = ammunition_of(r, out.head.flags);
    if (wotlk && (out.head.flags & cast_flag::chain) != 0)
        out.chain = pair_of(r);
    if (wotlk && (out.targets.mask & target_flag::to_place) != 0)
        out.place_number = r.u8();
    return whole(r, std::move(out), "SMSG_SPELL_GO");
}

std::vector<std::uint8_t> write_cast_refused(std::uint32_t spell, std::uint8_t count, spells::Refusal const& why)
{
    auto const reason = spells::told_as(why.result, version());
    Bytes out;
    if (since(Expansion::wotlk))
        out.push_back(count);
    put(out, spell);
    if (before(Expansion::tbc))
        out.push_back(classic_refused);
    out.push_back(reason);
    if (since(Expansion::tbc) && before(Expansion::wotlk))
        out.push_back(count);
    if (!spells::number_of(why.result, version()))
        return out;
    if (why.first)
        put(out, *why.first);
    if (why.first && why.second)
        put(out, *why.second);
    return out;
}

std::optional<std::vector<std::uint8_t>> write_cast_done(std::uint32_t spell)
{
    if (since(Expansion::tbc))
        return std::nullopt;
    Bytes out;
    put(out, spell);
    out.push_back(classic_done);
    return out;
}

std::vector<std::uint8_t> write_spell_failure(std::uint64_t caster, std::uint32_t spell, std::uint8_t count, spells::CastResult why)
{
    Bytes out;
    put_unit(out, caster);
    if (since(Expansion::wotlk))
        out.push_back(count);
    put(out, spell);
    out.push_back(spells::told_as(why, version()));
    return out;
}

std::vector<std::uint8_t> write_spell_failed_other(std::uint64_t caster, std::uint32_t spell, std::uint8_t count,
                                                   spells::CastResult why)
{
    if (since(Expansion::wotlk))
        return write_spell_failure(caster, spell, count, why);
    Bytes out;
    put_unit(out, caster);
    put(out, spell);
    return out;
}

std::vector<std::uint8_t> write_spell_delayed(std::uint64_t caster, std::uint32_t ms)
{
    Bytes out;
    put_unit(out, caster);
    put(out, ms);
    return out;
}

std::vector<std::uint8_t> write_channel_start(std::uint64_t caster, std::uint32_t spell, std::uint32_t ms)
{
    Bytes out;
    if (since(Expansion::tbc))
        write_packed_guid(out, caster);
    put(out, spell);
    put(out, ms);
    return out;
}

std::vector<std::uint8_t> write_channel_update(std::uint64_t caster, std::uint32_t ms_left)
{
    Bytes out;
    if (since(Expansion::tbc))
        write_packed_guid(out, caster);
    put(out, ms_left);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_resume_cast_bar(std::uint64_t caster, std::uint64_t target,
                                                                           std::uint32_t spell, std::uint32_t ms_left,
                                                                           std::uint32_t ms_in_all)
{
    if (before(Expansion::wotlk))
        return not_here("SMSG_RESUME_CAST_BAR");
    Bytes out;
    write_packed_guid(out, caster);
    write_packed_guid(out, target);
    put(out, spell);
    put(out, ms_left);
    put(out, ms_in_all);
    return out;
}

std::vector<std::uint8_t> write_cancel_auto_repeat(std::uint64_t unit)
{
    Bytes out;
    if (since(Expansion::wotlk))
        write_packed_guid(out, unit);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_combo_points(std::uint64_t target, std::uint8_t points)
{
    if (before(Expansion::tbc))
        return not_here("SMSG_UPDATE_COMBO_POINTS");
    Bytes out;
    write_packed_guid(out, target);
    out.push_back(points);
    return out;
}

std::vector<std::uint8_t> write_spell_cooldowns(std::uint64_t whose, std::uint8_t flags, std::span<const SpellCooldown> cooldowns)
{
    Bytes out;
    put(out, whose);
    if (since(Expansion::tbc))
        out.push_back(since(Expansion::wotlk) ? flags : static_cast<std::uint8_t>(flags & cooldown_flag::with_global));
    for (auto const& cooldown : cooldowns)
    {
        put(out, cooldown.spell);
        put(out, cooldown.ms);
    }
    return out;
}

std::vector<std::uint8_t> write_cooldown_event(std::uint32_t spell, std::uint64_t whose)
{
    Bytes out;
    put(out, spell);
    put(out, whose);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_modify_cooldown(std::uint32_t spell, std::uint64_t whose, std::int32_t ms)
{
    if (before(Expansion::wotlk))
        return not_here("SMSG_MODIFY_COOLDOWN");
    auto out = write_cooldown_event(spell, whose);
    put(out, static_cast<std::uint32_t>(ms));
    return out;
}

std::vector<std::uint8_t> write_item_cooldown(std::uint64_t item, std::uint32_t spell)
{
    Bytes out;
    put(out, item);
    put(out, spell);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_spell_book(std::span<const std::uint32_t> spells,
                                                                      std::span<const CooldownLeft> cooldowns)
{
    constexpr auto name = "SMSG_INITIAL_SPELLS";
    if (spells.size() > 0xFFFF || cooldowns.size() > 0xFFFF)
        return cm::unexpected(std::string{name} + ": too many spells");
    Bytes out{0};
    put(out, static_cast<std::uint16_t>(spells.size()));
    for (auto const spell : spells)
    {
        if (!put_spell(out, spell))
            return too_big(name);
        put(out, std::uint16_t{0});
    }
    put(out, static_cast<std::uint16_t>(cooldowns.size()));
    for (auto const& cooldown : cooldowns)
    {
        if (!put_spell(out, cooldown.spell))
            return too_big(name);
        put(out, cooldown.item);
        put(out, cooldown.category);
        // A held one: a time that has no meaning, and the bit.
        put(out, cooldown.held ? 1U : cooldown.ms);
        put(out, cooldown.held ? held_bit : std::min(cooldown.category_ms, held_bit - 1));
    }
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_learned_spell(std::uint32_t spell)
{
    if (before(Expansion::wotlk) && spell > 0xFFFF)
        return too_big("SMSG_LEARNED_SPELL");
    Bytes out;
    put(out, spell);
    if (since(Expansion::wotlk))
        put(out, std::uint16_t{0});
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_superceded_spell(std::uint32_t old_rank, std::uint32_t new_rank)
{
    Bytes out;
    if (!put_spell(out, old_rank) || !put_spell(out, new_rank))
        return too_big("SMSG_SUPERCEDED_SPELL");
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_removed_spell(std::uint32_t spell)
{
    Bytes out;
    if (!put_spell(out, spell))
        return too_big("SMSG_REMOVED_SPELL");
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_unlearn_spells(std::span<const std::uint32_t> spells)
{
    if (before(Expansion::tbc))
        return not_here("SMSG_SEND_UNLEARN_SPELLS");
    Bytes out;
    put(out, static_cast<std::uint32_t>(spells.size()));
    for (auto const spell : spells)
        put(out, spell);
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_spell_modifier(std::uint8_t bit, std::uint8_t op, std::int32_t total)
{
    if (bit >= (since(Expansion::wotlk) ? 96 : 64) || op >= (since(Expansion::tbc) ? 31 : 29))
        return cm::unexpected(std::string{"SMSG_SET_SPELL_MODIFIER: past the client's table"});
    Bytes out{bit, op};
    put(out, static_cast<std::uint32_t>(total));
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_resync_runes(std::span<const RuneState> runes)
{
    if (before(Expansion::wotlk))
        return not_here("SMSG_RESYNC_RUNES");
    if (runes.size() > most_runes)
        return cm::unexpected(std::string{"SMSG_RESYNC_RUNES: too many runes"});
    Bytes out;
    put(out, static_cast<std::uint32_t>(runes.size()));
    for (auto const& rune : runes)
    {
        out.push_back(rune.kind);
        out.push_back(rune.back);
    }
    return out;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_convert_rune(std::uint8_t which, std::uint8_t kind)
{
    if (before(Expansion::wotlk))
        return not_here("SMSG_CONVERT_RUNE");
    if (which >= most_runes)
        return cm::unexpected(std::string{"SMSG_CONVERT_RUNE: no such rune"});
    return Bytes{which, kind};
}

cm::expected<std::vector<std::uint8_t>, std::string> write_add_rune_power(std::uint32_t runes)
{
    if (before(Expansion::wotlk))
        return not_here("SMSG_ADD_RUNE_POWER");
    Bytes out;
    put(out, runes);
    return out;
}

} // namespace cm::client
