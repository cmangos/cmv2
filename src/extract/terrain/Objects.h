// SPDX-License-Identifier: MIT
// objects/objects.cmm: what stops a body of each display of the client's GameObjectDisplayInfo (src/terrain/Objects.h).
#pragma once

#include "extract/Part.h"

namespace cm::extract
{

[[nodiscard]] PartResult make_objects(PartContext const& context);

} // namespace cm::extract
