// SPDX-License-Identifier: MIT
// What the social service asks, and what it is told. It has one link, for every realm; each message names its own.
//
//   social: ContactsLoad ------> the friends and the ignored of characters that come into the world
//           ContactWrite ------> one of them changes: answered once it is on the disk
//           MirrorLoad --------> the groups of characters, and those that are not as it holds them
//           GroupEdit ---------> one change of a group, done once for its key: answered once it is on the disk
//   store:  ContactGone -------> a character that some have in their list was deleted, or has another name
//           GroupChanged ------> what changed in a group, before the answer to who asked for it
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

#include <memory>

namespace cm::vault
{

class Social
{
public:
    Social(Bases& bases, cm::log::Log& log);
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
