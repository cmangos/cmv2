// SPDX-License-Identifier: MIT
#include "map/world/Drives.h"

#include "game/client/packets/Paths.h"
#include "game/client/packets/Speeds.h"
#include "map/world/Aboard.h"
#include "map/world/Controls.h"
#include "map/world/Death.h"
#include "map/world/Effects.h"
#include "map/world/Moves.h"
#include "map/world/Retention.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Speeds.h"
#include "map/world/Subjects.h"
#include "map/world/Swings.h"
#include "map/world/Target.h"
#include "map/world/Transports.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using client::PathPoint;
using namespace std::chrono_literals;

namespace
{

constexpr float worth_it = 1;      // no shorter way
constexpr auto looks_again = 500ms; // when it could go nowhere
constexpr int tries = 8;

struct Way
{
    std::vector<PathPoint> points; // the first is where it left
    float length = 0;
    Clock::time_point since;
    Clock::duration lasts{};
};

struct Driven
{
    Drive how = Drive::none;
    std::uint64_t from = 0;
    std::uint64_t target = 0; // before
    Place start;              // where its aura found it
    Place at;                 // where it was put last
    std::optional<Way> way;
    Clock::time_point next{};
    bool left = false; // it made its first way
};

struct Ways // of the map
{
    std::uint32_t last = 0;
    bool said = false; // that there is no terrain
};

PathPoint point(Place const& place)
{
    return {.x = place.x, .y = place.y, .z = place.z};
}

float between(PathPoint const& a, PathPoint const& b)
{
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

// Where it is on its way after so long, looking ahead; and what is left of the way from there.
struct Along
{
    Place place;
    std::vector<PathPoint> left;
};
Along along(Way const& way, Clock::time_point now)
{
    auto const part = way.lasts <= 0s ? 1.0F : std::clamp(std::chrono::duration<float>(now - way.since) / std::chrono::duration<float>(way.lasts), 0.0F, 1.0F);
    auto to_go = part * way.length;
    std::size_t i = 1;
    for (; i + 1 < way.points.size(); ++i)
    {
        auto const step = between(way.points.at(i - 1), way.points.at(i));
        if (to_go < step)
            break;
        to_go -= step;
    }
    auto const& a = way.points.at(i - 1);
    auto const& b = way.points.at(i);
    auto const step = between(a, b);
    auto const share = step <= 0 ? 1.0F : std::min(to_go / step, 1.0F);
    auto look = std::atan2(b.y - a.y, b.x - a.x);
    if (look < 0)
        look += 2 * std::numbers::pi_v<float>; // as a client says its own
    Along out{.place = {std::lerp(a.x, b.x, share), std::lerp(a.y, b.y, share), std::lerp(a.z, b.z, share), look}, .left = {}};
    out.left.assign(way.points.begin() + static_cast<std::ptrdiff_t>(i), way.points.end());
    return out;
}

// On the ground, straight ahead, as far as one may walk.
std::vector<PathPoint> walk(MapCopy const& m, Place const& from, float angle, float length)
{
    constexpr float stride = 1;
    constexpr float steepest = 1.19F; // 50 degrees: the clients climb no more
    constexpr float head = 1.8F;      // the floor is looked for from there
    constexpr float knee = 1;         // what is lower is stepped over
    constexpr float swims = 1.3F;
    constexpr int keeps = 4; // a point out of so many strides
    std::vector<PathPoint> out{point(from)};
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    if (terrain == nullptr)
        return out;
    auto const map = m.key().map;
    auto const floor_at = [&](float x, float y, float z) -> std::optional<float> {
        auto const at = terrain->at(map, x, y, z + head);
        if (at.ground != terrain::Ground::known || (at.water && at.water->level - at.height > swims))
            return std::nullopt;
        return at.height;
    };
    auto const first = floor_at(from.x, from.y, from.z);
    if (!first)
        return out;
    PathPoint here{.x = from.x, .y = from.y, .z = *first};
    auto const x = std::cos(angle);
    auto const y = std::sin(angle);
    int strides = 0;
    for (float done = 0; done < length;)
    {
        auto const step = std::min(stride, length - done);
        PathPoint next{.x = here.x + (x * step), .y = here.y + (y * step), .z = 0};
        auto const floor = floor_at(next.x, next.y, here.z);
        if (!floor || std::abs(*floor - here.z) > steepest * step)
            break;
        next.z = *floor;
        auto const eye = [&](PathPoint const& p) { return terrain::Vec{static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(p.z + knee)}; };
        // A stride farther too: it keeps off the walls.
        PathPoint const beyond{.x = next.x + (x * stride), .y = next.y + (y * stride), .z = next.z};
        if (!terrain->sees(map, eye(here), eye(next)) || !terrain->sees(map, eye(next), {static_cast<double>(beyond.x), static_cast<double>(beyond.y), static_cast<double>(beyond.z) + 1.8}))
            break;
        here = next;
        done += step;
        if (++strides % keeps == 0)
            out.push_back(here);
    }
    if (strides != 0 && !(out.back() == here))
        out.push_back(here);
    return out;
}

float length_of(std::vector<PathPoint> const& points)
{
    float out = 0;
    for (std::size_t i = 1; i < points.size(); ++i)
        out += between(points.at(i - 1), points.at(i));
    return out;
}

Ways& ways_of(MapCopy& m)
{
    return m.registry().ctx().emplace<Ways>();
}

void put_at(MapCopy& m, entt::entity who, Driven& its, Place const& place)
{
    carry(m, who, place);
    its.at = place;
}

// It is where its way brought it.
void end_the_way(MapCopy& m, entt::entity who, Driven& its)
{
    if (its.way)
        put_at(m, who, its, along(*its.way, m.now()).place);
    its.way.reset();
}

std::vector<PathPoint> some_way(MapCopy& m, entt::entity of, Driven const& its, Place const& here)
{
    constexpr auto turn = 2 * std::numbers::pi_v<float>;
    std::vector<PathPoint> best;
    if (is_aboard(m, of))
        return best; // our terrain does not have the ships
    float longest = worth_it;
    auto const flees_least = yards_of(m, rules::Rule::combat_flee_least); // at a time
    auto const flees_most = yards_of(m, rules::Rule::combat_flee_most);
    auto const who = its.how == Drive::flees && !its.left ? m.find(its.from) : entt::null;
    for (int i = 0; i < tries; ++i)
    {
        float angle = roll(m) * turn;
        float length = std::lerp(flees_least, flees_most, roll(m));
        if (its.how == Drive::wanders)
        {
            auto const far = yards_of(m, rules::Rule::combat_wander_distance) * std::sqrt(roll(m));
            auto const x = its.start.x + (far * std::cos(angle)) - here.x;
            auto const y = its.start.y + (far * std::sin(angle)) - here.y;
            angle = std::atan2(y, x);
            length = std::hypot(x, y);
        }
        else if (who != entt::null)
        {
            auto const& there = m.place(who);
            // Away from it, a sixth of a turn more or less, and wider as nothing is found.
            if (there.x != here.x || there.y != here.y)
                angle = std::atan2(here.y - there.y, here.x - there.x) + ((angle / turn - 0.5F) * turn * static_cast<float>(i + 1) / 6);
        }
        auto way = walk(m, here, angle, length);
        auto const goes = length_of(way);
        if (goes >= longest)
        {
            longest = goes;
            best = std::move(way);
        }
        if (longest >= (its.how == Drive::wanders ? worth_it : flees_least / 2) && !best.empty())
            break;
    }
    return best;
}

void set_off(MapCopy& m, entt::entity who, Driven& its)
{
    auto const& here = m.place(who);
    auto points = some_way(m, who, its, here);
    its.next = m.now() + looks_again;
    if (points.empty())
        return;
    auto const speed = speeds_of(m, who).at(static_cast<std::size_t>(client::Pace::run));
    if (speed <= 0)
        return;
    auto const length = length_of(points);
    auto const ms = std::chrono::milliseconds{std::max(std::lround(length / speed * 1000), 1L)};
    its.left = true;
    its.way = Way{.points = std::move(points), .length = length, .since = m.now(), .lasts = ms};
    order_way(m, who, {.from = its.way->points.front(), .points = {its.way->points.begin() + 1, its.way->points.end()}, .ms = static_cast<std::uint32_t>(ms.count()), .turned = {}});
}

bool may_go(MapCopy const& m, entt::entity who)
{
    return !is_held(m, who) && !is_landing(m, who) && life_of(m, who) == Life::alive;
}

void go_on(MapCopy& m)
{
    std::vector<entt::entity> all;
    for (auto const who : m.registry().view<Driven>())
        all.push_back(who);
    for (auto const who : all)
    {
        auto& its = m.registry().get<Driven>(who);
        if (auto const& here = m.place(who); here.x != its.at.x || here.y != its.at.y || here.z != its.at.z)
        {
            its.way.reset(); // sent elsewhere
            its.start = its.at = here;
        }
        if (!may_go(m, who))
            continue;
        if (its.way)
        {
            put_at(m, who, its, along(*its.way, m.now()).place);
            if (m.now() < its.way->since + its.way->lasts)
                continue;
            its.way.reset();
            its.next = m.now();
        }
        if (its.next <= m.now())
            set_off(m, who, its);
    }
}

void begin(MapCopy& m, entt::entity who, Drive how, std::uint64_t from)
{
    auto const here = m.place(who);
    if (auto& of = ways_of(m); m.shared().tables->terrain(m.shared().version) == nullptr && !std::exchange(of.said, true))
        m.shared().log.info("without the terrain nobody flees nor wanders: who is afraid stays where it is, and may not do anything");
    let_go(m, who); // what is held of its own movements goes before
    m.send(who, Opcode::SMSG_CLIENT_CONTROL_UPDATE, client::write_client_control(m.ref(who).guid, false));
    auto& its = m.registry().emplace<Driven>(who, Driven{.how = how, .from = from, .target = target_of(m, who), .start = here, .at = here, .way = {}, .next = m.now()});
    put_at(m, who, its, here);
    if (may_go(m, who))
    {
        order_way(m, who, {.from = point(here), .points = {point(here)}, .ms = 0, .turned = here.orientation});
        set_off(m, who, its);
    }
    stop_attacking(m, who);
    m.set_guid(who, Field::UNIT_FIELD_TARGET, 0, m.by(who));
}

void end(MapCopy& m, entt::entity who)
{
    auto& its = m.registry().get<Driven>(who);
    end_the_way(m, who, its);
    auto const target = its.target;
    m.registry().remove<Driven>(who);
    order_way(m, who, {.from = point(m.place(who)), .points = {}, .ms = 0, .turned = {}});
    m.send(who, Opcode::SMSG_CLIENT_CONTROL_UPDATE, client::write_client_control(m.ref(who).guid, true));
    if (target_of(m, who) == 0 && m.find(target) != entt::null)
        m.set_guid(who, Field::UNIT_FIELD_TARGET, target, m.by(who));
}

// One that comes to see it on its way: it was told of it where it is now.
void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const* const its = m.registry().try_get<Driven>(what);
    if (its == nullptr || !its->way)
        return;
    auto const end = its->way->since + its->way->lasts;
    if (end <= m.now())
        return;
    auto rest = along(*its->way, m.now());
    auto const* const ways = m.registry().ctx().find<Ways>();
    m.send(viewer, Opcode::SMSG_MONSTER_MOVE,
        client::write_unit_move({.guid = m.ref(what).guid, .from = point(rest.place), .id = ways == nullptr ? 0 : ways->last, .points = std::move(rest.left),
            .ms = static_cast<std::uint32_t>(std::chrono::ceil<std::chrono::milliseconds>(end - m.now()).count()), .turned = {}}));
}

} // namespace

