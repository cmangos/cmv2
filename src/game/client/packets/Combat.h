// SPDX-License-Identifier: MIT
// Blows struck, and what a spell did, as the clients are told.
//
//   CMSG_ATTACKSWING             u64 whom
//   CMSG_ATTACKSTOP              empty
//   CMSG_SETSHEATHED             u32 what it holds: 0 nothing, 1 what it strikes with, 2 what it shoots with
//   SMSG_ATTACKSTART             u64 who, u64 whom
//   SMSG_ATTACKSTOP              packed GUID who, packed GUID whom, u32 1: who struck has just died
//   SMSG_ATTACKSWING_NOTINRANGE, _BADFACING, _DEADTARGET, _CANT_ATTACK    empty
//   SMSG_ATTACKERSTATEUPDATE     a strike of a weapon:
//       u32 flags, packed GUID who, packed GUID whom, u32 total, 3.3.5a: u32 more than it had left; u8 lines, each:
//         u32 school, f32 damage, u32 damage, before 3.3.5a: u32 absorbed, i32 resisted
//       3.3.5a: u32 absorbed for each line (flags 0x60), i32 resisted for each line (flags 0x180)
//       u32 (3.3.5a: u8) what became of whom, u32 not read, u32 spell, u32 blocked (3.3.5a: flag 0x2000), 3.3.5a: u32 rage (flag 0x800000)
//   SMSG_SPELLNONMELEEDAMAGELOG  packed GUID whom, packed GUID who, u32 spell, u32 damage, 3.3.5a: u32 more than it had left; u8 school,
//                                u32 absorbed, i32 resisted, u8 a tick of an aura, u8 not read, u32 blocked, u32 flags, u8 0
//   SMSG_PERIODICAURALOG         a tick of an aura that harms (those that give: Vitals.h): packed GUID whom, packed GUID who, u32 spell, u32 count, each:
//                                u32 kind of aura (3, 89), u32 damage, 3.3.5a: u32 more than it had left; u32 school, u32 absorbed, i32 resisted,
//                                3.3.5a: u8 critical
//   SMSG_SPELLLOGMISS            u32 spell, u64 who, u8 0, u32 count, each: u64 whom, u8 why
//   SMSG_SPELLBREAKLOG           3.3.5a (2.4.3 reads it, but was sent none): packed GUID whom, packed GUID who, u32 the spell that broke them (0: a weapon), u8 not read, u32 count,
//                                each: u32 the spell of the aura, u8 it harmed
//   SMSG_SPELLLOGEXECUTE         packed GUID who, u32 spell, u32 effects, each: u32 effect, u32 targets, each by the effect. Only the 68 here, that stops a cast: packed GUID
//                                whom (1.12.1: u64), u32 the spell it cast
//
// A school is a number in 1.12.1 (0: physical), a mask since (1: physical).
// Read, and written again to the byte, on 3,180,000 official strikes and 5,330,000 spells:
//   - the damage of a line is what is left of it after armour, block and resistance, but BEFORE what is absorbed; the total is after. So a
//     strike all absorbed has a line of 107, 107 absorbed, and a total of 0;
//   - a strike that is blocked, even whole, is a `struck`: never a `blocked`. The clients find by themselves that nothing went through;
//   - one absorbed or resisted in part has its own flags in 3.3.5a, and none before;
//   - the table_* flags say which chances were looked at before the strike was settled: combat::Table::looked_at().
//
// For who sends them:
//   - Every CMSG_ATTACKSWING is answered, by a start (in range or not, then with what is in the way) or by a refusal; every CMSG_ATTACKSTOP by a
//     stop with who asked, even when it did not strike: a client asks no more before it.
//   - A stop says 1 for the one that has just died and struck, never for its target: it keeps looking at it. 0 to those that struck it.
//   - What a strike took is told before the health it leaves: 3.3.5a's client counts by itself, and would take it off twice.
//   - More lines than a client has places for write over its memory: refused here.
//   - SMSG_SPELLLOGMISS is for the shields that strike back: the clients say so. A spell that misses is told by SMSG_SPELL_GO.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct Fighters // who strikes, and whom
{
    std::uint64_t attacker = 0;
    std::uint64_t victim = 0;

    friend bool operator==(Fighters const&, Fighters const&) = default;
};
struct AttackStop
{
    Fighters units{}; // no victim: 0
    bool attacker_died = false;

    friend bool operator==(AttackStop const&, AttackStop const&) = default;
};
// Why no strike is given. (Standing up is the client's own affair: none of the three reads "not standing".)
enum class SwingRefusal : std::uint8_t
{
    not_in_range, // goes on attacking: the client says it every four seconds
    bad_facing,   // the same
    dead_target,  // the client stops, and says so
    cant_attack,  // the same
};
[[nodiscard]] Opcode opcode_of(SwingRefusal refusal) noexcept; // its body is empty

[[nodiscard]] std::vector<std::uint8_t> write_attack_start(Fighters const& units);
[[nodiscard]] std::vector<std::uint8_t> write_attack_stop(AttackStop const& stop);
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_attack_swing(std::span<const std::uint8_t> body);

[[nodiscard]] cm::expected<std::uint8_t, std::string> read_set_sheathed(std::span<const std::uint8_t> body); // an error: above 2

