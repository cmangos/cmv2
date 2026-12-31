// SPDX-License-Identifier: MIT
#include "gamedata/Flights.h"

#include "gamedata/PathNodes.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <locale>
#include <ranges>
#include <set>
#include <sstream>

namespace cm::gamedata
{

namespace
{

struct NodeRow
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    std::array<float, 3> at{};
    std::array<std::uint32_t, 2> mounts{}; // of the Horde, of the Alliance

    static constexpr auto table()
    {
        return describe("dbc_taxi_nodes", column<&NodeRow::map>("ContinentID"), column<&NodeRow::at>("Pos"), column<&NodeRow::mounts>("MountCreatureID"));
    }
};

struct PathRow
{
    std::uint32_t id = 0;
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    std::uint32_t price = 0;

    static constexpr auto table()
    {
        return describe("dbc_taxi_path", column<&PathRow::from>("FromTaxiNode"), column<&PathRow::to>("ToTaxiNode"), column<&PathRow::price>("Cost"));
    }
};

// By these four creatures the clients know the masters of a side, and by no other.
constexpr std::array<std::uint32_t, 2> of_horde{2224, 3574};    // a wind rider, a bat
constexpr std::array<std::uint32_t, 2> of_alliance{541, 3837}; // a gryphon, a hippogryph

bool carries(FlightNode const& node, std::array<std::uint32_t, 2> const& any) noexcept
{
    return std::ranges::contains(any, node.horde_mount) || std::ranges::contains(any, node.alliance_mount);
}

// The lines of a text of ours: a set of versions, two numbers and then `numbers`, that f keeps: whether it takes them.
template <class Map, class ReadRest>
cm::expected<std::array<Map, link::expansion_count>, std::string> read_lines(std::string_view text, std::string_view expected, ReadRest const& read_rest)
{
    std::array<Map, link::expansion_count> out;
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string versions;
        if (!(words >> versions))
            continue;
        std::uint32_t key = 0;
        typename Map::mapped_type one;
        std::string rest;
        words >> key;
        bool const good = read_rest(words, one);
        auto const of_versions = text::set_of(versions, true);
        if (!words || (words >> rest) || !of_versions || key == 0 || !good)
            return cm::unexpected(std::format("line {}: expected \"{}\"", number, expected));
        for (std::size_t version = 0; version < out.size(); ++version)
            if ((*of_versions >> version & 1U) != 0 && !out.at(version).emplace(key, one).second)
                return cm::unexpected(std::format("line {}: {} is there already", number, key));
    }
    return out;
}

} // namespace

cm::expected<std::array<FlightJunctions, link::expansion_count>, std::string> read_flight_junctions(std::string_view text)
{
    constexpr std::uint32_t most = 1000;
    return read_lines<FlightJunctions>(text, "game path from_start from_end", [](std::istream& words, FlightJunction& one) {
        words >> one.from_start >> one.from_end;
        return one.from_start <= most && one.from_end <= most;
    });
}

cm::expected<std::array<FlightMounts, link::expansion_count>, std::string> read_flight_mounts(std::string_view text)
{
    constexpr double fastest = 50;
    return read_lines<FlightMounts>(text, "game creature display speed", [](std::istream& words, FlightMount& one) {
        words >> one.display >> one.speed;
        return one.display != 0 && one.speed >= 0 && one.speed <= fastest;
    });
}

Flights::Flights(std::vector<FlightNode> nodes, std::vector<FlightPath> paths)
{
    for (auto& node : nodes)
        m_nodes.insert_or_assign(node.id, node);
    for (auto& path : paths)
    {
        path.yards = 0;
        for (std::size_t i = 1; i < path.points.size(); ++i)
            if (path.points[i].map == path.points[i - 1].map)
                path.yards += movement::distance(path.points[i - 1].at, path.points[i].at);
        auto const id = path.id;
        m_paths.insert_or_assign(id, std::move(path));
    }
    for (auto const& [id, path] : m_paths)
        m_between.try_emplace({path.from, path.to}, id); // the first of its table
}

cm::expected<Flights, std::string> Flights::read(ClientData& client)
{
    auto const nodes = client.read<NodeRow>();
    if (!nodes)
        return cm::unexpected(nodes.error());
    auto const paths = client.read<PathRow>();
    if (!paths)
        return cm::unexpected(paths.error());
    auto const points = read_path_nodes(client);
    if (!points)
        return cm::unexpected(points.error());
    std::vector<FlightNode> all_nodes;
    for (auto const& row : nodes->rows())
        all_nodes.push_back({.id = row.id, .map = row.map, .at = {row.at[0], row.at[1], row.at[2]}, .horde_mount = row.mounts[0], .alliance_mount = row.mounts[1]});
    std::vector<FlightPath> all_paths;
    for (auto const& row : paths->rows())
    {
        auto& path = all_paths.emplace_back();
        path.id = row.id;
        path.from = row.from;
        path.to = row.to;
        path.price = row.price;
        for (auto const& point : std::ranges::equal_range(*points, row.id, {}, &PathNode::path))
            path.points.push_back({.map = point.map, .at = {point.at[0], point.at[1], point.at[2]}});
    }
    return Flights{std::move(all_nodes), std::move(all_paths)};
}

FlightNode const* Flights::node(std::uint32_t id) const
{
    auto const at = m_nodes.find(id);
    return at == m_nodes.end() ? nullptr : &at->second;
}

