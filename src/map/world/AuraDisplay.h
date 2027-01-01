// SPDX-License-Identifier: MIT
// How the auras of a unit are shown and told, by version: Auras.h says which.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Auras;

// The first that is free for such an aura; Aura::no_slot: none, it is not shown.
[[nodiscard]] std::uint8_t free_slot(Auras const& auras, bool harmful);
// Its form: what it looks like, the power it has.
void show_form(MapCopy& m, entt::entity who);
void show_looks(MapCopy& m, entt::entity who); // of its form, or of what somebody made of it
// Its size, how far around it goes, how far it strikes: by its looks and its auras. `other_looks`: they have just changed.
void show_body(MapCopy& m, entt::entity who, bool other_looks);
// The same, as its clients are told it; `times`: what its auras make of it.
struct ToldBody
{
    float size = 1;
    float radius = 0;
    float reach = 0;
};
[[nodiscard]] ToldBody body_of(Shared const& shared, std::uint32_t display, float times = 1);
// What changed since its clients were last told.
void show_auras(MapCopy& m, entt::entity who);

} // namespace cm::map::world
