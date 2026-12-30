// SPDX-License-Identifier: MIT
// What a player writes to the game masters from its help window (game/client/packets/Ticket.h). The store keeps it (link/msg/StoreTicket.h); no
// map hears of it. One of these for each client, for as long as its character is in the world.
//
//   each demand     has one answer, whatever happens: a store that does not is an error for its player, never a silence
//   an answer       of a game master: a window of its own in 3.3.5a, closed once its player has read it; lines of the chat before, and it is
//                   read then. Who was not there hears it as it comes back: each client asks at its entry
//   it is over      3.3.5a's client believes that it has a ticket until it is told otherwise, and writes no new one: it is told so before it
//                   hears that there is none
//
// On the relay's thread.
#pragma once

#include "game/client/Version.h"
#include "game/client/tables/gen/Opcodes.h"

#include <cm/link/Connection.h>
#include <cm/link/msg/StoreTicket.h>

#include <boost/asio/any_io_executor.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::relay
{

class Tickets : public std::enable_shared_from_this<Tickets>
{
public:
    using Clock = std::chrono::steady_clock;

    struct Hooks
    {
        std::function<std::shared_ptr<link::Connection>()> store; // nothing while it is not there
        std::function<std::uint64_t()> next_key;
        std::function<void(client::Opcode, std::span<const std::uint8_t>)> send;
        std::chrono::milliseconds attempt{2'000};
        std::chrono::milliseconds again{200};
        std::chrono::milliseconds give_up{8'000}; // then its player is told that it failed
        std::chrono::milliseconds between{5'000}; // two texts of one player; sooner, the second is refused
    };

    Tickets(boost::asio::any_io_executor executor, client::Expansion version, std::uint64_t session, std::uint32_t account, std::uint32_t character, Hooks hooks);

    // False: not one of its packets.
    [[nodiscard]] bool take(client::Opcode opcode, std::span<const std::uint8_t> body);
    // A game master did something of it.
    void changed(link::msg::TicketChange change);

private:
    void show();
    void shown(link::msg::TicketFound const& found);
    void no_ticket();
    void create(std::span<const std::uint8_t> body);
    void update(std::span<const std::uint8_t> body);
    void edit(link::msg::TicketVerb verb, std::function<void(link::msg::TicketResult)> then, std::uint8_t category = 0, std::string text = {});
    [[nodiscard]] bool too_soon() const;
    void say(std::string_view text) const;
    // Until the store answers, or for too long: nothing then.
    template <class Request>
    void ask(Request request, std::function<void(typename Request::Reply const*)> then);

    boost::asio::any_io_executor m_executor;
    client::Expansion m_version;
    std::uint64_t m_session;
    std::uint32_t m_account;
    std::uint32_t m_character;
    Hooks m_hooks;
    Clock::time_point m_written{}; // the last text that was taken
    bool m_writes = false;         // the store is asked to write
    bool m_shows = false;          // it is asked what there is
    bool m_shows_again = false;
    bool m_has_one = false; // its client believes so
};

// Those of a client that are read here.
[[nodiscard]] std::vector<client::Opcode> ticket_opcodes();

} // namespace cm::relay
