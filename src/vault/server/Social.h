// SPDX-License-Identifier: MIT
// What the social service asks, and what it is told. It has one link, for every realm; each message names its own.
//
//   social: ContactsLoad ------> the friends and the ignored of characters that come into the world
//           ContactWrite ------> one of them changes: answered once it is on the disk
//           MirrorLoad --------> the groups and the guilds of characters, and those that are not as it holds them
//           GroupEdit, GuildEdit one change, done once for its key: answered once it is on the disk
//           GuildLogQuery -----> what happened in a guild
//           CalendarAsk -------> what a player does with the calendar: answered with who must hear what
//   store:  ContactGone -------> a character that some have in their list was deleted, or has another name
//           GroupChanged,        what changed in a group or in a guild, before the answer to who asked for it
//           GuildChanged
//           TicketAlert -------> a ticket to the game masters
//
// Even what only reads goes through the writer of the base: so an answer and what is told come in the order it happened, and a list
// never shows, after it was said that somebody is gone, that he is still there.
//
// What cannot be told ends the link: the social service comes back and asks for everything again.
//
// On the control thread of the store service. Nobody waits for the disk.
#pragma once

#include "vault/db/News.h"
#include "vault/server/Bases.h"

#include <cm/link/Connection.h>
#include <cm/log/Log.h>

#include <cstdint>
#include <functional>
#include <memory>

namespace cm::vault
{

class Social
{
public:
    Social(Bases& bases, cm::log::Log& log, std::function<std::int64_t()> unix_now);
    Social(Social const&) = delete;
    Social& operator=(Social const&) = delete;
    ~Social();

    // It is there. Only the last one that came is answered.
    void accept(std::shared_ptr<link::Connection> connection);
    [[nodiscard]] bool connected() const noexcept;
    void tell(News const& news); // once it is on the disk
    void stop();

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

} // namespace cm::vault
