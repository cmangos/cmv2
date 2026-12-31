// SPDX-License-Identifier: MIT
// Casting a spell: what a client asks, what it is answered, what those around are told.
//
//   Targets                  u32 mask (1.12.1: u16), then what its bits say, in this order:
//                              0x18A02 (1.12.1: 0x8A02)  packed GUID: a unit, a corpse, a game object: one for all of them
//                              0x1010                    packed GUID: an item, or the slot of a trade
//                              0x20                      where it starts: 3.3.5a: the packed GUID of a transport; f32 x, y, z
//                              0x40                      where it goes: likewise
//                              0x2000                    128 bytes, a text
//                            a mask of 0: who casts
//
// What a client asks:
//   CMSG_CAST_SPELL          1.12.1: u32 spell, targets
//                            2.4.3:  u32 spell, u8 count (1: asked while another is cast), targets
//                            3.3.5a: u8 count (1 to 255, with holes), u32 spell, u8 flags, targets, [flags 2: the aim]
//   CMSG_USE_ITEM            1.12.1: u8 bag, u8 slot, u8 which of the item's spells, targets
//                            2.4.3:  the same, u8 count, u64 item before the targets
//                            3.3.5a: u8 bag, u8 slot, u8 count, u32 spell, u64 item, u32 glyph, u8 flags, targets, [the aim]
//   the aim (3.3.5a)         f32 pitch, f32 speed, u8 whether it moves: u32 opcode, packed GUID, MovementInfo
//   CMSG_CANCEL_CAST         u32 spell; 3.3.5a: u8 count before it
//   CMSG_CANCEL_CHANNELLING  u32 spell; so CMSG_CANCEL_AURA
//   CMSG_CANCEL_AUTO_REPEAT_SPELL, CMSG_CANCEL_MOUNT_AURA, CMSG_CANCEL_GROWTH_AURA: empty
//
// What it is answered:
//   SMSG_CAST_RESULT         1.12.1: u32 spell, u8 0: done; u8 2: refused, u8 why, up to 2 u32
//                            2.4.3:  u32 spell, u8 why, u8 count, up to 2 u32; only when refused
//                            3.3.5a: u8 count, u32 spell, u8 why, up to 2 u32; likewise
//   SMSG_SPELL_COOLDOWN      u64 whose, since 2.4.3 u8 flags (1: the global one too; 3.3.5a, 2: even one that waits for its
//                            event begins), each: u32 spell, u32 ms (0: the spell's own, its category's too)
//   SMSG_COOLDOWN_EVENT      u32 spell, u64 whose: a held recovery begins now; so SMSG_CLEAR_COOLDOWN: it is over
//   SMSG_MODIFY_COOLDOWN     3.3.5a: u32 spell, u64 whose, i32 ms (more: longer)
//   SMSG_ITEM_COOLDOWN       u64 item, u32 spell: 30 s, always
//   SMSG_INITIAL_SPELLS      u8 0, u16 count, each: u16 spell (3.3.5a: u32), u16 0; u16 count, each: u16 spell (3.3.5a: u32),
//                            u16 item, u16 category, u32 ms left, u32 ms left of the category (its high bit: held)
//   SMSG_LEARNED_SPELL       u32 spell; 3.3.5a: u16 0 after it
//   SMSG_SUPERCEDED_SPELL    u16 old, u16 new (3.3.5a: u32)
//   SMSG_REMOVED_SPELL       u16 spell (3.3.5a: u32)
//   SMSG_SEND_UNLEARN_SPELLS since 2.4.3: u32 count, each: u32 spell: lower ranks it no longer has, for its trainers
//   SMSG_SET_FLAT_SPELL_MODIFIER, SMSG_SET_PCT_SPELL_MODIFIER   u8 bit, u8 operation, i32 total
//
// What all who see it are told:
//   SMSG_SPELL_START         packed GUID of the item (or who casts), packed GUID of who casts, then
//                            1.12.1 u32 spell; 2.4.3 u32 spell, u8 count; 3.3.5a u8 count, u32 spell;
//                            u16 flags (3.3.5a: u32), u32 ms it takes, targets, then by its flags:
//                              0x800     3.3.5a: u32 power left
//                              0x200000  3.3.5a: u8 runes ready before, u8 after, u8 for each one used: how far it is back
//                              0x20      u32 display, u32 inventory type of the ammunition
//   SMSG_SPELL_GO            the same head without 2.4.3's count; since 2.4.3 u32 the server's ms in place of the time it takes;
//                            u8 count, each u64 hit; u8 count, each u64 missed, u8 why, [11: u8 what became of it]; targets;
//                            by its flags: 0x800, 0x200000, 0x20000 (3.3.5a: f32 pitch, u32 ms of flight), 0x20, 0x80000
//                            (3.3.5a: u32, u32); 3.3.5a, with a place to go to: u8, a number for it
//   SMSG_SPELL_FAILURE       1.12.1: u64 who, u32 spell, u8 why; 2.4.3: packed; 3.3.5a: packed, u8 count, u32 spell, u8 why
//   SMSG_SPELL_FAILED_OTHER  1.12.1: u64 who, u32 spell; 2.4.3: packed; 3.3.5a: as SMSG_SPELL_FAILURE
//   SMSG_SPELL_DELAYED       packed GUID (1.12.1: u64), u32 ms more
//   MSG_CHANNEL_START        since 2.4.3 packed GUID; u32 spell, u32 ms
//   MSG_CHANNEL_UPDATE       since 2.4.3 packed GUID; u32 ms left (0: it ends)
//   SMSG_RESUME_CAST_BAR     3.3.5a: packed GUID, packed GUID of its target, u32 spell, u32 ms left, u32 ms in all
//   SMSG_CANCEL_AUTO_REPEAT  empty; 3.3.5a: packed GUID
//   SMSG_UPDATE_COMBO_POINTS since 2.4.3: packed GUID of the target, u8 points (none: 0, 0)
//   SMSG_RESYNC_RUNES        3.3.5a: u32 count, each: u8 kind, u8 how far it is back (255: ready)
//   SMSG_CONVERT_RUNE        3.3.5a: u8 which, u8 kind; SMSG_ADD_RUNE_POWER: u32 a bit for each one made ready
//
// For who answers them:
//   - Every request has its answer. In 1.12.1 it is SMSG_CAST_RESULT, once, when the cast ends: without it, the client casts
//     nothing more, and its bar stays; sent at the start, its bar ends at once. Since 2.4.3, SMSG_SPELL_START and _GO do.
//   - The count of the request comes back in every packet about it; 0 for what the server casts by itself.
//   - SMSG_SPELL_GO starts the recovery in the client of who casts, by its own data: SMSG_SPELL_COOLDOWN is for what that data
//     does not say. The first GUID must then be who casts, or the item: with another, it starts none.
//   - A school closed by an interruption: SMSG_SPELL_COOLDOWN with all the spells one knows of it, the same ms for each
//     (3.3.5a: with cooldown_flag::begins).
//   - A recovery sent again never shortens one: SMSG_CLEAR_COOLDOWN first.
//   - An interruption: SMSG_SPELL_FAILURE, then SMSG_SPELL_FAILED_OTHER: the first alone lets the others' bars run on.
//   - 1.12.1's MSG_CHANNEL_* say nobody's name: to who channels alone, or another sees a bar of its own. Its CAST_RESULT with
//     dont_report ends the cast as if it were done.
//   - The time of SMSG_SPELL_GO is only compared with DYNAMICOBJECT_CASTTIME: the same number in both.
//   - A modifier replaces the last one told for its bit and operation; past 64 bits (3.3.5a: 96), or 29 operations (since
//     2.4.3: 31), the client writes over something else.
//   - A client that begins to move cancels by itself what moving interrupts; pushed by the server, it says nothing.
#pragma once

