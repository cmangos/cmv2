// SPDX-License-Identifier: MIT
// The table of the places, whatever is written in it: a line that is wrong is said, and every place given is in the world.
#include "gamedata/StartPlaces.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(std::uint8_t const* data, std::size_t size)
{
    using namespace cm;
    auto const table = gamedata::StartPlaces::parse(std::string(data, data + size));
    if (!table)
        return 0;
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
        for (std::uint8_t race = 0; race < 40; ++race)
            if (auto const place = table->of(version, race, 6); place && (!std::isfinite(place->x + place->y + place->z + place->orientation) || place->level == 0))
                std::abort();
    return 0;
}
