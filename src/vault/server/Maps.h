// SPDX-License-Identifier: MIT
// The links of the maps: what they ask and write (Holders.h does it), and what they are told.
//
//   map: StoreHello, what it holds ---> what it keeps, and the era: one it does not know, the store started again, and it drops all
//        LoadCharacter ---------------> the character, once its last write is on disk
//        CharacterWrite(s) -----------> DurableAck once on disk, one for all those of a commit; or WriteRefused; or nothing, when it
//                                       cannot be written now: the map sends it again
//        items, mail -----------------> Goods.h
//   store: ReturnCharacter -----------> its last write, and that it heard
//          Notice --------------------> that it heard
//
// On the control thread of the store service.
#pragma once

#include "vault/server/Goods.h"
#include "vault/server/Holders.h"

#include <cm/link/Command.h>
#include <cm/link/Connection.h>
#include <cm/link/DurableInbox.h>
#include <cm/link/PeerAuthority.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>

namespace cm::vault
{

class Maps
{
public:
    // `era`: of this run of the store, never the one of another.
    Maps(boost::asio::io_context& io, cm::log::Log& log, Bases& bases, Holders& holders, std::uint64_t era, std::function<std::int64_t()> unix_now,
        std::chrono::milliseconds old_mail_every);
    Maps(Maps const&) = delete;
    Maps& operator=(Maps const&) = delete;
    ~Maps();

    // From the handler that accepts it. The last link of a map replaces the one before.
    void accept(std::shared_ptr<link::Connection> const& connection, link::RegisteredProcess const& process);
    void ask_back(ProcessId process, std::uint32_t character, Epoch epoch, link::msg::ReturnReason reason);
    void dead(ProcessId process); // nothing is asked of it any more
    void forget(ProcessId process); // nor does it hold anything: what was kept for it goes

    // Each is told that the store stops, sends its last writes and says so; `limit` at most. Then their links are closed.
    void drain(std::chrono::milliseconds limit, std::function<void()> done);
    void tick() { m_goods.tick(); } // about once a second
    void tell(std::int64_t realm, Told const& told) { m_goods.tell(realm, told); }
    // Nothing is sent again any more.
    void stop();
    [[nodiscard]] std::size_t connected() const noexcept { return m_links.size(); }

private:
    // What its realm is now; nothing: its database is not known here.
    [[nodiscard]] std::optional<MapOf> map_of(ProcessId process, std::int64_t realm) const;
    void write(ProcessId process, std::int64_t realm, std::vector<link::msg::WriteEntry> writes, std::vector<link::msg::ItemUnits> consumed);
    void tell(ProcessId process, link::msg::Notice const& notice, std::function<void(bool heard)> done);
    void answer(ProcessId process, link::Numbered const& write, Answer const& answer);

    boost::asio::io_context& m_io;
    cm::log::Log& m_log;
    Bases const& m_bases;
    Holders& m_holders;
    Goods m_goods;
    std::uint64_t const m_era;
    std::map<ProcessId, std::shared_ptr<link::Connection>> m_links;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true); // what comes back afterwards is dropped
    link::DurableAckBatcher m_acks;
    std::shared_ptr<link::CommandSender> m_commands;
};

} // namespace cm::vault