#include "game/client/packets/Movement.h"
#include "game/spells/CastResult.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cm::client
{

namespace target_flag
{
inline constexpr std::uint32_t unit = 0x00000002;
inline constexpr std::uint32_t item = 0x00000010;
inline constexpr std::uint32_t from_place = 0x00000020;
inline constexpr std::uint32_t to_place = 0x00000040;
inline constexpr std::uint32_t enemy_corpse = 0x00000200;
inline constexpr std::uint32_t game_object = 0x00000800;
inline constexpr std::uint32_t trade_item = 0x00001000;
inline constexpr std::uint32_t text = 0x00002000;
inline constexpr std::uint32_t friend_corpse = 0x00008000;
inline constexpr std::uint32_t small_pet = 0x00010000; // since 2.4.3
} // namespace target_flag

struct SpellPlace
{
    std::uint64_t transport = 0; // 3.3.5a: the place is on it
    float x = 0;
    float y = 0;
    float z = 0;

    friend bool operator==(SpellPlace const&, SpellPlace const&) = default;
};
struct SpellTargets
{
    std::uint32_t mask = 0; // 0: who casts
    std::uint64_t object = 0; // a unit, a corpse, a game object
    std::uint64_t item = 0;
    SpellPlace from;
    SpellPlace to;
    std::string text; // 128 characters at most

    friend bool operator==(SpellTargets const&, SpellTargets const&) = default;
};

struct MissileAim // 3.3.5a: a throw whose curve its player chooses
{
    float pitch = 0;
    float speed = 0;
    std::optional<Moved> movement; // of who throws, who stops
};
struct CastRequest
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0; // to be given back; none in 1.12.1
    SpellTargets targets;
    std::optional<MissileAim> aim;
};
struct ItemUse
{
    std::uint8_t bag = 0; // 255: its own slots (InventoryPlace)
    std::uint8_t slot = 0;
    std::uint8_t which = 0;  // before 3.3.5a: which of the item's five spells (cast.spell is then 0: the item says it)
    std::uint64_t item = 0;  // since 2.4.3
    std::uint32_t glyph = 0; // 3.3.5a: the glyph's place
    CastRequest cast;
};
struct CastCancel
{
    std::uint32_t spell = 0;
    std::uint8_t count = 0; // 3.3.5a
};
[[nodiscard]] cm::expected<CastRequest, std::string> read_cast_spell(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemUse, std::string> read_use_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<CastCancel, std::string> read_cancel_cast(std::span<const std::uint8_t> body);
// CMSG_CANCEL_CHANNELLING, CMSG_CANCEL_AURA: the spell.
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_cancel_spell(std::span<const std::uint8_t> body);
// As the client sends them (the tests).
[[nodiscard]] std::vector<std::uint8_t> write_cast_spell(CastRequest const& request);
[[nodiscard]] std::vector<std::uint8_t> write_use_item(ItemUse const& use);
[[nodiscard]] std::vector<std::uint8_t> write_cancel_cast(CastCancel const& cancel);

// The flags of SMSG_SPELL_START and _GO. Those of the parts that follow are set by who writes them.
namespace cast_flag
{
inline constexpr std::uint32_t quiet = 0x00000001;   // no line in the combat log, no gesture: a triggered spell
inline constexpr std::uint32_t start = 0x00000002;   // in every SMSG_SPELL_START
inline constexpr std::uint32_t no_start = 0x00000004; // of SMSG_SPELL_GO: an aura set it off, that names it in the client's data; no SMSG_SPELL_START came before
inline constexpr std::uint32_t triggered = 0x00000008; // always beside `quiet`, from the official servers; with `no_start`, only of what goes through walls
inline constexpr std::uint32_t by_item = 0x00000010;   // since 3.3.5a: an item casts it
inline constexpr std::uint32_t ammunition = 0x00000020;
inline constexpr std::uint32_t go = 0x00000100;      // in every SMSG_SPELL_GO
inline constexpr std::uint32_t misses = 0x00000400;  // of SMSG_SPELL_GO: it lists some
inline constexpr std::uint32_t power = 0x00000800;   // 3.3.5a, and the next
inline constexpr std::uint32_t flight = 0x00020000;
inline constexpr std::uint32_t no_global = 0x00040000; // the client starts no global cooldown
inline constexpr std::uint32_t chain = 0x00080000;
inline constexpr std::uint32_t runes = 0x00200000;
inline constexpr std::uint32_t immunity = 0x04000000; // of SMSG_SPELL_START
} // namespace cast_flag

struct RunesUsed
{
    std::uint8_t before = 0; // ready before, a bit each
    std::uint8_t after = 0;
    std::vector<std::uint8_t> back; // for each one of before that is not in after: 0 just used, 255 ready

    friend bool operator==(RunesUsed const&, RunesUsed const&) = default;
};
struct Ammunition
{
    std::uint32_t display = 0;
    std::uint32_t inventory_type = 0;

    friend bool operator==(Ammunition const&, Ammunition const&) = default;
};
struct CastHead // of both
{
    std::uint64_t source = 0; // the item that casts it, else who casts
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    std::uint8_t count = 0;
    std::uint32_t flags = 0; // cast_flag

    friend bool operator==(CastHead const&, CastHead const&) = default;
};
struct SpellStart
{
    CastHead head;
    std::uint32_t cast_ms = 0; // from now
    SpellTargets targets;
    std::optional<std::uint32_t> power_left;
    std::optional<RunesUsed> runes;
    std::optional<Ammunition> ammunition;
    std::optional<std::pair<std::uint32_t, std::uint32_t>> immunity; // to schools, to mechanics: while it casts

    friend bool operator==(SpellStart const&, SpellStart const&) = default;
};
enum class Miss : std::uint8_t
{
    missed = 1,
    resisted = 2,
    dodged = 3,
    parried = 4,
    blocked = 5,
    evaded = 6,
    immune = 7,
    immune_too = 8,
    deflected = 9,
    absorbed = 10,
    reflected = 11,
};
struct SpellMiss
{
    std::uint64_t target = 0;
    Miss why = Miss::missed;
    std::uint8_t reflected = 0; // of a reflected one: what it did to who cast it (0: it hit)

    friend bool operator==(SpellMiss const&, SpellMiss const&) = default;
};
struct SpellGo
{
    CastHead head;
    std::uint32_t server_ms = 0; // since 2.4.3
    std::vector<std::uint64_t> hits;
    std::vector<SpellMiss> misses;
    SpellTargets targets;
    std::optional<std::uint32_t> power_left;
    std::optional<RunesUsed> runes;
    std::optional<std::pair<float, std::uint32_t>> flight; // the pitch, the ms it flies
    std::optional<Ammunition> ammunition;
    std::optional<std::pair<std::uint32_t, std::uint32_t>> chain;
    std::uint8_t place_number = 0; // 3.3.5a, of a spell on a place: so that no one is shown it twice

    friend bool operator==(SpellGo const&, SpellGo const&) = default;
};
// What a version has not is left out. An error for more than 255 of those it hits, or misses, and for runes that do not fit.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_spell_start(SpellStart const& start);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_spell_go(SpellGo const& go);
[[nodiscard]] cm::expected<SpellStart, std::string> read_spell_start(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<SpellGo, std::string> read_spell_go(std::span<const std::uint8_t> body);

// SMSG_CAST_RESULT: refused. The numbers a sentence needs are left out when the version has another sentence for it.
[[nodiscard]] std::vector<std::uint8_t> write_cast_refused(std::uint32_t spell, std::uint8_t count, spells::Refusal const& why);
// The same in 1.12.1, done; nothing since 2.4.3, which is told nothing.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> write_cast_done(std::uint32_t spell);
[[nodiscard]] std::vector<std::uint8_t> write_spell_failure(std::uint64_t caster, std::uint32_t spell, std::uint8_t count,
                                                            spells::CastResult why);
[[nodiscard]] std::vector<std::uint8_t> write_spell_failed_other(std::uint64_t caster, std::uint32_t spell, std::uint8_t count,
                                                                 spells::CastResult why);
[[nodiscard]] std::vector<std::uint8_t> write_spell_delayed(std::uint64_t caster, std::uint32_t ms);
[[nodiscard]] std::vector<std::uint8_t> write_channel_start(std::uint64_t caster, std::uint32_t spell, std::uint32_t ms);
[[nodiscard]] std::vector<std::uint8_t> write_channel_update(std::uint64_t caster, std::uint32_t ms_left);
// 3.3.5a's (an error before it): a cast that has begun, or a channel, for who comes after.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_resume_cast_bar(
    std::uint64_t caster, std::uint64_t target, std::uint32_t spell, std::uint32_t ms_left, std::uint32_t ms_in_all);
[[nodiscard]] std::vector<std::uint8_t> write_cancel_auto_repeat(std::uint64_t unit);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_combo_points(std::uint64_t target,
                                                                                      std::uint8_t points); // since 2.4.3

struct SpellCooldown
{
    std::uint32_t spell = 0;
    std::uint32_t ms = 0; // 0: as the client's data says
};
namespace cooldown_flag
{
inline constexpr std::uint8_t with_global = 1;
inline constexpr std::uint8_t begins = 2; // 3.3.5a
} // namespace cooldown_flag
[[nodiscard]] std::vector<std::uint8_t> write_spell_cooldowns(std::uint64_t whose, std::uint8_t flags,
                                                              std::span<const SpellCooldown> cooldowns);
// SMSG_COOLDOWN_EVENT, SMSG_CLEAR_COOLDOWN.
[[nodiscard]] std::vector<std::uint8_t> write_cooldown_event(std::uint32_t spell, std::uint64_t whose);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_modify_cooldown(std::uint32_t spell, std::uint64_t whose,
                                                                                         std::int32_t ms); // 3.3.5a
[[nodiscard]] std::vector<std::uint8_t> write_item_cooldown(std::uint64_t item, std::uint32_t spell);

struct CooldownLeft
{
    std::uint32_t spell = 0;
    std::uint16_t item = 0;
    std::uint16_t category = 0;
    std::uint32_t ms = 0;
    std::uint32_t category_ms = 0;
    bool held = false; // until SMSG_COOLDOWN_EVENT
};
// An error for a spell past 65,535 before 3.3.5a, here and below.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_spell_book(std::span<const std::uint32_t> spells,
                                                                                    std::span<const CooldownLeft> cooldowns);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_learned_spell(std::uint32_t spell);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_superceded_spell(std::uint32_t old_rank,
                                                                                          std::uint32_t new_rank);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_removed_spell(std::uint32_t spell);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_unlearn_spells(
    std::span<const std::uint32_t> spells); // since 2.4.3

// SMSG_SET_FLAT_SPELL_MODIFIER, SMSG_SET_PCT_SPELL_MODIFIER. An error for a bit or an operation the client has no place for.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_spell_modifier(std::uint8_t bit, std::uint8_t op,
                                                                                        std::int32_t total);

struct RuneState
{
    std::uint8_t kind = 0; // 0 blood, 1 unholy, 2 frost, 3 death
    std::uint8_t back = 255;
};
// 3.3.5a's (an error before it). At most 8 runes: its client has no room for more.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_resync_runes(std::span<const RuneState> runes);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_convert_rune(std::uint8_t which, std::uint8_t kind);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_add_rune_power(std::uint32_t runes);

} // namespace cm::client
