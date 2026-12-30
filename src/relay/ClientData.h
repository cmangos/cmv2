// SPDX-License-Identifier: MIT
// What a client asks the server to keep for it (game/client/packets/AccountData.h): its settings, its keys, its macros, its windows, in
// 8 slots, and the tutorials its account has seen. The store keeps them (link/msg/StoreClient.h); no map ever hears of them. One of
// these for each client, for its session.
//
//   load()             asked as its character goes in: what is kept of each slot, and the tutorials, so that both are there when it
//                      arrives. A store that does not answer keeps nobody out: past `wait` the player goes in without them, and they
//                      are asked for until they come (Hooks::late)
//   nothing is kept    is said when it is known, never instead of "not read yet": the client would send its own files, maybe older ones,
//                      over the good copies. Not told, it waits: no key and no macro until then, and nothing is lost
//   3.3.5a             knows a slot by the time the client gave with it, the others by a digest of its text. Its client asks for the
//                      account's at the character screen (load() of nobody) and hears them again as it goes in, then its character's.
//                      Each text it sends is acknowledged. At the screen a character's slot is nobody's: not kept
//   a slot is written  one write at a time, the newest text only, at most one each write_every, for one client can make the relay unpack
//                      what it likes. A text above the limit, or that cannot be read, empties the slot: the older one, left there,
//                      would come back over it. 1.12.1 sends such texts: it gives the packed text no more room than the text itself, so
//                      the end of a short one (a macro or two) is cut. Its client keeps it, and gives it again each time
//   a slot is asked    for once an entry, as the client does (again: nothing). What waits to be written is given back, else what the
//                      store has, however long it takes: until then the client uses its own file for nothing
//   the tutorials      the whole field after a change, one write at a time too. Until they are read, all seen: nothing pops up. They are
//                      always told: a client that never heard of them breaks at the first
//
// Known limits. The client believes that what it sent is kept: a write that is lost all the same (the store away for give_up, or as the
// client leaves) gives it back the older text the next time. With two computers, the client's own rule says which file wins.
//
// On the relay's thread. finish() when the client is gone: what it said last is still written, and its session is closed after that only,
// for the store takes nothing of a closed one.
#pragma once

