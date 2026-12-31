// SPDX-License-Identifier: MIT
// `.ship`: which ships there are, where each one is or goes, and when; with a name or a number: to the quay where it is, or where it comes next.
#include "map/world/Chat.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"
#include "map/world/Transports.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace cm::map::world
{

namespace
{

struct NextStop
{
    movement::ShipPath::Ship at;
    std::uint32_t arrives_in_ms = 0; // 0: it is there
    std::uint32_t leaves_in_ms = 0;
};

// Where it is moored, or will be next. Nothing: it never stops.
std::optional<NextStop> next_stop(MapCopy const& m, Ship const& ship)
{
    auto const period = ship.path.period_ms();
    auto const clock = m.now_ms() % period;
    std::optional<NextStop> out;
    for (auto const& stop : ship.path.stops())
    {
        bool const there = clock >= stop.arrives_ms && clock < stop.leaves_ms;
        auto const arrives = there ? 0 : (stop.arrives_ms + period - clock) % period;
        if (!out || arrives < out->arrives_in_ms)
            out = NextStop{.at = ship.path.at(stop.arrives_ms), .arrives_in_ms = arrives, .leaves_in_ms = there ? stop.leaves_ms - clock : arrives + (stop.leaves_ms - stop.arrives_ms)};
    }
    return out;
}

// By the nearest place that has one.
std::string name_of(MapCopy const& m, movement::ShipPath::Ship const& at)
{
    std::string out = std::format("map {}", at.map);
    float nearest = std::numeric_limits<float>::max();
    for (auto const& one : m.shared().tables->places(m.shared().version).named())
        if (one.name.starts_with("Quest"))
            continue; // the clients' own notes: no player knows these
        else if (auto const away = std::hypot(one.x - at.at.x, one.y - at.at.y); one.map == at.map && away < nearest)
        {
            nearest = away;
            out = one.name.substr(0, one.name.find(','));
        }
    return out;
}

std::string minutes(std::uint32_t ms)
{
    return std::format("{}:{:02}", ms / 60'000, ms / 1000 % 60);
}

std::string line_of(MapCopy const& m, Ship const& ship)
{
    auto const name = ship.kind.name.empty() ? "a ship" : ship.kind.name;
    auto const next = next_stop(m, ship);
    if (!next)
        return std::format("{} {}: it never stops", ship.entry, name);
    if (next->arrives_in_ms == 0)
        return std::format("{} {}: at {}, leaves in {}", ship.entry, name, name_of(m, next->at), minutes(next->leaves_in_ms));
    return std::format("{} {}: at {} in {}, leaves in {}", ship.entry, name, name_of(m, next->at), minutes(next->arrives_in_ms), minutes(next->leaves_in_ms));
}

// The nearest ground beside it, out of the water and about as high as its deck. Nothing: our terrain does not know any.
std::optional<Place> quay_of(MapCopy const& m, movement::ShipPath::Ship const& at)
{
    constexpr float nearest = 16; // not on it
    constexpr float farthest = 90;
    constexpr float above = 14;  // the middle of a ship is at the water, that of a zeppelin above its cabin
    constexpr float below = 32;
    constexpr int around = 72;
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    if (terrain == nullptr)
        return std::nullopt;
    for (float away = nearest; away <= farthest; away += 1)
        for (int i = 0; i < around; ++i)
        {
            auto const angle = 2 * std::numbers::pi_v<float> * static_cast<float>(i) / around;
            auto const x = at.at.x + (away * std::cos(angle));
            auto const y = at.at.y + (away * std::sin(angle));
            auto const floor = terrain->at(at.map, x, y, at.at.z + above);
            bool const known = floor.ground == terrain::Ground::known || floor.building;
            if (known && floor.height > at.at.z - below && (!floor.water || floor.water->level < floor.height - 1))
                return Place{.x = x, .y = y, .z = floor.height + 0.5F, .orientation = angle < std::numbers::pi_v<float> ? angle + std::numbers::pi_v<float> : angle - std::numbers::pi_v<float>};
        }
    return std::nullopt;
}

std::string small(std::string text)
{
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// .ship [name or number]
void ship(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const& ships = fleet_of(m.shared()).ships;
    if (ships.empty())
        return system_line(m, who, "No ship sails: their ways are in the client's data, which are not here: cm extract.");
    auto const asked = small(std::string{words.rest()});
    std::vector<Ship const*> found;
    for (auto const& one : ships)
        if (asked.empty() || std::to_string(one->entry) == asked || small(one->kind.name).contains(asked) ||
            (next_stop(m, *one) && small(name_of(m, next_stop(m, *one)->at)).contains(asked)))
            found.push_back(one.get());
    if (found.empty())
        return system_line(m, who, "No ship has this name, nor goes there next.");
    if (asked.empty() || found.size() > 1)
    {
        for (auto const* const one : found)
            system_line(m, who, line_of(m, *one));
        return;
    }
    system_line(m, who, line_of(m, *found.front()));
    auto const next = next_stop(m, *found.front());
    if (!next)
        return;
    if (auto const quay = quay_of(m, next->at))
        send_to(m, who, {.map = next->at.map, .place = *quay});
    else
        system_line(m, who, m.shared().tables->terrain(m.shared().version) == nullptr ? "Where its quay is, only the terrain says, and it is not here: cm extract." : "It has no quay there.");
}

} // namespace

std::optional<Place> quay_near(MapCopy const& m, Ship const& ship, Place const& near)
{
    std::vector<movement::ShipPath::Ship> all;
    for (auto const& stop : ship.path.stops())
        if (auto const at = ship.path.at(stop.arrives_ms); at.map == m.key().map)
            all.push_back(at);
    std::ranges::stable_sort(all, {}, [&](auto const& one) { return std::hypot(one.at.x - near.x, one.at.y - near.y); });
    for (auto const& one : all)
        if (auto out = quay_of(m, one))
            return out;
    return std::nullopt;
}

void quays(Subjects& to)
{
    to.command({"ship", &ship});
}

} // namespace cm::map::world
