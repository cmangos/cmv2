// SPDX-License-Identifier: MIT
// The client's pictures (BLP2), their largest size only: with a palette, compressed (DXT1, DXT3, DXT5) or raw. Whatever the
// bytes, nothing is read out of them, and no memory is taken for a picture that is not wholly there.
#pragma once

#include "extract/images/Image.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>

namespace cm::extract
{

inline constexpr std::uint32_t max_blp_side = 4096;

[[nodiscard]] cm::expected<Image, std::string> read_blp(std::span<const std::uint8_t> bytes);

} // namespace cm::extract
