// SPDX-License-Identifier: MIT
#include "extract/terrain/WorldFiles.h"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::extract;
    std::span<const std::uint8_t> const bytes{data, size};
    static_cast<void>(read_wdt(bytes));
    static_cast<void>(read_adt(bytes, cm::link::Expansion::tbc, 0, {}));
    static_cast<void>(read_adt(bytes, cm::link::Expansion::wotlk, 530, {{1, cm::terrain::Liquid::water}, {2, cm::terrain::Liquid::ocean}}));
    return 0;
}
