// SPDX-License-Identifier: MIT
// What the maps ask, besides the saves of their characters: numbers for the items they will make, the mail, the auction house, the name of
// somebody.
//
//   map: IdReserve ------------------> numbers that nobody else has (Ids.h)
//        MailSend, MailTakeItem... --> what the character has now, once it is on the disk (Mail.h)
//        AuctionPost, AuctionBid... -> the same, of the auction house (Auctions.h)
//        AuctionListOwner, -Bidder --> what it sells, what it offers the most for
//        MailList, ItemText ---------> what is in its mailbox, what is written in a letter
//        NameQuery ------------------> who a character of its realm is, in the world or not
//   store: Notice -------------------> a letter arrived for this character, or will in so many seconds: the map counts them. Again
//                                      until it is heard, by whoever has the character by then. Nobody has it: its next map is told
//                                      when it loads it (CharacterImage::mail). Or what became of an auction of his
//
// What changes something has a key: asked again, its answer lost, it is given the same answer and nothing is done twice. The answers
// are kept in memory only: a store that starts again is a new era, where the maps drop their characters and ask nothing of the last
// one.
//
// Letters that are too old go back, or are gone, by themselves, and auctions end: looked for every minute.
//
// On the control thread of the store service. Nobody waits for the disk: an answer leaves once what it says is on it.
#pragma once

#include "vault/db/Economy.h"
#include "vault/db/Overdue.h"
#include "vault/server/Holders.h"

#include <cm/link/Connection.h>
#include <cm/link/Idempotent.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/log/Log.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::vault
{

class Goods
{
public:
    // A map is told of a letter; false: it does not have the character yet, or any more.
    using Tell = std::function<void(ProcessId, link::msg::Notice const&, std::function<void(bool heard)>)>;

    Goods(cm::log::Log& log, Bases& bases, Holders const& holders, std::function<std::int64_t()> unix_now,
        std::chrono::milliseconds look_every, Tell tell);
    Goods(Goods const&) = delete;
    Goods& operator=(Goods const&) = delete;
    ~Goods() = default;

    // A map of this realm. From the handler that accepts it.
    void accept(std::shared_ptr<link::Connection> const& connection, ProcessId process, std::int64_t realm);
    // It is gone, and holds nothing any more.
    void forget(ProcessId process);
    void tick(); // about once a second
    // Whoever this is for hears it, if a map has him.
    void tell(std::int64_t realm, Told const& told);
    void stop();

private:
    using Clock = std::chrono::steady_clock;

    // An answer, and who is to be told once it is on the disk.
    template <class T>
    struct Made
    {
        typename T::Reply reply;
        std::vector<Told> told{};
    };
    template <class T>
    using Work = std::function<cm::expected<Made<T>, store::Error>(store::Database&, MapOf const&, T const&)>;
    // Done once for its key, on the writer's thread.
    template <class T>
    void once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers, Work<T> work);
    template <class T>
    void act_once(std::shared_ptr<link::Connection> const& connection, MapOf const& from, link::KeyedResults<T>& answers);
    // Reads, after all that was written before.
    template <class T>
    void read(std::shared_ptr<link::Connection> const& connection, MapOf const& from, Work<T> work);

    // What the clock ends in one realm, a few at a time, from the oldest to the last.
    struct Pass
    {
        std::int64_t realm = 0;
        LookedAt after{};
        std::vector<Damaged> damaged{};
    };
    void clear_too_old(Pass pass);
    void end_auctions(Pass pass);
    // Said once, not at each look: they are looked at again, and may have been repaired.
    void say_damaged(std::string_view what, std::map<std::int64_t, std::set<std::int64_t>>& known, Pass const& pass);

    cm::log::Log& m_log;

    Bases& m_bases;
    Holders const& m_holders;
    std::function<std::int64_t()> m_unix_now;
    std::chrono::milliseconds const m_look_every; // for letters that are too old, auctions that are over
    Tell m_tell;
    std::map<ProcessId, std::int64_t> m_realms; // of each map
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true); // what comes afterwards is dropped
    link::KeyedResults<link::msg::IdReserve> m_ids;
    link::KeyedResults<link::msg::MailSend> m_sent;
    link::KeyedResults<link::msg::MailTakeItem> m_items_taken;
    link::KeyedResults<link::msg::MailTakeMoney> m_money_taken;
    link::KeyedResults<link::msg::MailRead> m_read;
    link::KeyedResults<link::msg::MailReturn> m_returned;
    link::KeyedResults<link::msg::MailDelete> m_deleted;
    link::KeyedResults<link::msg::AuctionPost> m_posted;
    link::KeyedResults<link::msg::AuctionBid> m_bids;
    link::KeyedResults<link::msg::AuctionBuyout> m_bought;
    link::KeyedResults<link::msg::AuctionCancel> m_cancelled;
    std::map<std::int64_t, std::set<std::int64_t>> m_damaged_mails;    // by realm: those already said
    std::map<std::int64_t, std::set<std::int64_t>> m_damaged_auctions; // the same
    std::vector<std::pair<std::int64_t, Told>> m_not_heard; // by realm: told again at the next tick
    Clock::time_point m_look_at{};
};

} // namespace cm::vault