// The numbers of 3.3.5a: the writer gives each version its own.
namespace strike_flag
{
inline constexpr std::uint32_t reaches = 0x00000002; // it touches: the victim flinches. All but those that miss, or are absorbed whole
inline constexpr std::uint32_t off_hand = 0x00000004;
inline constexpr std::uint32_t miss = 0x00000010;
inline constexpr std::uint32_t all_absorbed = 0x00000020;
inline constexpr std::uint32_t partly_absorbed = 0x00000040; // 3.3.5a
inline constexpr std::uint32_t all_resisted = 0x00000080;
inline constexpr std::uint32_t partly_resisted = 0x00000100; // 3.3.5a
inline constexpr std::uint32_t critical = 0x00000200;
inline constexpr std::uint32_t table_dodge = 0x00000400; // the chance to dodge was looked at, and so on
inline constexpr std::uint32_t table_parry = 0x00000800;
inline constexpr std::uint32_t table_block = 0x00001000;
inline constexpr std::uint32_t blocked = 0x00002000; // 3.3.5a: how much follows
inline constexpr std::uint32_t glancing = 0x00010000;
inline constexpr std::uint32_t crushing = 0x00020000;
inline constexpr std::uint32_t no_swing = 0x00040000; // of a spell that strikes: it has its own animation
inline constexpr std::uint32_t both_players = 0x00080000; // both are controlled by players
inline constexpr std::uint32_t rage = 0x00800000; // 3.3.5a: how much follows
} // namespace strike_flag

enum class VictimState : std::uint8_t
{
    untouched = 0, // missed
    struck = 1,
    dodged = 2,
    parried = 3,
    interrupted = 4,
    blocked = 5, // never official
    evaded = 6,
    immune = 7,
    deflected = 8,
};

struct StrikeLine
{
    std::uint8_t schools = 1; // a mask, in the three versions
    std::uint32_t damage = 0; // what is absorbed not taken off
    std::uint32_t absorbed = 0;
    std::int32_t resisted = 0; // below 0 in 1.12.1: more, for one it is weak to

    friend bool operator==(StrikeLine const&, StrikeLine const&) = default;
};
struct Strike
{
    Fighters units{};
    std::uint32_t flags = 0; // strike_flag; those that say what follows are added when they lack
    VictimState state = VictimState::struck;
    std::uint32_t total = 0;    // what is absorbed taken off
    std::uint32_t overkill = 0; // 3.3.5a
    std::vector<StrikeLine> lines{StrikeLine{}};
    std::uint32_t not_read = 0;
    std::uint32_t spell = 0; // struck with the weapon by a spell
    std::uint32_t blocked = 0;
    std::optional<std::uint32_t> rage{}; // 3.3.5a, won by who strikes, in tenths

    friend bool operator==(Strike const&, Strike const&) = default;
};
// How many lines the version's client has places for: 5, 2 in 3.3.5a.
[[nodiscard]] std::size_t most_strike_lines() noexcept;
// An error: no line, or more than that; a state no client knows.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_strike(Strike const& strike);

namespace spell_damage_flag // in the three versions
{
inline constexpr std::uint32_t critical = 0x02;
inline constexpr std::uint32_t shared = 0x08;       // taken in another's place
inline constexpr std::uint32_t by_its_target = 0x10; // the client shows its target as who did it
} // namespace spell_damage_flag

struct SpellDamage
{
    std::uint64_t target = 0;
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    std::uint32_t damage = 0; // what it took: what is absorbed and resisted taken off
    std::uint32_t overkill = 0; // 3.3.5a
    std::uint8_t schools = 1;   // a mask, in the three versions
    std::uint32_t absorbed = 0;
    std::int32_t resisted = 0;
    bool tick = false;
    std::uint8_t not_read = 0;
    std::uint32_t blocked = 0;
    std::uint32_t flags = 0; // spell_damage_flag

    friend bool operator==(SpellDamage const&, SpellDamage const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_spell_damage(SpellDamage const& damage);
// `aura`: 3 or 89. What is blocked is not told, and no flag but that it is critical.
[[nodiscard]] std::vector<std::uint8_t> write_periodic_damage_log(SpellDamage const& damage, std::uint32_t aura);

struct SpellLogMiss
{
    std::uint32_t spell = 0;
    std::uint64_t caster = 0;
    struct One
    {
        std::uint64_t target = 0;
        Miss why = Miss::missed;

        friend bool operator==(One const&, One const&) = default;
    };
    std::vector<One> targets{};

    friend bool operator==(SpellLogMiss const&, SpellLogMiss const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_spell_log_miss(SpellLogMiss const& miss);

// Auras that ended because who had them was struck: told before they go, and before the blow.
struct BrokenAuras
{
    std::uint64_t target = 0;
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    struct One
    {
        std::uint32_t spell = 0;
        bool harmful = false;

        friend bool operator==(One const&, One const&) = default;
    };
    std::vector<One> auras{};

    friend bool operator==(BrokenAuras const&, BrokenAuras const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_broken_auras(BrokenAuras const& broken);

struct Interruption
{
    std::uint64_t target = 0;
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    std::uint32_t stopped = 0;

    friend bool operator==(Interruption const&, Interruption const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_interruption(Interruption const& it);

// --- The tests ---

[[nodiscard]] std::vector<std::uint8_t> write_attack_swing(std::uint64_t whom);
[[nodiscard]] std::vector<std::uint8_t> write_set_sheathed(std::uint32_t state);
[[nodiscard]] cm::expected<Fighters, std::string> read_attack_start(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<AttackStop, std::string> read_attack_stop(std::span<const std::uint8_t> body);
// Refused: the numbers for the developers of the client (flag 1), that two official captures have and a server does not send.
[[nodiscard]] cm::expected<Strike, std::string> read_strike(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<SpellDamage, std::string> read_spell_damage(std::span<const std::uint8_t> body);
struct DamageTick
{
    SpellDamage damage;
    std::uint32_t aura = 0;
};
// Of one that harms, alone in its packet.
[[nodiscard]] cm::expected<DamageTick, std::string> read_periodic_damage_log(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<SpellLogMiss, std::string> read_spell_log_miss(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<BrokenAuras, std::string> read_broken_auras(std::span<const std::uint8_t> body);

} // namespace cm::client
