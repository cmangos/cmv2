// SPDX-License-Identifier: MIT
// Who has which character: asked by the login service for a session, given to a map, given back.
//
//   login: reserve(Maria, this session) ---> free? kept for it, 30 s. In the world of a living map? it is asked back; busy
//          grant(Maria, that map) ---------> epoch + 1, on disk, then the answer
//   map:   load, write, write... ----------> decided by the database, against the row of the lease (Saves.h)
//          its last write gives it back
//   a map that is gone (dead), or silent for a minute while somebody wants its character: it is taken from it
//
// An account has one character in the world at a time, over every realm.
//
// The database is the truth; here is what it cannot know: what is reserved, which maps live. A start of the store frees all, so
// that whoever holds a character is known here. On the control thread, where every answer comes back; nobody waits.
#pragma once

#include "vault/db/Saves.h"
#include "vault/server/Bases.h"

#include <cm/link/msg/StoreCentre.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/log/Log.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::vault
{

struct HolderTimes
{
    std::chrono::milliseconds reservation{30'000};
    std::chrono::milliseconds silence{60'000};      // a map without a link: its characters can be taken
    std::chrono::milliseconds never_loaded{30'000}; // given to a map that did nothing with it
    std::chrono::milliseconds ask_again{10'000};    // asked back, and it did not come
    std::chrono::milliseconds other_leaves{23'000}; // the account's other character, whose player is gone: a map sees it within 20 s
};

struct HolderStats
{
    std::size_t held = 0;
    std::size_t reserved = 0;
    std::uint64_t given = 0;
    std::uint64_t loads = 0;
    std::uint64_t writes = 0; // answered: applied, or already
    std::uint64_t refused = 0;
};

class Holders
{
public:
    using Clock = std::chrono::steady_clock;
    // A living map is asked for a character of its own.
    using AskBack = std::function<void(ProcessId, std::uint32_t character, Epoch, link::msg::ReturnReason)>;

    Holders(Bases& bases, cm::log::Log& log, HolderTimes times, std::function<std::int64_t()> unix_now, AskBack ask_back);
    // What the writes of the maps changed for others than their characters; before the map hears that it is written.
    void set_on_news(std::function<void(News const&)> on_news) { m_on_news = std::move(on_news); }

    // --- The login service ---
    void reserve(link::msg::LeaseReserve const& wanted, std::function<void(link::msg::Reserved)> done);
    // `realm`: the one the map serves; nothing: no such map.
    void grant(link::msg::LeaseGrant const& wanted, std::optional<std::int64_t> realm, std::function<void(link::msg::Granted)> done);
    struct Now
    {
        ProcessId process = 0;
        Epoch epoch = 0;
    };
    // The map that has it, on the disk; nothing: none.
    [[nodiscard]] std::optional<Now> held_now(std::int64_t realm, std::uint32_t character) const;
    // Nothing: it cannot be known now.
    void find(link::msg::HolderOf const& wanted, std::function<void(std::optional<link::msg::Holder>)> done);
    // The account is about to be erased, and enters no world any more. True: no map has a character of it. False: they were asked to
    // leave, or are being taken from a map that is gone: ask again.
    void send_away(std::uint32_t account, std::function<void(bool)> const& done);
    // The map is gone for good. False: not written yet, to ask again.
    void dead(ProcessId process, std::function<void(bool)> const& done);

    // --- A map ---
    struct Welcome
    {
        std::vector<link::msg::LeaseAnswer> leases;
        std::vector<std::uint32_t> freed;
    };
    // It comes, or comes back, and says what it holds. Nothing: ask again.
    void hello(MapOf const& map, std::vector<link::msg::HeldLease> const& held, std::function<void(std::optional<Welcome>)> done);
    void link_down(ProcessId process);
    // Nothing: ask again.
    void load(MapOf const& map, std::uint32_t character, Epoch epoch, std::function<void(std::optional<link::msg::CharacterImageReply>)> done);
    // One answer for each once it is on disk; none at all: it could not be written, and the map sends it again.
    void write(MapOf const& map, std::vector<link::msg::WriteEntry> writes, std::vector<link::msg::ItemUnits> consumed,
        std::function<void(std::span<Answer const>)> done);
    // It cannot play what it loaded: the character is set aside. Nothing: ask again.
    void refuse(MapOf const& map, std::uint32_t character, Epoch epoch, std::string const& why,
        std::function<void(std::optional<link::msg::QuarantineResult>)> done);
    // It was asked for a character that it never loaded.
    void not_loaded(ProcessId process, std::uint32_t character, Epoch epoch);

    // --- Time ---
    void tick();  // about once a second
    void close(); // nothing is given any more: the store stops
    [[nodiscard]] HolderStats stats() const;

private:
    struct Key
    {
        std::int64_t realm = 0;
        std::uint32_t character = 0;
        auto operator<=>(Key const&) const = default;
    };
    struct Session
    {
        std::uint64_t relay = 0;
        std::uint64_t id = 0;
        bool operator==(Session const&) const = default;
    };
    struct Reservation
    {
        Session session;
        std::uint32_t account = 0;
        Clock::time_point until;
    };
    struct Held
    {
        ProcessId process = 0;
        Epoch epoch = 0;
        Session session;
        std::uint32_t account = 0;
        bool changing = true; // being given, or freed: not on disk yet
        bool loaded = false;
        Clock::time_point given_at;
        std::optional<Clock::time_point> asked_back;
        std::optional<Clock::time_point> kept_waiting; // since when another character of the account waits for it to leave
    };
    struct Map
    {
        bool dead = false;
        bool linked = false;
        Clock::time_point silent_since;
    };
    struct Candidate;

    [[nodiscard]] Map& map_of(ProcessId process);
    [[nodiscard]] bool lives(ProcessId process) const;
    [[nodiscard]] Held* held_by(ProcessId process, Key const& key, Epoch epoch); // on disk, and not being changed
    void ask_back(Key const& key, Held& held);
    // The characters of the account that a map has: asked to leave when it lives.
    struct InTheWay
    {
        bool busy = false;
        std::vector<Key> left_behind; // of maps that are gone: to take from them
    };
    [[nodiscard]] InTheWay make_way(std::uint32_t account, std::optional<Key> const& itself);
    void decide(link::msg::LeaseReserve const& wanted, Candidate const& found, std::function<void(link::msg::Reserved)> const& done);
    // Those that are held and not being changed already; true once it is on disk (at once when there is none).
    void free(std::vector<Key> const& keys, Left left, std::function<void(bool)> const& done);

    Bases& m_bases;
    cm::log::Log& m_log;
    HolderTimes const m_times;
    std::function<std::int64_t()> m_unix_now;
    AskBack m_ask_back;
    std::function<void(News const&)> m_on_news;
    std::map<Key, Held> m_held;
    std::map<Key, Reservation> m_reserved;
    std::map<ProcessId, Map> m_maps;
    HolderStats m_stats;
    bool m_closed = false;
};

} // namespace cm::vault
