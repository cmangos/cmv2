// SPDX-License-Identifier: MIT
// What the social service must hear of a change, and that it cannot guess: it holds copies. Written by the change itself, in its
// transaction, and said once that is on the disk; undone with it otherwise. One that is never said, the store gone just before, is
// not missed: the social service asks for everything again when it comes back.
#pragma once

#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/link/msg/StoreTicket.h>

#include <vector>

namespace cm::vault
{

struct News
{
    std::vector<link::msg::ContactGone> contacts;
    std::vector<link::msg::GroupChanged> groups; // each group's in the order of its versions
    std::vector<link::msg::GuildChanged> guilds; // likewise
    std::vector<link::msg::TicketAlert> tickets; // for the relay too
};

} // namespace cm::vault
