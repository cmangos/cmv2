// SPDX-License-Identifier: MIT
#include "map/world/Exploration.h"

#include "game/rewards/Explore.h"
#include "gamedata/Named.h"
#include "map/world/Chat.h"
#include "map/world/Death.h"
#include "map/world/Experience.h"
#include "map/world/Flights.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"
#include "rules/Game.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using gamedata::Explorable;
using rules::Rule;

namespace
{

// How finely its steps are looked at: the clients know the ground by squares of 33 yards. The official servers were seen to do it less finely.
constexpr float step = 5;

struct Explorer
{
    std::optional<Place> looked_from{}; // nothing: it has not, since it came, lived again or landed
    Earned owed{.by = Earned::By::exploring}; // for the place it came to
};

gamedata::Table<Explorable> const& all_places(MapCopy const& m)
{
    return m.shared().tables->explorable(m.shared().version);
}

std::vector<std::uint8_t> const* known(MapCopy const& m, entt::entity who)
{
    auto const& bits = m.registry().get<Character>(who).rows.character_bits;
    return bits ? &bits->explored_areas : nullptr;
}

std::uint32_t words_of_the_field()
{
    auto const slot = client::slot(Field::PLAYER_EXPLORED_ZONES_1);
    return slot ? slot->size : 0;
}

void show_word(MapCopy& m, entt::entity who, std::uint32_t word)
{
    auto const* const bits = known(m, who);
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i)
        if (auto const at = (std::size_t{4} * word) + i; bits != nullptr && at < bits->size())
            value |= std::uint32_t{(*bits)[at]} << (8 * i);
    m.set(who, Field::PLAYER_EXPLORED_ZONES_1, value, m.by(who), static_cast<std::uint16_t>(word));
}

Explorable const* place_of(MapCopy const& m, entt::entity who)
{
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    if (terrain == nullptr)
        return nullptr;
    auto const& at = m.place(who);
    auto const area = terrain->at(m.key().map, at.x, at.y, at.z).area;
    return area == 0 ? nullptr : all_places(m).find(area);
}

bool may_discover(MapCopy const& m, entt::entity who)
{
    return life_of(m, who) == Life::alive && !is_flying(m, who);
}

struct Found
{
    std::uint32_t area = 0;
    Earned earned{.by = Earned::By::exploring};
};

// Where it stands: it knows it from now on. Nothing: it did already.
std::optional<Found> discover(MapCopy& m, entt::entity who)
{
    m.registry().get<Explorer>(who).looked_from = m.place(who);
    auto const* const place = place_of(m, who);
    if (place == nullptr || place->level < 0 || !set_explored(m, who, *place, true))
        return std::nullopt;
    auto const& shared = m.shared();
    auto const& game = shared.game;
    rewards::ExploreTerms const terms{.above = game.of(Rule::xp_explore_above), .below = game.of(Rule::xp_explore_below), .loss = game.of(Rule::xp_explore_loss), .least = game.of(Rule::xp_explore_least)};
    auto const& table = (shared.own ? *shared.own : rules::original_game(shared.version)).explore;
    return Found{.area = place->id, .earned = {.amount = rewards::experience_of_place(table, terms, place->level, level_of(m, who)), .by = Earned::By::exploring}};
}

void look_around(MapCopy& m)
{
    std::vector<entt::entity> moved;
    for (auto const [who, explorer] : m.registry().view<Explorer>().each())
        if (!explorer.looked_from || !within(*explorer.looked_from, m.place(who), step))
            moved.push_back(who);
    for (auto const who : moved)
    {
        if (!may_discover(m, who))
            m.registry().get<Explorer>(who).looked_from.reset(); // it looks as soon as it may
        else if (auto const found = discover(m, who))
        {
            auto const given = give_experience(m, who, found->earned);
            m.send(who, Opcode::SMSG_EXPLORATION_EXPERIENCE, client::write_discovery({.area = found->area, .experience = given}));
        }
    }
}

void enter(MapCopy& m, entt::entity who)
{
    for (std::uint32_t word = 0; word < words_of_the_field(); ++word)
        show_word(m, who, word);
}

void land(MapCopy& m, entt::entity who)
{
    m.registry().emplace_or_replace<Explorer>(who);
}

