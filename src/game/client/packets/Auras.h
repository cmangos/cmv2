// SPDX-License-Identifier: MIT
// The auras a unit shows, and what its player may equip, as the client is told of them:
//
//   SMSG_SET_PROFICIENCY       u8 item class (2 weapons, 4 armour), u32 its subclasses (a bit each)
//   SMSG_UPDATE_AURA_DURATION  u8 slot, u32 ms left (0: no end)                                     to 2.4.3
//   SMSG_SET_EXTRA_AURA_INFO   packed GUID, u8 slot, u32 spell, i32 ms in all, i32 ms left          2.4.3
//                              (no end: -1, 0); so SMSG_SET_EXTRA_AURA_INFO_NEED_UPDATE
//   SMSG_INIT_EXTRA_AURA_INFO  packed GUID, then each: the same from the slot on; those told before are forgotten  2.4.3
//   SMSG_CLEAR_EXTRA_AURA_INFO packed GUID, u32 spell                                                2.4.3
//   SMSG_AURA_UPDATE_ALL       packed GUID, then each: u8 slot, u32 spell, u8 flags, u8 level, u8 stacks,
//                              the packed GUID of its caster (when another's), u32 ms in all, u32 ms left (when
//                              it has an end)                                                       3.3.5a
//   SMSG_AURA_UPDATE           the same, of the auras that change alone; one that goes: u8 slot, u32 0  3.3.5a
//
// To 2.4.3, which aura is in which slot is in the unit's fields (UNIT_FIELD_AURA...: aura_flags, aura_applications); in
// 3.3.5a, in these packets alone. The first slots are the helpful auras' (buff_slots), the others, up to aura_slots, the
// harmful ones': the client's log says "afflicted" by the slot. In 3.3.5a any slot will do: a flag says it.
//
// For who sends them:
//   - 3.3.5a: SMSG_AURA_UPDATE_ALL to everyone who sees the unit, right after its creation; it empties the slots it does not
//     name, and says nothing in the combat log. Then each change by SMSG_AURA_UPDATE. An aura keeps its slot.
//   - 2.4.3's extra info is for who cast the aura, on anyone; the time left on its own auras, for each player. A longer or
//     shorter time alone: ..._NEED_UPDATE, or its client shows the old one.
//   - SMSG_SET_EXTRA_AURA_INFO after the creation of its unit: before, it is lost. SMSG_UPDATE_AURA_DURATION may come before.
//   - To 2.4.3 a time left stays with its slot, whatever aura comes there: 0 is told for one without an end.
//   - An aura without an effect (ShownAura::effects) is no aura for the client.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace cm::client
{

struct ShownAura
{
    std::uint8_t slot = 0;
    std::uint32_t spell = 0;
    std::uint8_t effects = 0; // its effects that are auras (bit: the effect's index)
    std::uint8_t level = 0;   // its caster's
    std::uint8_t stacks = 0;  // 0: it does not stack
    bool cancelable = false;  // its player may take it off (a right click)
    bool harmful = false;
    std::uint64_t caster = 0;
    std::int32_t max_ms = -1; // -1: no end
    std::int32_t left_ms = -1;
};

inline constexpr std::uint8_t proficiency_weapons = 2;
inline constexpr std::uint8_t proficiency_armours = 4;

// The slots of the helpful auras in the process's version (the first 32 of 48, the first 40 of 56; any of 255 in
// 3.3.5a).
[[nodiscard]] std::uint8_t buff_slots() noexcept;
// All of its slots: 48 in 1.12.1, 56 in 2.4.3, 255 in 3.3.5a.
[[nodiscard]] std::uint8_t aura_slots() noexcept;
// Its flags in the process's version, `own`: its unit cast it. 1.12.1: 4 bits, its effects and whether it may be taken
// off (9 for a stance).
[[nodiscard]] std::uint8_t aura_flags(ShownAura const& aura, bool own) noexcept;
// Its byte of UNIT_FIELD_AURAAPPLICATIONS: its stacks less one; 0 too when it does not stack, as the official servers say it.
[[nodiscard]] constexpr std::uint8_t aura_applications(ShownAura const& aura) noexcept
{
    return aura.stacks == 0 ? std::uint8_t{0} : static_cast<std::uint8_t>(aura.stacks - 1);
}

[[nodiscard]] std::vector<std::uint8_t> write_set_proficiency(std::uint8_t item_class, std::uint32_t subclasses);
[[nodiscard]] std::vector<std::uint8_t> write_update_aura_duration(ShownAura const& aura);
[[nodiscard]] std::vector<std::uint8_t> write_set_extra_aura_info(std::uint64_t unit, ShownAura const& aura);
// Those one player cast on this unit.
[[nodiscard]] std::vector<std::uint8_t> write_init_extra_aura_info(std::uint64_t unit, std::span<const ShownAura> auras);
[[nodiscard]] std::vector<std::uint8_t> write_clear_extra_aura_info(std::uint64_t unit, std::uint32_t spell);
[[nodiscard]] std::vector<std::uint8_t> write_aura_update_all(std::uint64_t unit, std::span<const ShownAura> auras);
// The auras that change; one whose spell is 0 leaves its slot.
[[nodiscard]] std::vector<std::uint8_t> write_aura_update(std::uint64_t unit, std::span<const ShownAura> changes);

} // namespace cm::client
