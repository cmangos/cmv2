// SPDX-License-Identifier: MIT
// The databases of the game. The common one, always there, says where the data of each realm are: in it, or in one of the realm's
// own (a file, or a server, of any engine). Several realms may share one.
//
//      control thread ----- change(realm, ...) / look(realm, ...) -----> the writer or a reader of the base of this realm
//             ^                                                                       |
//             +----------------------------- done(...) <------------------------------+
//
// Nobody waits: a base that is slow, or does not answer, holds back its own realms only. One that cannot be opened is tried
// again until it can. Used on one thread, the control one, where every `done` comes back; the bases are opened by another.
//
// A base that opens starts a new era (Leases.h): no character is held any more, until it is given again.
#pragma once

#include "vault/db/Characters.h"

#include <cm/bytes/Expected.h>
#include <cm/bytes/Function.h>
#include <cm/link/Expansion.h>
#include <cm/log/Log.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Writer.h>

#include <boost/asio/io_context.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cm::vault
{

struct BasesOptions
{
    std::filesystem::path data_dir; // a relative file is read from there
    std::string software = "cm";
    std::function<std::int64_t()> now; // Unix time, from any thread
    std::chrono::milliseconds retry{10'000};
    std::size_t readers = 2; // of each base
    store::WriterOptions writer{};
};

struct RealmState
{
    std::int64_t realm = 0;
    link::Expansion expansion = link::Expansion::wotlk;
    std::string place;                  // for people, without its password; empty: the common one
    std::optional<std::string> why_not; // nothing: its data can be used
};

struct BaseState
{
    std::string place; // for people, without its password
    bool common = false;
    std::vector<std::int64_t> realms;
    std::optional<std::string> why_not;
    store::WriterStats writer; // zeros while it is not open
};

class Bases
{
public:
    using Status = cm::expected<void, store::Error>;
    // On the thread of a base. A writer runs it again when a disk error undid its batch: it keeps nothing from one run to the next.
    using Body = std::function<Status(store::Database&)>;
    using Done = std::function<void(Status)>;

    // The common one is opened at once: without it, nothing. The others follow.
    [[nodiscard]] static cm::expected<std::unique_ptr<Bases>, store::Error> open(
        store::Place const& common, boost::asio::io_context& control, cm::log::Log& log, BasesOptions options);
    Bases(Bases const&) = delete;
    Bases& operator=(Bases const&) = delete;
    ~Bases(); // stop()

    // A write (durable when `done` comes), a read that sees every change before it.
    void change(std::int64_t realm, Body body, Done done);
    void look(std::int64_t realm, Body body, Done done);
    // What the maps write while the players play, `bytes` long or so: grouped with the others, a few milliseconds. Taken even while
    // the disk refuses: it waits for it, and `done` with it.
    void save(std::int64_t realm, std::size_t bytes, Body body, Done done);
    // The same on the common base, for what is of no realm.
    void change_common(Body body, Done done);
    // What is durable there now, waiting for no write: a status, even when its disk is stuck.
    void glance_common(Body body, Done done);

    [[nodiscard]] std::vector<RealmState> realms() const;
    [[nodiscard]] std::vector<BaseState> bases() const; // the common one first
    [[nodiscard]] store::WriterStats common_stats() const;
    [[nodiscard]] bool knows(std::int64_t realm) const noexcept;
    [[nodiscard]] std::optional<link::Expansion> expansion(std::int64_t realm) const; // nothing: not here

    // Gives a new realm its place: `place` as an administrator writes it ("test.db", "mysql://user:password@host/game"), empty for
    // the common one. Its base is opened and made ready before anything is written: `done` says why not, for people.
    // The same realm again, at the same place: done already, unless characters of an earlier one of this number are there.
    void place_realm(std::int64_t realm, link::Expansion expansion, std::string place,
        std::function<void(cm::expected<void, std::string>)> const& done);
    // The game of a realm that is here, wherever its data are. Refused once it has characters, unless it is the same one.
    void change_game(std::int64_t realm, link::Expansion expansion, std::function<void(cm::expected<void, std::string>)> const& done);

    // Commits what is queued in every base. Nothing is called afterwards.
    void stop();

private:
    struct Impl;
    explicit Bases(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

} // namespace cm::vault
