// SPDX-License-Identifier: MIT
#include "extract/terrain/ModelFiles.h"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::extract;
    std::span<const std::uint8_t> const bytes{data, size};
    static_cast<void>(read_building(bytes));
    for (auto const version : {cm::link::Expansion::tbc, cm::link::Expansion::wotlk})
        if (auto const group = read_building_group(bytes, version, false, {{13, cm::terrain::Liquid::water}}))
        {
            cm::terrain::ModelSource source{.building = true, .groups = {group->group}};
            static_cast<void>(source.box());
            static_cast<void>(encode(source));
        }
    if (auto const object = read_object(bytes))
        static_cast<void>(encode(*object));
    return 0;
}
