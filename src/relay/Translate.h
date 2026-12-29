// SPDX-License-Identifier: MIT
// Between the client's packets and the messages of the centre, which knows no client: what is asked, what is answered, in the
// version of the game of the client (client::VersionOf).
#pragma once

#include "game/client/packets/CharCreate.h"
#include "game/client/packets/CharEnum.h"

#include <cm/link/msg/Session.h>
#include <cm/link/msg/StoreScreen.h>

#include <span>
#include <vector>

namespace cm::relay
{

[[nodiscard]] client::ResponseCode response_of(link::msg::SessionVerdict verdict) noexcept;
[[nodiscard]] client::ResponseCode create_code(link::msg::CharacterCreated const& created) noexcept;
[[nodiscard]] client::ResponseCode delete_code(link::msg::DeleteResult result) noexcept;
[[nodiscard]] client::ResponseCode rename_code(link::msg::CharacterRenamed const& renamed) noexcept;
[[nodiscard]] link::msg::CharacterCreate to_create(client::CharCreate const& create);
// In the order of their creation, as many as the client shows.
[[nodiscard]] std::vector<client::CharEnumEntry> to_char_enum(std::span<link::msg::CharacterSummary const> summaries);

} // namespace cm::relay
