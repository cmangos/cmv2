// SPDX-License-Identifier: MIT
// A picture as a PNG file.
#pragma once

#include "extract/images/Image.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::extract
{

// Opaque: a palette of `colors` colours at most, or all of them with 0. Else red, green, blue and alpha, whatever `colors`.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> to_png(Image const& image, std::uint32_t colors);

} // namespace cm::extract
