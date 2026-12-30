// SPDX-License-Identifier: MIT
// What is changed of the rules for a realm, as it goes from the service that keeps the realms to who plays by them: the maps, the relays. They have
// the originals in the program: only the changes travel.
#pragma once

#include "rules/Database.h"

#include <cm/link/msg/Realm.h>

#include <cstdint>
#include <vector>

namespace cm::rules
{

[[nodiscard]] link::msg::RealmRules to_wire(std::vector<Change> const& changed, std::uint8_t realm);
// As changes_for() that realm gave them, without their authors; what this program does not know is left out.
[[nodiscard]] std::vector<Change> from_wire(link::msg::RealmRules const& told);

} // namespace cm::rules