void arrived(MapCopy& m, entt::entity who)
{
    if (auto const owed = std::exchange(m.registry().get<Explorer>(who).owed.amount, 0); owed != 0)
        give_experience(m, who, {.amount = owed, .by = Earned::By::exploring});
}

// --- .explore ---

std::string words_for(Explorable const& place)
{
    return std::format("{} ({})", place.name, place.id);
}

void say_where(MapCopy& m, entt::entity who)
{
    auto const all = all_places(m).rows();
    auto const* const place = place_of(m, who);
    if (place == nullptr)
        system_line(m, who, "The place where you are is not known: its terrain is not here, or it has no name.");
    else
        system_line(m, who, std::format("{}, level {}: {}.", words_for(*place), place->level, place->level < 0 ? "known to all" : has_explored(m, who, *place) ? "discovered" : "not discovered"));
    system_line(m, who, std::format("{} places discovered, of {}.", std::ranges::count_if(all, [&](Explorable const& one) { return has_explored(m, who, one); }), all.size()));
}

// .explore; .explore all; .explore none; .explore goldshire; .explore remove 87
void on_command(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::size_t most_told = 12;
    auto const& all = all_places(m);
    if (all.size() == 0)
        return system_line(m, who, "The places are in the client's data, which are not here: cm extract.");
    auto name = words.rest();
    if (name.empty())
        return say_where(m, who);
    if (name == "all" || name == "none")
    {
        for (auto const& place : all.rows())
            if (place.level >= 0 || name == "none")
                set_explored(m, who, place, name == "all");
        return say_where(m, who);
    }
    bool const gives = !name.starts_with("remove ");
    if (!gives)
    {
        words.word();
        name = words.rest();
    }
    std::vector<Explorable const*> found;
    std::uint32_t id = 0;
    if (auto const [end, error] = std::from_chars(name.data(), name.data() + name.size(), id); error == std::errc{} && end == name.data() + name.size())
    {
        if (auto const* const one = all.find(id))
            found.push_back(one);
    }
    else
        found = gamedata::named(all, name);
    if (found.empty())
        return system_line(m, who, "There is no such place. .explore [all, none, [remove] number or name of a place]");
    if (found.size() == 1)
    {
        bool const changed = set_explored(m, who, *found.front(), gives);
        return system_line(m, who, std::format("{}: {}.", words_for(*found.front()), gives ? (changed ? "discovered" : "discovered already") : (changed ? "not discovered any more" : "it was not discovered")));
    }
    system_line(m, who, "Which one?");
    for (std::size_t i = 0; i < std::min(found.size(), most_told); ++i)
        system_line(m, who, words_for(*found[i]));
    if (found.size() > most_told)
        system_line(m, who, std::format("... and {} more.", found.size() - most_told));
}

} // namespace

bool has_explored(MapCopy const& m, entt::entity who, Explorable const& place)
{
    auto const* const bits = known(m, who);
    return bits != nullptr && place.bit / 8 < bits->size() && ((*bits)[place.bit / 8] >> (place.bit % 8) & 1U) != 0;
}

bool set_explored(MapCopy& m, entt::entity who, Explorable const& place, bool known_now)
{
    if (place.bit / 32 >= words_of_the_field() || has_explored(m, who, place) == known_now)
        return false;
    auto& rows = m.registry().get<Character>(who).rows;
    if (!rows.character_bits)
        rows.character_bits.emplace();
    auto& bits = rows.character_bits->explored_areas;
    bits.resize(std::max<std::size_t>(bits.size(), (place.bit / 8) + 1));
    bits[place.bit / 8] = static_cast<std::uint8_t>(bits[place.bit / 8] ^ 1U << (place.bit % 8));
    while (!bits.empty() && bits.back() == 0) // so they are kept
        bits.pop_back();
    show_word(m, who, place.bit / 32);
    return true;
}

std::optional<client::Discovery> discovery_at_arrival(MapCopy& m, entt::entity who)
{
    if (!may_discover(m, who))
        return std::nullopt;
    auto const found = discover(m, who);
    if (!found)
        return std::nullopt;
    m.registry().get<Explorer>(who).owed = found->earned;
    return client::Discovery{.area = found->area, .experience = experience_due(m, who, found->earned)};
}

void exploration(Subjects& to)
{
    to.enters(&enter);
    to.lands(&land);
    to.arrived(&arrived);
    to.step(Step::act, &look_around);
    to.command({"explore", &on_command});
}

} // namespace cm::map::world
