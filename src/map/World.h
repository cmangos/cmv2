// SPDX-License-Identifier: MIT
// The world of one realm: its players come, walk, see each other, talk around them, leave. No network, no file, no clock of its own; one
// thread. This is what is seen of it from outside: each map has its own registry of entities, each subject its own file, in world/. To
// add one: world/Subjects.h.
//
// What a client says is bounded and checked; what cannot be is ignored. Its player's place is what it says, within the map.
#pragma once

#include "game/client/packets/World.h"
#include "map/Arrival.h"
#include "map/Post.h"
#include "rules/Game.h"
#include "map/Tables.h"

#include <cm/link/msg/Session.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialMap.h>
#include <cm/log/Log.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::map
{

using Clock = std::chrono::steady_clock;
using Guid = std::uint32_t; // of a player: its character's number

class World;
namespace world
{
class MapCopy;
struct Shared;
[[nodiscard]] Shared& shared_of(World& world); // for the tests: nobody else looks inside
} // namespace world

// How the program does it. What a server may want otherwise is not here: rules/Rules.h.
struct WorldRules
{
    float look_again = 10; // who moved less has not looked around again
    std::chrono::milliseconds margin{150}; // the first movement after a stand is told that much later: world/Retention.h
    std::chrono::milliseconds order{3'000}; // a client that does not say it obeyed
    std::chrono::milliseconds loading{120'000}; // one that does not say it is ready, on its way to another map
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
        std::function<void(Guid)> moved{};   // to another map, or out of life or back to it: to be saved soon
        std::function<void(Guid)> lost{};    // on its way there, its client says nothing: cut it, and remove() it
        // Two exchange something: change() does it here, for the two or for neither, within this call, and it is to be kept for the two or for
        // neither: kept(), once it is. False: change() said no, or was not called. Without it, nothing is kept at all.
        std::function<bool(Guid, Guid, std::function<bool()> const& change)> together{};
        // The store is asked for this (Keeper::act): posted() has the answer. False: not now.
        std::function<bool(Guid, PostAction const&)> post{};
        std::function<void(Guid, std::uint64_t number, PostQuestion const&)> look{}; // answered() with the same number, not within this call
        std::function<void(Guid)> who_is{};  // a client asks for the name of one that never came in: named(), when it is known
    };

    World(link::Expansion version, std::shared_ptr<Tables const> tables, cm::log::Log& log, Handlers handlers, WorldRules rules = {});
    World(World const&) = delete;
    World& operator=(World const&) = delete;
    ~World();

    // False: its race is not known. Its client is told all it needs. `session` 0: it has no client, an AI leads it (world/Controllers.h).
    bool enter(std::uint64_t session, Character character, link::msg::AccountFact const& account, Clock::time_point now);
    void remove(Guid guid);
    // Silenced from now on, or no more.
    void set_account(Guid guid, link::msg::AccountFact const& account, Clock::time_point now);
    // A packet of its client.
    void packet(Guid guid, std::uint16_t number, std::span<const std::uint8_t> body, Clock::time_point now);
    void turn(Clock::time_point now);
    // The movements that are held until now go; a turn does it too. When the next is due: nothing, none is held.
    void release(Clock::time_point now);
    [[nodiscard]] std::optional<Clock::time_point> next_release() const;
    // For the corpses to come, given by the store; how many are left. Without one, who is dead waits for it to be released.
    void give_corpse_numbers(std::uint64_t first, std::uint64_t last);
    [[nodiscard]] std::uint64_t corpse_numbers_left() const noexcept;

    // What Handlers::post was asked for; nothing: it was not done. False: what it says could not be done here.
    [[nodiscard]] bool posted(Guid guid, link::msg::EconomyReply const* reply, Clock::time_point now);
    void answered(Guid guid, std::uint64_t number, PostAnswer const& answer, Clock::time_point now);
    void noticed(Guid guid, link::msg::Notice const& notice);
    void kept(Guid a, Guid b); // what Handlers::together was asked for them
    // Numbers for the items to come, that the store gave; how many are left.
    void give_item_ids(std::uint64_t first, std::uint64_t last);
    [[nodiscard]] std::uint64_t item_ids_left() const noexcept;

    // Its rows as they are now: where it stands on the ground, the time it played.
    [[nodiscard]] std::optional<Character> state(Guid guid, Clock::time_point now) const;
    [[nodiscard]] std::uint32_t account(Guid guid) const;
    // Its name, empty when there is no such character: a client takes it out of its lists then. Never say so without knowing.
    void named(client::NameAnswer const& who);
    // It was renamed while it was not here: who asks for its name learns the new one.
    void renamed(Guid guid);
    // 0: none.
    void set_guild(Guid guid, std::uint32_t guild, std::uint8_t rank);
    // Its group, or raid (0: none): they see each other's ghosts, and have spells for one another. Its subgroup there. Whether it leads it: all who see it know.
    void set_group(Guid guid, std::uint32_t group, std::uint8_t subgroup, bool leads);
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
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] link::Expansion version() const noexcept;
    void set_tables(std::shared_ptr<Tables const> tables);
    void set_rules(rules::Rules const& rules); // the original game until then
    void set_game(std::shared_ptr<rules::Game const> game); // the tables too: until then, those of Tables. Who plays is told what its level takes

private:
    void settle_companions(); // once the tables or the rules are others
    friend world::Shared& world::shared_of(World& world);
    std::unique_ptr<world::Shared> m_shared;
};

} // namespace cm::map
