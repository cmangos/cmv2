// SPDX-License-Identifier: MIT
#include "game/client/packets/Combat.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bit>

namespace cm::client
{

namespace
{

constexpr std::uint32_t debug_follows = 0x01;
constexpr std::uint32_t absorbed_follows = strike_flag::all_absorbed | strike_flag::partly_absorbed;
constexpr std::uint32_t resisted_follows = strike_flag::all_resisted | strike_flag::partly_resisted;
constexpr std::size_t line_size = 12;

// The same up to 0x20; then 3.3.5a put "partly absorbed" and "partly resisted" between the others.
constexpr std::uint32_t old_same = 0x3F;
constexpr std::uint32_t old_all_resisted = 0x40;
constexpr std::uint32_t old_critical = 0x80;
constexpr std::uint32_t to_old(std::uint32_t flags) noexcept
{
    return (flags & old_same) | ((flags & strike_flag::all_resisted) != 0 ? old_all_resisted : 0) |
           ((flags >> 2U) & ~(old_critical - 1U));
}
constexpr std::uint32_t of_old(std::uint32_t flags) noexcept
{
    return (flags & old_same) | ((flags & old_all_resisted) != 0 ? strike_flag::all_resisted : 0) |
           ((flags & ~(old_critical - 1U)) << 2U);
}
// 1.12.1: the flag of two players and the one above it have each other's place.
std::uint32_t in_place(std::uint32_t old) noexcept
{
    constexpr std::uint32_t both = 0x20000;
    if (since(Expansion::tbc))
        return old;
    return (old & ~(both | both << 1U)) | (old & both) << 1U | (old >> 1U & both);
}
static_assert(to_old(strike_flag::critical) == 0x80 && to_old(strike_flag::crushing) == 0x8000 &&
              of_old(0x4702) == (strike_flag::glancing | strike_flag::table_dodge | strike_flag::table_parry | strike_flag::table_block | 2U));

void put_guid(bytes::Writer& w, std::uint64_t guid)
{
    std::vector<std::uint8_t> packed;
    write_packed_guid(packed, guid);
    w.bytes(packed);
}

constexpr std::uint8_t number_of(std::uint8_t schools) noexcept
{
    return schools == 0 ? std::uint8_t{0} : static_cast<std::uint8_t>(std::countr_zero(schools));
}
// False: a number no school has.
bool take_school(std::uint32_t value, std::uint8_t& schools) noexcept
{
    if (since(Expansion::tbc))
    {
        schools = static_cast<std::uint8_t>(value);
        return value <= 0x7F;
    }
    schools = value < 7 ? static_cast<std::uint8_t>(1U << value) : std::uint8_t{0};
    return value < 7;
}
std::uint8_t give_school(std::uint8_t schools) noexcept
{
    return since(Expansion::tbc) ? schools : number_of(schools);
}

cm::unexpected<std::string> wrong(char const* name)
{
    return cm::unexpected(std::string{name} + ": not its size, or not what a server sends");
}

// The flags that say what follows, when what follows is there.
std::uint32_t completed(Strike const& strike) noexcept
{
    auto flags = strike.flags & ~debug_follows;
    if ((flags & absorbed_follows) == 0 && std::ranges::any_of(strike.lines, [](StrikeLine const& l) { return l.absorbed != 0; }))
        flags |= strike.total == 0 ? strike_flag::all_absorbed : strike_flag::partly_absorbed;
    if ((flags & resisted_follows) == 0 && std::ranges::any_of(strike.lines, [](StrikeLine const& l) { return l.resisted != 0; }))
        flags |= std::ranges::all_of(strike.lines, [](StrikeLine const& l) { return l.damage == 0; }) ? strike_flag::all_resisted
                                                                                                     : strike_flag::partly_resisted;
    if (strike.blocked != 0)
        flags |= strike_flag::blocked;
    if (strike.rage)
        flags |= strike_flag::rage;
    else
        flags &= ~strike_flag::rage;
    return flags;
}

} // namespace

Opcode opcode_of(SwingRefusal refusal) noexcept
{
    switch (refusal)
    {
    case SwingRefusal::not_in_range: return Opcode::SMSG_ATTACKSWING_NOTINRANGE;
    case SwingRefusal::bad_facing: return Opcode::SMSG_ATTACKSWING_BADFACING;
    case SwingRefusal::dead_target: return Opcode::SMSG_ATTACKSWING_DEADTARGET;
    case SwingRefusal::cant_attack: break;
    }
    return Opcode::SMSG_ATTACKSWING_CANT_ATTACK;
}

std::vector<std::uint8_t> write_attack_start(Fighters const& units)
{
    bytes::Writer w{16};
    w.u64(units.attacker);
    w.u64(units.victim);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_attack_stop(AttackStop const& stop)
{
    bytes::Writer w{22};
    put_guid(w, stop.units.attacker);
    put_guid(w, stop.units.victim);
    w.u32(stop.attacker_died ? 1 : 0);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_attack_swing(std::uint64_t whom)
{
    bytes::Writer w{8};
    w.u64(whom);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_set_sheathed(std::uint32_t state)
{
    bytes::Writer w{4};
    w.u32(state);
    return std::move(w).take();
}

cm::expected<std::uint8_t, std::string> read_set_sheathed(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const state = r.u32();
    if (!r.ok() || !r.at_end() || state > 2)
        return wrong("CMSG_SETSHEATHED");
    return static_cast<std::uint8_t>(state);
}

cm::expected<std::uint64_t, std::string> read_attack_swing(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const whom = r.u64();
    if (!r.at_end())
        return wrong("CMSG_ATTACKSWING");
    return whom;
}

cm::expected<Fighters, std::string> read_attack_start(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Fighters units;
    units.attacker = r.u64();
    units.victim = r.u64();
    if (!r.at_end())
        return wrong("SMSG_ATTACKSTART");
    return units;
}

cm::expected<AttackStop, std::string> read_attack_stop(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    AttackStop stop;
    stop.units.attacker = read_packed_guid(r);
    stop.units.victim = read_packed_guid(r);
    auto const died = r.u32();
    if (!r.at_end() || died > 1)
        return wrong("SMSG_ATTACKSTOP");
    stop.attacker_died = died != 0;
    return stop;
}

std::size_t most_strike_lines() noexcept
{
    return since(Expansion::wotlk) ? 2 : 5;
}

cm::expected<std::vector<std::uint8_t>, std::string> write_strike(Strike const& strike)
{
    if (strike.lines.empty() || strike.lines.size() > most_strike_lines())
        return cm::unexpected(std::string{"a strike: no line, or more than the client has places for"});
    if (strike.state > VictimState::deflected)
        return cm::unexpected(std::string{"a strike: a state no client knows"});
    bool const newer = since(Expansion::wotlk);
    auto const flags = completed(strike);
    bytes::Writer w{64 + (20 * strike.lines.size())};
    w.u32(newer ? flags : in_place(to_old(flags & ~strike_flag::rage)));
    put_guid(w, strike.units.attacker);
    put_guid(w, strike.units.victim);
    w.u32(strike.total);
    if (newer)
        w.u32(strike.overkill);
    w.u8(static_cast<std::uint8_t>(strike.lines.size()));
    for (auto const& line : strike.lines)
    {
        w.u32(give_school(line.schools));
        w.f32(static_cast<float>(line.damage));
        w.u32(line.damage);
        if (!newer)
        {
            w.u32(line.absorbed);
            w.i32(line.resisted);
        }
    }
    if (newer)
    {
        if ((flags & absorbed_follows) != 0)
            for (auto const& line : strike.lines)
                w.u32(line.absorbed);
        if ((flags & resisted_follows) != 0)
            for (auto const& line : strike.lines)
                w.i32(line.resisted);
        w.u8(static_cast<std::uint8_t>(strike.state));
    }
    else
        w.u32(static_cast<std::uint32_t>(strike.state));
    w.u32(strike.not_read);
    w.u32(strike.spell);
    if (!newer || (flags & strike_flag::blocked) != 0)
        w.u32(strike.blocked);
    if (newer && strike.rage)
        w.u32(*strike.rage);
    return std::move(w).take();
}

cm::expected<Strike, std::string> read_strike(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    bool const newer = since(Expansion::wotlk);
    Strike strike;
    auto const told = r.u32();
    if ((told & debug_follows) != 0)
        return wrong("SMSG_ATTACKERSTATEUPDATE");
    strike.flags = newer ? told : of_old(in_place(told));
    strike.units.attacker = read_packed_guid(r);
    strike.units.victim = read_packed_guid(r);
    strike.total = r.u32();
    if (newer)
        strike.overkill = r.u32();
    std::size_t const count = r.u8();
    if (!r.ok() || count == 0 || count > most_strike_lines() || r.remaining() < count * line_size)
        return wrong("SMSG_ATTACKERSTATEUPDATE");
    strike.lines.assign(count, {});
    bool schools_known = true;
    for (auto& line : strike.lines)
    {
        schools_known = take_school(r.u32(), line.schools) && schools_known;
        r.skip(sizeof(float)); // the same number
        line.damage = r.u32();
        if (!newer)
        {
            line.absorbed = r.u32();
            line.resisted = r.i32();
        }
    }
    if (newer && (told & absorbed_follows) != 0)
        for (auto& line : strike.lines)
            line.absorbed = r.u32();
    if (newer && (told & resisted_follows) != 0)
        for (auto& line : strike.lines)
            line.resisted = r.i32();
    auto const state = newer ? r.u8() : r.u32();
    strike.not_read = r.u32();
    strike.spell = r.u32();
    if (!newer || (told & strike_flag::blocked) != 0)
        strike.blocked = r.u32();
    if (newer && (told & strike_flag::rage) != 0)
        strike.rage = r.u32();
    if (!r.at_end() || !schools_known || state > static_cast<std::uint32_t>(VictimState::deflected))
        return wrong("SMSG_ATTACKERSTATEUPDATE");
    strike.state = static_cast<VictimState>(state);
    return strike;
}

std::vector<std::uint8_t> write_spell_damage(SpellDamage const& damage)
{
    bytes::Writer w{64};
    put_guid(w, damage.target);
    put_guid(w, damage.caster);
    w.u32(damage.spell);
    w.u32(damage.damage);
    if (since(Expansion::wotlk))
        w.u32(damage.overkill);
    w.u8(give_school(damage.schools));
    w.u32(damage.absorbed);
    w.i32(damage.resisted);
    w.u8(damage.tick ? 1 : 0);
    w.u8(damage.not_read);
    w.u32(damage.blocked);
    w.u32(damage.flags);
    w.u8(0); // no numbers for the developers of the client
    return std::move(w).take();
}

std::vector<std::uint8_t> write_periodic_damage_log(SpellDamage const& damage, std::uint32_t aura)
{
    bytes::Writer w{64};
    put_guid(w, damage.target);
    put_guid(w, damage.caster);
    w.u32(damage.spell);
    w.u32(1);
    w.u32(aura);
    w.u32(damage.damage);
    if (since(Expansion::wotlk))
        w.u32(damage.overkill);
    w.u32(give_school(damage.schools));
    w.u32(damage.absorbed);
    w.i32(damage.resisted);
    if (since(Expansion::wotlk))
        w.u8((damage.flags & spell_damage_flag::critical) != 0 ? 1 : 0);
    return std::move(w).take();
}

cm::expected<DamageTick, std::string> read_periodic_damage_log(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    DamageTick out;
    auto& damage = out.damage;
    damage.tick = true;
    damage.target = read_packed_guid(r);
    damage.caster = read_packed_guid(r);
    damage.spell = r.u32();
    bool const one = r.u32() == 1;
    out.aura = r.u32();
    damage.damage = r.u32();
    if (since(Expansion::wotlk))
        damage.overkill = r.u32();
    bool const school_known = take_school(r.u32(), damage.schools);
    damage.absorbed = r.u32();
    damage.resisted = r.i32();
    if (since(Expansion::wotlk) && r.u8() != 0)
        damage.flags = spell_damage_flag::critical;
    if (!r.at_end() || !one || !school_known)
        return wrong("SMSG_PERIODICAURALOG");
    return out;
}

cm::expected<SpellDamage, std::string> read_spell_damage(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    SpellDamage damage;
    damage.target = read_packed_guid(r);
    damage.caster = read_packed_guid(r);
    damage.spell = r.u32();
    damage.damage = r.u32();
    if (since(Expansion::wotlk))
        damage.overkill = r.u32();
    bool const school_known = take_school(r.u8(), damage.schools);
    damage.absorbed = r.u32();
    damage.resisted = r.i32();
    auto const tick = r.u8();
    damage.not_read = r.u8();
    damage.blocked = r.u32();
    damage.flags = r.u32();
    auto const debug = r.u8();
    if (!r.at_end() || !school_known || tick > 1 || debug != 0)
        return wrong("SMSG_SPELLNONMELEEDAMAGELOG");
    damage.tick = tick != 0;
    return damage;
}

std::vector<std::uint8_t> write_spell_log_miss(SpellLogMiss const& miss)
{
    bytes::Writer w{17 + (9 * miss.targets.size())};
    w.u32(miss.spell);
    w.u64(miss.caster);
    w.u8(0);
    w.u32(static_cast<std::uint32_t>(miss.targets.size()));
    for (auto const& one : miss.targets)
    {
        w.u64(one.target);
        w.u8(static_cast<std::uint8_t>(one.why));
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_broken_auras(BrokenAuras const& broken)
{
    bytes::Writer w{27 + (5 * broken.auras.size())};
    put_guid(w, broken.target);
    put_guid(w, broken.caster);
    w.u32(broken.spell);
    w.u8(0);
    w.u32(static_cast<std::uint32_t>(broken.auras.size()));
    for (auto const& one : broken.auras)
    {
        w.u32(one.spell);
        w.u8(one.harmful ? 1 : 0);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_interruption(Interruption const& it)
{
    constexpr std::uint32_t effect = 68;
    bytes::Writer w{38};
    put_guid(w, it.caster);
    w.u32(it.spell);
    w.u32(1);
    w.u32(effect);
    w.u32(1);
    if (since(Expansion::tbc))
        put_guid(w, it.target);
    else
        w.u64(it.target);
    w.u32(it.stopped);
    return std::move(w).take();
}

cm::expected<SpellLogMiss, std::string> read_spell_log_miss(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    SpellLogMiss miss;
    miss.spell = r.u32();
    miss.caster = r.u64();
    auto const debug = r.u8();
    std::size_t const count = r.u32();
    if (!r.ok() || debug != 0 || count != r.remaining() / 9)
        return wrong("SMSG_SPELLLOGMISS");
    miss.targets.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        auto const target = r.u64();
        auto const why = r.u8();
        if (why == 0 || why > static_cast<std::uint8_t>(Miss::reflected))
            return wrong("SMSG_SPELLLOGMISS");
        miss.targets.push_back({target, static_cast<Miss>(why)});
    }
    if (!r.at_end())
        return wrong("SMSG_SPELLLOGMISS");
    return miss;
}

cm::expected<BrokenAuras, std::string> read_broken_auras(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    BrokenAuras broken;
    broken.target = read_packed_guid(r);
    broken.caster = read_packed_guid(r);
    broken.spell = r.u32();
    (void)r.u8();
    auto const count = r.u32();
    for (std::uint32_t i = 0; i < count && r.ok(); ++i)
    {
        auto const spell = r.u32();
        broken.auras.push_back({.spell = spell, .harmful = r.u8() != 0});
    }
    if (!r.at_end() || broken.auras.size() != count)
        return wrong("SMSG_SPELLBREAKLOG");
    return broken;
}

} // namespace cm::client
