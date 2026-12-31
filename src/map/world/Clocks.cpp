// SPDX-License-Identifier: MIT
#include "map/world/Clocks.h"

#include "game/client/packets/WorldInfo.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <map>

namespace cm::map::world
{

using client::Opcode;
using namespace std::chrono_literals;

namespace
{

constexpr std::size_t samples_kept = 6;
constexpr std::size_t questions_kept = 8;

struct ClockSync
{
    struct Sample
    {
        std::uint32_t round_trip = 0;
        std::uint32_t delta = 0;
    };
    std::uint32_t counter = 0;
    std::map<std::uint32_t, std::uint32_t> asked; // by counter, our time then
    std::vector<Sample> samples;                  // the last ones
};

struct RoundTrip // the shortest, whatever its map
{
    std::uint32_t ms = 0;
};

void ask(MapCopy& m, entt::entity who)
{
    auto& sync = m.registry().get<ClockSync>(who);
    m.later(m.now() + (sync.counter == 0 ? 5s : 10s), who, [](MapCopy& map, entt::entity whose, Deadline const&) { ask(map, whose); });
    if (sync.asked.size() >= questions_kept)
        sync.asked.erase(sync.asked.begin());
    sync.asked[sync.counter] = m.now_ms();
    m.send(who, Opcode::SMSG_TIME_SYNC_REQ, client::write_time_sync_request(sync.counter++));
}

void on_answer(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const answer = client::read_time_sync_response(packet.body);
    if (!answer)
        return;
    auto& sync = m.registry().get<ClockSync>(who);
    auto const asked = sync.asked.find(answer->counter);
    if (asked == sync.asked.end())
        return;
    auto const round_trip = m.now_ms() - asked->second;
    sync.samples.push_back({.round_trip = round_trip, .delta = asked->second + (round_trip / 2) - answer->client_ms});
    if (sync.samples.size() > samples_kept)
        sync.samples.erase(sync.samples.begin());
    sync.asked.erase(asked);
    auto& way = m.registry().get_or_emplace<RoundTrip>(who, RoundTrip{.ms = round_trip});
    way.ms = std::min(way.ms, round_trip);
}

} // namespace

std::optional<std::uint32_t> measured_delta(MapCopy const& m, entt::entity who)
{
    auto const& samples = m.registry().get<ClockSync>(who).samples;
    auto const best = std::ranges::min_element(samples, {}, &ClockSync::Sample::round_trip);
    return best == samples.end() ? std::nullopt : std::optional{best->delta};
}

std::uint32_t one_way_ms(MapCopy const& m, entt::entity who)
{
    constexpr std::uint32_t most = 1000;
    auto const* const way = m.registry().try_get<RoundTrip>(who);
    return way == nullptr ? 0 : std::min(way->ms / 2, most);
}

void clocks(Subjects& to)
{
    to.carries<RoundTrip>();
    to.packet(Opcode::CMSG_TIME_SYNC_RESP, &on_answer);
    to.lands([](MapCopy& m, entt::entity who) { m.registry().emplace<ClockSync>(who); });
    if (client::present(Opcode::SMSG_TIME_SYNC_REQ))
        to.arrived(&ask);
}

} // namespace cm::map::world
