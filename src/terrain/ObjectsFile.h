// SPDX-License-Identifier: MIT
// Writes the models of the game's objects (Objects.h), for cm_extract. The same things give the same bytes.
#pragma once

#include "terrain/Objects.h"
#include "terrain/SceneryFile.h"

namespace cm::terrain
{

// `models`: what encode() gave, in the order the displays know them by; `displays`: by their number, each once.
[[nodiscard]] std::vector<std::uint8_t> objects_bytes(link::Expansion expansion, std::vector<std::vector<std::uint8_t>> models, std::span<const Display> displays);

} // namespace cm::terrain
