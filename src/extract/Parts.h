// SPDX-License-Identifier: MIT
// The parts this cm_extract makes, in their order. One more: its line in Parts.cpp.
#pragma once

#include "extract/Part.h"
#include "extract/manifest/Manifest.h"

#include <functional>
#include <span>

namespace cm::extract
{

// `make` writes its files under dir/<info.place>/ and answers their names. A shared one writes context.shared/<info.place>
// instead, which may be there already, with the other versions in it, and answers nothing.
struct Part
{
    PartInfo info;
    std::function<PartResult(PartContext const&)> make;
};

[[nodiscard]] std::span<const Part> all_parts();

} // namespace cm::extract
