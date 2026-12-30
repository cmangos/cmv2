// SPDX-License-Identifier: MIT
// What a client asks of its talents and its glyphs. What it is told: SMSG_TALENT_UPDATE (World.h), the spells learned and lost, and what changes
// its spells (Spells.h).
//
//   CMSG_LEARN_TALENT        u32 talent, u32 rank from 0: the one after its own. Nothing says why it is refused
//   CMSG_LEARN_TALENT_GROUP  3.3.5a: u32 count, count × (u32 talent, u32 rank): those it tried first, each at the last rank it wants
//   CMSG_REMOVE_GLYPH        3.3.5a: u32 socket from 0
//   MSG_TALENT_WIPE_CONFIRM  to the client: u64 trainer, u32 copper; nothing learned yet: 0, 0. From it: u64 trainer
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct TalentWanted
{
    std::uint32_t talent = 0;
    std::uint32_t rank = 0; // from 0

    friend bool operator==(TalentWanted const&, TalentWanted const&) = default;
};
[[nodiscard]] cm::expected<TalentWanted, std::string> read_learn_talent(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::vector<TalentWanted>, std::string> read_learn_talents(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_remove_glyph(std::span<const std::uint8_t> body);

[[nodiscard]] std::vector<std::uint8_t> write_learn_talent(TalentWanted const& wanted);
[[nodiscard]] std::vector<std::uint8_t> write_learn_talents(std::span<const TalentWanted> wanted);
[[nodiscard]] std::vector<std::uint8_t> write_remove_glyph(std::uint32_t socket);

// The question before all is forgotten, at a trainer's.
[[nodiscard]] std::vector<std::uint8_t> write_talent_wipe_confirm(std::uint64_t trainer, std::uint32_t copper);
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_talent_wipe_confirm(std::span<const std::uint8_t> body);

} // namespace cm::client