void drive(MapCopy& m, entt::entity who, Drive how, std::uint64_t from)
{
    auto* const its = m.registry().try_get<Driven>(who);
    if (its == nullptr)
    {
        if (how != Drive::none)
            begin(m, who, how, from);
        return;
    }
    if (how == Drive::none)
        return end(m, who);
    if (its->how == how)
        return;
    end_the_way(m, who, *its);
    its->how = how;
    its->from = from;
    its->left = false;
    its->start = m.place(who);
    its->next = m.now();
}

std::uint32_t order_way(MapCopy& m, entt::entity who, client::UnitMove move)
{
    move.guid = m.ref(who).guid;
    move.id = ++ways_of(m).last;
    if (auto const ship = ship_of(m, who); ship.guid != 0) // else its clients would take it off its ship
    {
        auto const& there = m.registry().get<Sailing>(ship.entity).place;
        auto const on = [&](PathPoint& one) { one = point(put_on(there, {.x = one.x, .y = one.y, .z = one.z})); };
        on(move.from);
        std::ranges::for_each(move.points, on);
        if (move.turned)
            move.turned = put_on(there, {.orientation = *move.turned}).orientation;
        move.transport = ship.guid;
    }
    m.send(watchers(m, who, true), opcode_of(move), client::write_unit_move(move));
    return move.id;
}

bool is_driven(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Driven>(who);
}

void stop_on_its_way(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Driven>(who);
    if (its == nullptr || !its->way)
        return;
    end_the_way(m, who, *its);
    its->next = m.now();
    order_way(m, who, {.from = point(m.place(who)), .points = {}, .ms = 0, .turned = {}});
}

void drives(Subjects& to)
{
    to.step(Step::act, &go_on);
    to.seen(&seen);
}

} // namespace cm::map::world
