// SPDX-License-Identifier: MIT
// An empty world, that of one realm, all its maps together: its players come, walk, see each other, talk around them, leave. No
// network, no file, no clock of its own; one thread. To be replaced by the real one.
//
//   seeing     who comes within 100 yards is seen, both ways, until 125; looked at again once it moved 10 yards. All that a
//              client learns of the others goes in one update per turn
//   moving     told to those who see it as soon as it is read, at the time its client gave, brought to our clock: the others' clients
//              replay the time between two movements, not the time they come. The difference between the two clocks is taken again
//              only while the player stands
//   talking    heard around, by the distance; its language goes with it, each client makes what it can of it
//   leaving    20 seconds, seated; at once for a game master. A player whose client is gone leaves at once: nothing can hurt it here
//
// What a client says is bounded and checked; what cannot be is ignored. Its player's place is what it says, within the map.
#pragma once

#include "game/client/Handlers.h"
#include "game/client/packets/World.h"
#include "map/Arrival.h"
#include "map/Tables.h"

#include <cm/link/msg/Session.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialMap.h>
#include <cm/log/Log.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::map
{

using Clock = std::chrono::steady_clock;
using Guid = std::uint32_t; // of a player: its character's number

struct WorldRules
{
    float seen = 100;
    float lost = 125;
    float look_again = 10;
    float say = 25;
    float yell = 300;
    std::chrono::milliseconds logout{20'000};
    std::chrono::milliseconds order{3'000}; // a client that does not say it obeyed
};

// How a player is, for those of its group who do not see it (link::msg::member_status), from what the others would see. In its version.
[[nodiscard]] std::uint16_t member_status(Fields const& fields);

class World
{
public:
    struct Handlers
    {
        std::function<void(std::span<const std::uint64_t> sessions, client::Opcode, Bytes const&)> send;
        std::function<void(Guid)> logged_out;               // its time is over: remove() it
        std::function<void(Guid, std::string_view)> flooded; // the same, its client cut
        std::function<void(Guid)> changed{}; // its facts()
        std::function<void(Guid)> who_is{};  // a client asks for the name of one that never came in: named(), when it is known
    };

    World(link::Expansion version, std::shared_ptr<Tables const> tables, cm::log::Log& log, Handlers handlers, WorldRules rules = {});
    World(World const&) = delete;
    World& operator=(World const&) = delete;

    // False: its race is not known. Its client is told all it needs.
    bool enter(std::uint64_t session, Character character, link::msg::AccountFact const& account, Clock::time_point now);
    void remove(Guid guid);
    // Silenced from now on, or no more.
    void set_account(Guid guid, link::msg::AccountFact const& account, Clock::time_point now);
    // A packet of its client.
    void packet(Guid guid, std::uint16_t number, std::span<const std::uint8_t> body, Clock::time_point now);
    void turn(Clock::time_point now);

    // Its rows as they are now: where it stands on the ground, the time it played.
    [[nodiscard]] std::optional<Character> state(Guid guid, Clock::time_point now) const;
    [[nodiscard]] std::uint32_t account(Guid guid) const;
    // Its name, empty when there is no such character: a client takes it out of its lists then. Never say so without knowing.
    void named(client::NameAnswer const& who);
    // It was renamed while it was not here: who asks for its name learns the new one.
    void renamed(Guid guid);
    // 0: none.
    void set_guild(Guid guid, std::uint32_t guild, std::uint8_t rank);
    // Of its group: all who see it know.
    void set_leader(Guid guid, bool leads);
    // What the others know of it from afar.
    [[nodiscard]] std::optional<link::msg::GameFacts> facts(Guid guid) const;
    // What those of its group are shown who do not see it here: `seen_by` do.
    struct Afar
    {
        link::msg::MemberStats stats;
        std::vector<Guid> seen_by;
    };
    [[nodiscard]] std::optional<Afar> afar(Guid guid) const;
    // Everyone in it, in the order of their numbers, for who looks at them from outside the game.
    struct Present
    {
        Character const& character; // as it was given
        std::int64_t level = 0;
        std::uint32_t map = 0;
        std::uint32_t zone = 0;
        float x = 0;
        float y = 0;
        float z = 0;
        Clock::time_point entered;
    };
    void each(std::function<void(Present const&)> const& tell) const;
    [[nodiscard]] std::size_t size() const noexcept { return m_players.size(); }
    [[nodiscard]] link::Expansion version() const noexcept { return m_version; }
    void set_tables(std::shared_ptr<Tables const> tables) { m_tables = std::move(tables); }

private:
    struct Place
    {
        std::uint32_t map = 0;
        float x = 0;
        float y = 0;
        float z = 0;
        float orientation = 0;
    };
    struct Order // to stand rooted, or to walk again: not obeyed yet
    {
        std::uint32_t counter = 0;
        bool root = false;
    };
    struct Sync // the clocks: a question every 10 s, since 2.4.3
    {
        struct Sample
        {
            std::uint32_t round_trip = 0;
            std::uint32_t delta = 0;
        };
        std::uint32_t counter = 0;
        Clock::time_point next;
        std::map<std::uint32_t, std::uint32_t> asked; // by counter, our time then
        std::vector<Sample> samples;                  // the last ones
    };
    struct Player
    {
        std::uint64_t session = 0;
        Character character; // as it was given
        link::msg::AccountFact account;
        Clock::time_point account_at; // its silence counts from there
        Clock::time_point entered;
        link::Faction side = link::Faction::alliance;
        std::uint32_t languages = 0;
        std::string away; // what it says while it is
        Fields fields;

        Place place;
        Place ground; // where it last stood on it: it is saved there
        std::uint32_t zone = 0;
        client::MovementInfo motion; // the last one, at its client's time
        bool moved = false;          // it said one
        bool still = true;
        std::uint32_t delta = 0;     // our clock less its client's
        std::uint32_t told_ms = 0;   // the time of the last one, as the others know it
        Clock::time_point moved_at;
        std::uint32_t orders = 0;
        std::vector<Order> pending;
        bool rooted = false;
        Clock::time_point rooted_at;
        std::int64_t second = 0; // of its moves
        std::uint32_t moves = 0;

        std::optional<Clock::time_point> leaves;
        Sync sync;

        std::set<Guid> seen;
        std::vector<Guid> appeared;       // told at the end of the turn
        std::vector<std::uint64_t> gone;  // likewise
        std::optional<Place> looked_from; // nothing: it has not looked yet
        std::uint64_t cell = 0;
        bool made = false; // for its own client
    };
    using Handler = void (World::*)(Player&, std::span<const std::uint8_t>);

    void add_handlers();
    void send(Player const& to, client::Opcode opcode, Bytes const& body) const;
    void send(std::span<const std::uint64_t> sessions, client::Opcode opcode, Bytes const& body) const;
    [[nodiscard]] std::vector<std::uint64_t> watchers(Player const& of, bool itself) const;

    // World.cpp
    void look(Player& player);
    void tell_sights(Player& player);
    void tell_fields();
    void ask_clock(Player& player);
    void create(Player& player);
    void on_logout(Player& player, std::span<const std::uint8_t> body);
    void on_logout_cancel(Player& player, std::span<const std::uint8_t> body);
    void on_name(Player& player, std::span<const std::uint8_t> body);
    void on_played(Player& player, std::span<const std::uint8_t> body);
    void on_time(Player& player, std::span<const std::uint8_t> body);
    void on_mail_time(Player& player, std::span<const std::uint8_t> body);
    void on_zone(Player& player, std::span<const std::uint8_t> body);
    void on_raids(Player& player, std::span<const std::uint8_t> body);
    void on_ticket(Player& player, std::span<const std::uint8_t> body);

    // WorldMoves.cpp
    void on_move(Player& player, std::span<const std::uint8_t> body);
    void on_move_untold(Player& player, std::span<const std::uint8_t> body);
    void on_time_skipped(Player& player, std::span<const std::uint8_t> body);
    void on_root_ack(Player& player, std::span<const std::uint8_t> body);
    void on_unroot_ack(Player& player, std::span<const std::uint8_t> body);
    void on_time_sync(Player& player, std::span<const std::uint8_t> body);
    void on_order_ack(Player& player, std::span<const std::uint8_t> body, bool root);
    bool read_move(Player& player, std::span<const std::uint8_t> body, client::MovementInfo& out);
    void move(Player& player, client::MovementInfo info, client::Opcode told, bool relayed);
    void halt(Player& player);
    void tell_moved(Player& player, client::MovementInfo info, client::Opcode opcode);
    void order_root(Player& player, bool root);
    [[nodiscard]] std::uint32_t now_ms() const;
    [[nodiscard]] client::MovementInfo motion_now(Player const& player) const;

    // WorldChat.cpp
    void on_chat(Player& player, std::span<const std::uint8_t> body);
    void on_text_emote(Player& player, std::span<const std::uint8_t> body);
    void on_emote(Player& player, std::span<const std::uint8_t> body);
    void on_stand_state(Player& player, std::span<const std::uint8_t> body);
    void on_low_level_raids(Player& player, std::span<const std::uint8_t> body);
    void away(Player& player, bool afk, std::string_view text);
    void changed(Player const& player) const;
    [[nodiscard]] bool may_speak(Player const& player) const;
    void system_line(Player const& player, std::string_view text) const;
    [[nodiscard]] std::vector<std::uint64_t> hearers(Player const& of, float range, std::optional<link::Faction> side = {}) const;
    static void stand(Player& player, std::uint8_t state);
    [[nodiscard]] static std::uint8_t stand_state(Player const& player);

    link::Expansion m_version;
    std::shared_ptr<Tables const> m_tables;
    cm::log::Log& m_log;
    Handlers m_handlers;
    WorldRules m_rules;
    client::HandlerTable<Handler> m_table;
    std::map<std::uint16_t, client::Opcode> m_moves; // those told to the others
    std::uint16_t m_number = 0; // the packet being read
    Clock::time_point m_now;
    std::map<Guid, Player> m_players;
    std::map<std::uint64_t, std::set<Guid>> m_cells;
    std::map<Guid, link::msg::CharacterIdentity> m_names; // of all who ever came in: a client may ask late
    std::map<Guid, std::set<Guid>> m_questions;           // names asked, and by whom
};

} // namespace cm::map
