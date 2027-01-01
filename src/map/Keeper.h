// SPDX-License-Identifier: MIT
// The characters of a world, at the store: loaded when they are given to it, saved while they play, given back. A world has its own
// link there, with a key made at its start: whatever is left of an older one is no longer let in.
//
//   a write      the values as they are, and a number: 1, 2, 3 under the epoch it was given at. Kept until the store has it on its
//                disk, sent again when nothing answers; written twice, it is the same. Its place and its progress each time, and of the
//                rest what changed since the last one
//   a sheet      one that has none (it never played since there are) is given an empty one, with its first write
//   it leaves    its last write gives it back with it: it is out only once that is on the disk. It says whether its player quit the
//                game: the first reason counts, for a client that is cut once its time was over did quit
//   together     two that give each other something: one write for the two, that the store keeps as a whole or not at all. It fell on the
//                way: neither has it, whatever was played since; both are out, and come back as they are on the disk
//   an action    what the store alone can do, for it is about somebody else too (a letter): what it has is written by itself, then the action
//                takes the next number. Nothing is written of it until the store answers, and it must not change meanwhile; what the answer
//                says is then true here as it is there. Its player left without waiting: what the action did is in its last write
//   lost         the store started again, or gave it to another: nothing more is written, and its player is out
//
// One thread. What it says comes later, never from within a call.
#pragma once

#include "map/Arrival.h"
#include "map/Post.h"

