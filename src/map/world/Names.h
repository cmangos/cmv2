// SPDX-License-Identifier: MIT
// The names the clients ask for: a line of the chat, a friend that is not there, a member of a guild.
#pragma once

#include "map/world/Entities.h"

#include <map>
#include <set>

namespace cm::map::world
{

struct Shared;

struct Names // of the realm
{
    std::map<Guid, link::msg::CharacterIdentity> known; // of all who ever came in: a client may ask late
    std::map<Guid, std::set<Guid>> questions;           // names asked, and by whom
};

void answer_name(Shared& shared, client::NameAnswer const& who);

} // namespace cm::map::world
