// SPDX-License-Identifier: MIT
// To another map: the client drops the world it is in, shows its loading screen, reads the other one, and says when it is ready.
//
//   SMSG_TRANSFER_PENDING    u32 map: its loading screen. Aboard a ship that goes there, u32 the number of its kind, u32 the map it leaves: the
//                            loading screen of its way, if the client's player is on it still
//   SMSG_NEW_WORLD           u32 map, f32 x, y, z, orientation: exactly that, it reads no other size. Aboard a ship: its place on it
//   MSG_MOVE_WORLDPORT_ACK   its answer, empty: it knows nothing any more, not even its own player
//   SMSG_TRANSFER_ABORTED    it does not go: 1.12.1 u8 why; 2.4.3 u32 map, u8 why; 3.3.5a one more u8, 0 but for some reasons (none of those
//                            here). The client writes why in its chat, in its language, and takes its loading screen off
//
// Nothing of the new world before the answer: it would be dropped with the old one. A map its data do not have must never be named.
#pragma once

#include "game/client/packets/World.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

enum class TransferAborted : std::uint8_t // as 1.12.1 and 2.4.3 number them; 3.3.5a: one more
{
    full = 1,
    not_found = 2,
    too_many_instances = 3,
    in_combat = 5,
};

struct ByShip
{
    std::uint32_t ship = 0; // its kind
    std::uint32_t from = 0; // the map it leaves

    friend bool operator==(ByShip const&, ByShip const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_transfer_pending(std::uint32_t map, std::optional<ByShip> const& by = {});
[[nodiscard]] std::vector<std::uint8_t> write_new_world(WorldPosition const& to);
[[nodiscard]] std::vector<std::uint8_t> write_transfer_aborted(std::uint32_t map, TransferAborted why);

// A test's client.
struct Pending
{
    std::uint32_t map = 0;
    std::optional<ByShip> by;
};
[[nodiscard]] cm::expected<Pending, std::string> read_transfer(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_transfer_pending(std::span<const std::uint8_t> body); // by no ship
[[nodiscard]] cm::expected<WorldPosition, std::string> read_new_world(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<TransferAborted, std::string> read_transfer_aborted(std::span<const std::uint8_t> body);

} // namespace cm::client
