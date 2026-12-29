// SPDX-License-Identifier: MIT
// What the social service holds of the groups and of the guilds, as they are now: asked by it when it comes, when a character comes into the world, and
// when it missed a change. Only reads.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

namespace cm::vault
{

// What is of another realm is not there.
[[nodiscard]] cm::expected<link::msg::MirrorLoaded, store::Error> mirrors_of(store::Database& db, link::msg::MirrorLoad const& asked);

} // namespace cm::vault
