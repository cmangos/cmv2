// SPDX-License-Identifier: MIT
#include "map/world/Experience.h"

#include "game/client/packets/Vitals.h"
#include "gamedata/BaseStats.h"
#include "map/world/Chat.h"
#include "map/world/Death.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using rules::Rule;

namespace
{

constexpr double most_at_once = 1'000'000'000; // more than all the levels take: whatever the rates are, it can be counted

double rate_of(MapCopy const& m, Earned::By by)
{
    auto const& game = m.shared().game;
    auto const its = by == Earned::By::a_kill ? Rule::xp_rate_kill : by == Earned::By::a_quest ? Rule::xp_rate_quest : Rule::xp_rate_explore;
    return game.of(Rule::xp_rate) * game.of(its);
}

// .addxp 500 [kill, quest, explore]: as if it had earned it so, the rates of the server on it.
void add_experience(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const amount = words.number<std::uint32_t>();
    auto const kind = words.word();
    if (!amount || *amount == 0 || !words.rest().empty() || !(kind.empty() || kind == "kill" || kind == "quest" || kind == "explore"))
        return system_line(m, who, ".addxp a number [kill, quest, explore]");
    auto const by = kind == "quest" ? Earned::By::a_quest : kind == "explore" ? Earned::By::exploring : Earned::By::a_kill;
    auto const given = give_experience(m, who, {.amount = *amount, .by = by});
    system_line(m, who, given == 0 ? "No experience: one is dead, of the last level, or the rate of this server is 0." : std::format("{} of experience: {} x {}.", given, *amount, rate_of(m, by)));
}

} // namespace

std::uint32_t experience_due(MapCopy const& m, entt::entity who, Earned const& earned)
{
    if (m.shared().base_stats() == nullptr || level_of(m, who) >= gamedata::last_level(m.shared().version) || life_of(m, who) != Life::alive)
        return 0;
    return static_cast<std::uint32_t>(std::llround(std::min(earned.amount * rate_of(m, earned.by), most_at_once)));
}

std::uint32_t give_experience(MapCopy& m, entt::entity who, Earned const& earned)
{
    auto const given = experience_due(m, who, earned);
    if (given == 0)
        return 0;
    auto const* const base = m.shared().base_stats();
    auto const last = gamedata::last_level(m.shared().version);
    auto level = level_of(m, who);
    client::ExperienceGain told{.victim = earned.victim, .total = given, .by_a_kill = earned.by == Earned::By::a_kill, .without_rest = given, .group = earned.group};
    if (earned.by != Earned::By::exploring) // Exploration.cpp says it, or its client would write it twice
        m.send(who, Opcode::SMSG_LOG_XPGAIN, client::write_experience_gain(told));

    auto has = static_cast<std::uint64_t>(m.get(who, Field::PLAYER_XP)) + given;
    auto const before = level;
    for (auto takes = base->experience(level); level < last && takes != 0 && has >= takes; takes = base->experience(level))
    {
        has -= takes;
        ++level;
    }
    if (level == last)
        has = 0;
    if (level != before)
        set_level(m, who, level);
    m.registry().get<Character>(who).progress.xp = static_cast<std::int64_t>(has);
    m.set(who, Field::PLAYER_XP, static_cast<std::uint32_t>(has), m.by(who));
    return given;
}

void experience(Subjects& to)
{
    to.command({"addxp", &add_experience});
}

} // namespace cm::map::world