#include <cm/link/Connection.h>
#include <cm/link/DurableOutbox.h>
#include <cm/link/Idempotent.h>
#include <cm/link/Keys.h>
#include <cm/link/Reconnector.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/link/msg/StoreName.h>
#include <cm/link/msg/World.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace cm::map
{

struct KeeperOptions
{
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;
    link::Fingerprint centre_key;
    std::string software = "cm";
    link::Transport transport = link::Transport::automatic;
    std::chrono::milliseconds every{30'000}; // a player's saves
    std::chrono::milliseconds again{250};
};

class Keeper : public std::enable_shared_from_this<Keeper>
{
public:
    using Guid = std::uint32_t;
    using Epoch = std::uint64_t;
    struct Handlers
    {
        std::function<std::optional<Character>(Guid)> state; // as it is now; nothing: it is not in the world
        std::function<void(Guid, link::msg::WorldLeftReason)> wanted; // give it back, with leave()
        std::function<void(Guid, link::msg::WorldLeftReason)> left;
        std::function<void()> on_ready; // or not any more
        std::function<void(link::msg::CharacterName const&)> named{};
        std::function<void(link::msg::ReserveKind, std::uint64_t first, std::uint64_t last)> reserved{}; // what reserve() asked
        std::function<void(Guid, link::msg::Notice const&)> notice{}; // something for it, that the store did
    };
    using Loaded = std::function<void(cm::expected<Character, link::msg::WorldEnterResult>)>;

    [[nodiscard]] static cm::expected<std::shared_ptr<Keeper>, std::string> open(
        boost::asio::io_context& io, cm::log::Log& log, std::string name, KeeperOptions options, Handlers handlers);
    Keeper(Keeper const&) = delete;
    Keeper& operator=(Keeper const&) = delete;

    [[nodiscard]] link::Fingerprint const& key() const noexcept { return m_key; }
    [[nodiscard]] bool ready() const noexcept { return m_ready; }
    [[nodiscard]] bool holds(Guid guid) const { return m_held.contains(guid); }
    [[nodiscard]] std::size_t waiting() const { return m_outbox->stats().entries; }

    void load(Guid guid, Epoch epoch, Loaded done);
    // Its last write, with what it is now: take it out of the world after this. `left` says when it is on the disk, and `why`.
    void leave(Guid guid, link::msg::WorldLeftReason why);
    // It is written at the next turn, without waiting for its hour.
    void soon(Guid guid);
    // What each of the two has is written by itself, change() is made in the world, and what it changed is written, for the two at once. False:
    // nothing changed; change() said no, or was not even called, the store being away or one of the two on its way out. `kept`: it is on
    // the disk. It never is: both are out, `left` says so.
    [[nodiscard]] bool together(Guid a, Guid b, std::function<bool()> const& change, std::function<void()> kept);
    // `done` has the answer, unless it left meanwhile: nothing, the action was not done. It makes in the world what the answer says, and says
    // whether it could: else what the store has is right, and its player is out. False: not now, and `done` is not called.
    using Acted = std::function<bool(link::msg::EconomyReply const*)>;
    [[nodiscard]] bool act(Guid guid, PostAction const& action, Acted done);
    // Looked at after all that was written before. `done` always has an answer, maybe within this call.
    void look(Guid guid, PostQuestion const& question, std::function<void(PostAnswer const&)> done);
    // Who has this number? The answer comes by `named`, however long the store is away: one that did not answer never says `unknown`.
    void who_is(Guid guid) { m_unnamed.insert(guid); }
    // Numbers for what is to come: `reserved` has them once they are ours for good. Asked while some of its kind are waited for: nothing more is.
    void reserve(link::msg::ReserveKind kind, std::uint32_t count);
    void turn(std::chrono::steady_clock::time_point now); // the saves that are due, the names asked
    void stop();

private:
    struct Held
    {
        Epoch epoch = 0;
        bool in_world = false;
        link::msg::gen::CharacterRows rows;   // all of them, as it is now
        link::msg::gen::CharacterRows sent;   // as its last write leaves it: the next one says what differs
        link::msg::gen::CharacterRows before; // as the one before that left it
        std::chrono::steady_clock::time_point next;
        std::optional<link::Seq> last; // it leaves with this one
        link::msg::WorldLeftReason why = link::msg::WorldLeftReason::logout;
        Loaded done; // while it is loaded
        bool acting = false;              // the store has not answered
        bool leaves_then = false;         // once it has: `rows` are what it was
        bool whole_then = false;
    };

    Keeper(boost::asio::io_context& io, cm::log::Log& log, std::string name, KeeperOptions options, Handlers handlers);
    void came(std::shared_ptr<link::Connection> const& connection);
    void hello(std::shared_ptr<link::Connection> const& connection);
    void drained(std::weak_ptr<link::Connection> const& to);
    void welcomed(link::msg::StoreWelcome const& welcome);
    void asked_back(std::shared_ptr<link::Connection> const& from, link::msg::ReturnCharacter const& wanted);
    void ask(Guid guid, Epoch epoch);
    void take_state(Guid guid, Held& held) const;
    template <class T>
    [[nodiscard]] bool act_as(Guid guid, T const& action, Acted done);
    void acted(Guid guid, Epoch epoch, cm::expected<link::msg::EconomyReply, link::Error> const& reply, Acted const& done);
    void noticed(std::shared_ptr<link::Connection> const& from, link::msg::Notice const& notice);
    void write(Guid guid, Held& held, bool leaves, bool whole);
    [[nodiscard]] bool shared_since(Guid guid, Epoch epoch, link::Seq from) const;
    void acknowledged(link::msg::DurableAck const& ack);
    void lose(Guid guid);
    void set_ready(bool ready);
    void ask_names(std::chrono::steady_clock::time_point now);
    void ask_reserves(std::chrono::steady_clock::time_point now);

    boost::asio::io_context& m_io;
    cm::log::Log& m_log;
    std::string m_name; // of its realm
    KeeperOptions m_options;
    Handlers m_handlers;
    link::Fingerprint m_key;
    std::shared_ptr<link::DurableOutbox> m_outbox;
    std::shared_ptr<link::Reconnector> m_link;
    std::map<Guid, Held> m_held;
    struct Exchange // of which the store said nothing yet
    {
        std::array<link::Numbered, 2> parts;
        std::function<void()> kept;
    };
    std::vector<Exchange> m_exchanges;
    std::set<Guid> m_unnamed; // to be asked
    std::chrono::steady_clock::time_point m_names_next;
    struct Reserve // that is waited for
    {
        std::uint64_t key = 0; // asked again with the same, it is given once
        std::uint32_t count = 0;
        bool asked = false;
        bool refused = false; // said
        std::chrono::steady_clock::time_point next;
    };
    std::map<link::msg::ReserveKind, Reserve> m_reserves;
    link::IdempotencyKeys m_keys; // never those of the process that was here before us: the store would give us its numbers again
    std::uint64_t m_era = 0;
    std::string m_last_error;
    bool m_ready = false;
    bool m_stopped = false;
};

} // namespace cm::map