#include "game/client/Version.h"
#include "game/client/packets/AccountData.h"
#include "game/client/tables/gen/Opcodes.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Connection.h>
#include <cm/link/msg/StoreClient.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::relay
{

class ClientData : public std::enable_shared_from_this<ClientData>
{
public:
    using Clock = std::chrono::steady_clock;

    enum class Late : std::uint8_t
    {
        settings,
        tutorials,
    };

    struct Hooks
    {
        std::function<std::shared_ptr<link::Connection>()> store; // nothing while it is not there
        std::function<std::uint64_t()> next_key;
        std::function<void(client::Opcode, std::span<const std::uint8_t>)> send;
        std::function<void(Late)> late; // read at last, after `done`
        std::function<void(std::string const&)> warn;
        std::chrono::milliseconds request_timeout{8'000};
        std::chrono::milliseconds again{200};       // what the store did not answer
        std::chrono::milliseconds again_late{1'000}; // the same, once nobody waits for it at the door
        std::chrono::milliseconds write_every{1'000};
        std::chrono::milliseconds give_up{60'000}; // a write that is not taken
        std::chrono::milliseconds last{2'000};     // the same, once its client is gone
    };

    ClientData(boost::asio::any_io_executor executor, client::Expansion version, std::uint64_t session, std::uint32_t account, Hooks hooks);

    // `character` 0: at the character screen, the account's alone. `done` is called once, when all is read or after `wait`; never when
    // another load() came meanwhile, or finish().
    void load(std::uint32_t character, std::chrono::milliseconds wait, std::function<void()> done);
    // `done` once nothing more is being written; at once when nothing is.
    void finish(std::function<void()> done);

    [[nodiscard]] bool known() const noexcept { return m_known; } // what is kept of the slots
    [[nodiscard]] bool loading() const noexcept { return m_load != 0 && !m_known; }
    [[nodiscard]] std::uint32_t character() const noexcept { return m_character; }

    // As they are now. `slots`: those that 3.3.5a's is told.
    [[nodiscard]] std::vector<std::uint8_t> tutorial_flags() const;
    [[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> account_data_times(std::uint32_t slots) const;

    // What its client sends. An error: it is not what a client sends, and nothing changed.
    cm::expected<void, std::string> on_update(std::span<const std::uint8_t> body);
    cm::expected<void, std::string> on_request(std::span<const std::uint8_t> body);
    cm::expected<void, std::string> on_tutorial_flag(std::span<const std::uint8_t> body);
    void on_tutorial_clear();
    void on_tutorial_reset();

private:
    struct Content
    {
        std::uint32_t character = 0; // 0: the account's
        client::AccountData data;
    };
    struct Slot
    {
        std::optional<Content> writing; // the store is asked
        std::optional<Content> waiting; // the newest, to write next
        bool resting = false;           // written a moment ago
        std::uint64_t asked = 0;        // by its client, during this load()
    };

    void load_slots(std::uint64_t load);
    void load_tutorials(std::uint64_t load);
    void loaded(Late what);
    [[nodiscard]] std::optional<client::AccountDataDigest> digest_of(client::AccountData const& data) const; // nothing: it cannot be kept
    void said(std::string const& line); // of what a client can do as often as it likes: once
    void write_next(std::uint8_t slot);
    void write_ended(std::uint8_t slot);
    void write_tutorials();
    void last_ended();
    void read_slot(std::uint8_t slot, std::uint64_t load);
    void give(client::AccountData data) const;
    void after(std::chrono::milliseconds delay, std::function<void()> work);
    [[nodiscard]] std::chrono::milliseconds pace() const noexcept { return m_done ? m_hooks.again : m_hooks.again_late; }
    [[nodiscard]] bool by_time() const noexcept { return m_version == client::Expansion::wotlk; }
    [[nodiscard]] static bool of_character(std::uint8_t slot) noexcept { return (client::character_slots_mask >> slot & 1U) != 0; }
    [[nodiscard]] std::uint32_t owner_of(std::uint8_t slot) const noexcept { return of_character(slot) ? m_character : 0; }
    [[nodiscard]] bool is_nobodys(std::uint8_t slot) const noexcept { return m_character == 0 && of_character(slot); }

    template <class Request>
    void read(Request request, std::uint64_t load, std::function<void(typename Request::Reply&&)> then, std::function<void()> again);
    // Asked again under the same key until the store takes it or refuses it, or `until`.
    template <class Request>
    void write(std::shared_ptr<Request const> request, Clock::time_point until, std::string what, std::function<void()> ended);

    boost::asio::any_io_executor m_executor;
    client::Expansion m_version;
    std::uint64_t m_session;
    std::uint32_t m_account;
    Hooks m_hooks;
    std::vector<std::weak_ptr<boost::asio::steady_timer>> m_timers;
    bool m_finished = false;
    std::size_t m_last = 0; // writes begun by finish(), and one for itself
    std::function<void()> m_closed;
    std::uint64_t m_load = 0; // the last load(): what comes for an older one is dropped
    std::function<void()> m_done;
    std::uint32_t m_character = 0;
    bool m_known = false;
    client::AccountDataDigests m_digests{};
    std::array<std::uint32_t, client::account_data_slots> m_times{}; // 3.3.5a; 0: nothing is kept
    std::array<Slot, client::account_data_slots> m_slots;
    std::optional<std::array<std::uint8_t, client::tutorial_bytes>> m_tutorials; // nothing: not read
    bool m_tutorials_writing = false;
    bool m_tutorials_changed = false; // since the last write
    bool m_said = false;
};

} // namespace cm::relay
