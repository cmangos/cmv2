// SPDX-License-Identifier: MIT
// What the clients keep here (db/ClientData.h), as the relay asks for it (link/msg/StoreClient.h), for the sessions that are open only.
//
//   an account's slots and tutorials   the common base
//   a character's slots                the base of its realm
//
// A read sees every write answered before it. A write is done once for its key, and answered once it is on the disk. On the control
// thread of the store service.
#pragma once

#include "vault/server/Bases.h"

#include <cm/link/Connection.h>
#include <cm/link/Idempotent.h>
#include <cm/link/msg/StoreClient.h>
#include <cm/log/Log.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace cm::vault
{

struct KeptOwner
{
    std::uint32_t account = 0;
    std::string family; // of its client
    std::int64_t realm = 0; // 0: not known yet
};

class Kept : public std::enable_shared_from_this<Kept>
{
public:
    // Whose session it is; nothing: not that of an open session of this account.
    using Who = std::function<std::optional<KeptOwner>(std::uint64_t session, std::uint32_t account)>;

    Kept(Bases& bases, cm::log::Log& log) : m_bases(bases), m_log(log) {}

    void listen_to(link::Connection& relay, Who const& who);
    void stop() noexcept { m_stopped = true; }

private:
    template <class T>
    void serve(link::Connection& relay, Who const& who, void (Kept::*work)(KeptOwner const&, T const&, link::Responder<T> const&));
    // A write, once for its key: `work` calls `done` with what became of it.
    template <class T>
    void serve_once(link::Connection& relay, Who const& who, link::KeyedResults<T>& answers,
        void (Kept::*work)(KeptOwner const&, T const&, std::function<void(cm::expected<bool, store::Error> const&)>));
    template <class T>
    void refuse(link::Responder<T> const& answer, store::Error const& error) const;

    void read(KeptOwner const& owner, link::msg::ClientDataGet const& asked, link::Responder<link::msg::ClientDataGet> const& answer);
    void read_tutorials(KeptOwner const& owner, link::msg::TutorialsGet const& asked, link::Responder<link::msg::TutorialsGet> const& answer);
    // `done`: false when the character is not its own.
    using Done = std::function<void(cm::expected<bool, store::Error> const&)>;
    void write(KeptOwner const& owner, link::msg::ClientDataSet const& asked, Done done);
    void write_seen(KeptOwner const& owner, link::msg::TutorialsSet const& asked, Done done);

    Bases& m_bases;
    cm::log::Log& m_log;
    link::KeyedResults<link::msg::ClientDataSet> m_slots;
    link::KeyedResults<link::msg::TutorialsSet> m_tutorials;
    bool m_stopped = false;
};

} // namespace cm::vault