FlightPath const* Flights::path(std::uint32_t from, std::uint32_t to) const
{
    auto const at = m_between.find({from, to});
    return at == m_between.end() ? nullptr : path(at->second);
}

FlightPath const* Flights::path(std::uint32_t id) const
{
    auto const at = m_paths.find(id);
    return at == m_paths.end() ? nullptr : &at->second;
}

bool Flights::serves(FlightNode const& node, link::Faction side) noexcept
{
    if (!node.has_master())
        return false;
    bool const horde = side == link::Faction::horde;
    return !carries(node, horde ? of_alliance : of_horde) || carries(node, horde ? of_horde : of_alliance);
}

std::uint32_t Flights::mount(FlightNode const& node, link::Faction side) noexcept
{
    auto const own = side == link::Faction::horde ? node.horde_mount : node.alliance_mount;
    return own != 0 ? own : side == link::Faction::horde ? node.alliance_mount : node.horde_mount;
}

FlightNode const* Flights::nearest(std::uint32_t map, movement::Point const& at, link::Faction side, double within) const
{
    FlightNode const* best = nullptr;
    for (auto const& [id, node] : m_nodes)
    {
        if (node.map != map || !serves(node, side))
            continue;
        if (auto const away = movement::distance(node.at, at); away <= within)
        {
            within = away;
            best = &node;
        }
    }
    return best;
}

std::vector<std::uint32_t> Flights::route(std::uint32_t from, std::uint32_t to, link::Faction side, std::function<bool(std::uint32_t)> const& allowed) const
{
    auto const open = [&](std::uint32_t id) {
        auto const* const one = node(id);
        return one != nullptr && serves(*one, side) && allowed(id);
    };
    if (from == to || node(from) == nullptr || !open(to))
        return {};
    if (path(from, to) != nullptr)
        return {from, to};
    struct Reached
    {
        double yards = 0;
        std::uint32_t by = 0;
    };
    std::map<std::uint32_t, Reached> reached{{from, {}}};
    std::set<std::pair<double, std::uint32_t>> next{{0, from}}; // the nearest first
    while (!next.empty())
    {
        auto const [yards, here] = *next.begin();
        next.erase(next.begin());
        if (here == to)
            break;
        for (auto at = m_between.lower_bound({here, 0}); at != m_between.end() && at->first.first == here; ++at)
        {
            auto const there = at->first.second;
            auto const& way = m_paths.at(at->second);
            if (way.points.empty() || !open(there))
                continue;
            auto const total = yards + way.yards;
            auto const [known, added] = reached.try_emplace(there, Reached{total, here});
            if (!added)
            {
                if (total >= known->second.yards)
                    continue;
                next.erase({known->second.yards, there});
                known->second = {total, here};
            }
            next.emplace(total, there);
        }
    }
    if (!reached.contains(to))
        return {};
    std::vector<std::uint32_t> out{to};
    while (out.back() != from)
        out.push_back(reached.at(out.back()).by);
    std::ranges::reverse(out);
    return out;
}

FlightJunction Flights::usual_junction(FlightPath const& path) const
{
    constexpr double near = 20;
    // Of these points, how many before the first one that is far from the node; one at least.
    auto const left_out = [&](auto const& points, FlightNode const* of) {
        std::uint32_t count = 0;
        if (of != nullptr)
            for (auto const& point : points)
            {
                if (movement::distance(point.at, of->at) > near)
                    return std::max(count, 1U);
                ++count;
            }
        return 1U;
    };
    return {.from_start = left_out(path.points, node(path.from)), .from_end = left_out(path.points | std::views::reverse, node(path.to))};
}

std::optional<FlightCourse> Flights::course(std::span<std::uint32_t const> nodes, FlightJunctions const& junctions) const
{
    if (nodes.size() < 2)
        return std::nullopt;
    FlightCourse out;
    for (std::size_t i = 0; i + 1 < nodes.size(); ++i)
    {
        auto const* const way = path(nodes[i], nodes[i + 1]);
        if (way == nullptr || way->points.empty())
            return std::nullopt;
        auto const known = junctions.find(way->id);
        auto cut = known != junctions.end() ? known->second : usual_junction(*way);
        if (i == 0)
            cut.from_start = 0;
        if (i + 2 == nodes.size())
            cut.from_end = 0;
        if (std::size_t{cut.from_start} + cut.from_end >= way->points.size()) // one is left at least
        {
            cut.from_start = std::min<std::uint32_t>(cut.from_start, static_cast<std::uint32_t>(way->points.size() - 1));
            cut.from_end = 0;
        }
        bool first = true;
        for (auto const& point : std::span{way->points}.subspan(cut.from_start, way->points.size() - cut.from_start - cut.from_end))
        {
            if (out.legs.empty() || out.legs.back().map != point.map)
                out.legs.push_back({.map = point.map, .points = {}});
            if (std::exchange(first, false))
                out.stages.push_back({.path = way->id, .to = way->to, .price = way->price, .leg = out.legs.size() - 1, .point = out.legs.back().points.size()});
            out.legs.back().points.push_back(point.at);
        }
    }
    return out;
}

std::uint32_t flight_price(std::uint32_t price, float discount) noexcept
{
    float const kept = 1.0F - std::clamp(discount, 0.0F, 1.0F);
    float const paid = static_cast<float>(price) * kept;
    return static_cast<std::uint32_t>(std::llrint(paid)); // at the half, to the even one
}

} // namespace cm::gamedata
