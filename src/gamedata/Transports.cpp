// SPDX-License-Identifier: MIT
#include "gamedata/Transports.h"

#include "gamedata/PathNodes.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <array>
#include <tuple>

namespace cm::gamedata
{

namespace
{

struct AnimationRow
{
    std::uint32_t id = 0;
    std::uint32_t entry = 0;
    std::uint32_t time_ms = 0;
    std::array<float, 3> at{};

    static constexpr auto table()
    {
        return describe("dbc_transport_animation", column<&AnimationRow::entry>("TransportID"), column<&AnimationRow::time_ms>("TimeIndex"), column<&AnimationRow::at>("Pos"));
    }
};

constexpr std::uint32_t leaps = 1;
constexpr std::uint32_t stops = 2;
constexpr std::uint32_t longest_stop = 86'400; // in seconds

} // namespace

cm::expected<std::vector<PathNode>, std::string> read_path_nodes(ClientData& client)
{
    auto const rows = client.read<PathNode>();
    if (!rows)
        return cm::unexpected(rows.error());
    std::vector<PathNode> all{rows->rows().begin(), rows->rows().end()};
    std::ranges::stable_sort(all, {}, [](PathNode const& one) { return std::tuple{one.path, one.index}; });
    return all;
}

cm::expected<Transports, std::string> Transports::read(ClientData& client)
{
    auto const nodes = read_path_nodes(client);
    if (!nodes)
        return cm::unexpected(nodes.error());
    auto const steps = client.read<AnimationRow>();
    if (!steps)
        return cm::unexpected(steps.error());
    Transports out;
    for (auto const& node : *nodes)
        out.m_ships[node.path].push_back({.map = node.map, .at = {node.at[0], node.at[1], node.at[2]}, .leaps = (node.flags & leaps) != 0, .stops = (node.flags & stops) != 0,
            .wait_ms = std::min(node.seconds, longest_stop) * 1000});
    for (auto const& step : steps->rows())
        out.m_lifts[step.entry].push_back({.time_ms = step.time_ms, .offset = {step.at[0], step.at[1], step.at[2]}});
    return out;
}

cm::expected<std::array<ShipKinds, link::expansion_count>, std::string> read_ship_kinds(std::string_view text)
{
    constexpr std::uint32_t fastest = 100;
    return text::read_lines<ShipKinds>(text, "game ship path speed acceleration display rocks name", [](std::istream& words, ShipKind& one) {
        words >> one.path >> one.speed >> one.acceleration >> one.display >> one.rocks >> std::ws;
        std::getline(words, one.name);
        one.name.erase(one.name.find_last_not_of(" \t\r") + 1);
        return !one.name.empty() && one.path != 0 && one.speed > 0 && one.speed <= fastest && one.acceleration > 0 && one.acceleration <= fastest && one.display != 0;
    });
}

std::span<movement::ShipNode const> Transports::ship(std::uint32_t path) const
{
    auto const at = m_ships.find(path);
    return at == m_ships.end() ? std::span<movement::ShipNode const>{} : at->second;
}

std::span<movement::LiftStep const> Transports::lift(std::uint32_t entry) const
{
    auto const at = m_lifts.find(entry);
    return at == m_lifts.end() ? std::span<movement::LiftStep const>{} : at->second;
}

} // namespace cm::gamedata
