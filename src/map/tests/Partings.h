// SPDX-License-Identifier: MIT
// How a client learns that something it sees is no more there: SMSG_DESTROY_OBJECT, when it left the map.
#pragma once

#include "game/client/packets/Inventory.h"

#include <cm/bytes/Reader.h>

#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <span>

namespace cm::map::test
{

[[nodiscard]] inline std::uint64_t destroyed(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const guid = r.u64();
    BOOST_TEST((client::write_destroy_object(guid) == std::vector<std::uint8_t>{body.begin(), body.end()}));
    return guid;
}

} // namespace cm::map::test
