// SPDX-License-Identifier: MIT
#include "map/world/Flights.h"

#include "game/movement/Curve.h"
#include "gamedata/Flights.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Controls.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Duels.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Items.h"
#include "map/world/Logout.h"
#include "map/world/Moves.h"
#include "map/world/Retention.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Spells.h"
#include "map/world/Subjects.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using client::TaxiReply;
using gamedata::FlightCourse;
using movement::Point;

namespace
{

constexpr std::uint32_t in_flight = 0x00100000 | 0x00000004; // UNIT_FIELD_FLAGS: on a taxi, and led by the server

struct Leg // the curve it is on
{
    movement::Curve curve;
    client::UnitMove move;
    float facing = 0;                 // as it left
    std::vector<std::uint32_t> times; // when it passes each of its points, in ms
    Clock::time_point since;
};

struct Flight
{
    std::vector<std::uint32_t> nodes;
    std::int16_t first_step = 0; // of the first of these nodes, when there were others before them
    FlightCourse course;
    std::size_t stage = 0; // the last that began
    std::size_t leg = 0;
    std::uint32_t display = 0; // of what carries it
    double speed = 0;
    std::optional<Leg> on{};   // nothing: its client is not there yet
    bool crossing = false;     // it is this flight that sends it to another map
};

struct Stranded // it flew when it left the world, and nobody knows the way any more
{
    Destination to;
};

Point point(Place const& place) noexcept
{
    return {.x = place.x, .y = place.y, .z = place.z};
}

float turned(float angle) noexcept // as a client says its own
{
    return angle < 0 ? angle + (2 * std::numbers::pi_v<float>) : angle;
}

Place toward(Point const& at, Point const& next) noexcept
{
    return {.x = at.x, .y = at.y, .z = at.z, .orientation = turned(std::atan2(next.y - at.y, next.x - at.x))};
}

rules::Game const& game_of(MapCopy const& m)
{
    return m.shared().own ? *m.shared().own : rules::original_game(m.shared().version);
}

gamedata::Flights const& flights_of(MapCopy const& m)
{
    return m.shared().tables->flights(m.shared().version);
}

std::uint32_t passed_ms(MapCopy const& m, Leg const& leg)
{
    return static_cast<std::uint32_t>(std::max<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(m.now() - leg.since).count(), 0));
}

void show(MapCopy& m, entt::entity who, bool flies, std::uint32_t display)
{
    auto const flags = m.get(who, Field::UNIT_FIELD_FLAGS);
    m.set(who, Field::UNIT_FIELD_FLAGS, flies ? flags | in_flight : flags & ~in_flight, m.by(who));
    m.set(who, Field::UNIT_FIELD_MOUNTDISPLAYID, display, m.by(who));
}

void lead(MapCopy& m, entt::entity who, bool by_its_client)
{
    m.send(who, Opcode::SMSG_CLIENT_CONTROL_UPDATE, client::write_client_control(m.ref(who).guid, by_its_client));
}

// What carries who leaves from there: what it looks like, how fast it goes.
gamedata::FlightMount mount_from(MapCopy const& m, entt::entity who, std::uint32_t node)
{
    gamedata::FlightMount out;
    auto const& mounts = game_of(m).mounts;
    if (auto const* const from = flights_of(m).node(node))
        if (auto const at = mounts.find(gamedata::Flights::mount(*from, m.registry().get<Player>(who).side)); at != mounts.end())
            out = at->second;
    if (out.speed <= 0)
        out.speed = m.shared().game.of(rules::Rule::flight_speed);
    return out;
}

void pay(MapCopy& m, entt::entity who, std::uint32_t price)
{
    auto const has = m.registry().get<Character>(who).progress.money;
    if (auto const paid = std::min<std::int64_t>(gamedata::flight_price(price, 0), has); paid > 0)
        (void)settle(m, who, {.losses = {}, .gains = {}, .money = -paid});
}

// From where it is, by all the points of this map. `asked`: by a client, whose map of the taxis closes.
void fly_the_leg(MapCopy& m, entt::entity who, Flight& its, bool asked)
{
    auto const here = m.place(who);
    auto const& points = its.course.legs.at(its.leg).points;
    Leg leg{.curve = movement::Curve::flown(point(here), here.orientation, points), .move = {}, .facing = here.orientation,
        .times = movement::passing_times(point(here), points, its.speed), .since = m.now()};
    leg.move.from = point(here);
    leg.move.points = points;
    leg.move.ms = std::max(leg.times.back(), 1U);
    leg.move.flying = true;
    let_go(m, who); // what is held of its own movements goes before
    carry(m, who, here);
    lead(m, who, false);
    lead(m, who, false);
    if (asked)
        m.send(who, Opcode::SMSG_ACTIVATETAXIREPLY, client::write_taxi_reply(TaxiReply::leaves));
    leg.move.id = order_way(m, who, leg.move);
    leg.move.guid = m.ref(who).guid;
    its.on = std::move(leg);
}

// It leads itself again, where it is.
void come_off(MapCopy& m, entt::entity who)
{
    m.registry().remove<Flight>(who);
    lead(m, who, true);
    order_way(m, who, {.from = point(m.place(who)), .points = {}, .ms = 0, .turned = {}});
    show(m, who, false, 0);
}

void put_at(MapCopy& m, entt::entity who, std::uint32_t node)
{
    if (auto const* const to = flights_of(m).node(node))
        send_to(m, who, {.map = to->map, .place = {to->at.x, to->at.y, to->at.z, m.place(who).orientation}});
}

void cross(MapCopy& m, entt::entity who, Flight& its)
{
    auto const& next = its.course.legs.at(++its.leg);
    auto const place = next.points.size() > 1 ? toward(next.points[0], next.points[1]) : Place{next.points[0].x, next.points[0].y, next.points[0].z, m.place(who).orientation};
    its.on.reset();
    its.crossing = true;
    if (send_to(m, who, {.map = next.map, .place = place}) != Sent::yes)
        come_off(m, who);
}

// Where it is by now, and the paths that began.
void bring(MapCopy& m, entt::entity who, Flight& its)
{
    auto const passed = passed_ms(m, *its.on);
    auto const at = its.on->curve.at(passed, its.on->move.ms);
    carry(m, who, {.x = at.at.x, .y = at.at.y, .z = at.at.z, .orientation = turned(at.facing)});
    auto const& stages = its.course.stages;
    while (its.stage + 1 < stages.size() && stages[its.stage + 1].leg == its.leg && its.on->times.at(stages[its.stage + 1].point) <= passed)
        pay(m, who, stages[++its.stage].price);
}

void fly_on(MapCopy& m)
{
    std::vector<entt::entity> all;
    for (auto const who : m.registry().view<Flight>())
        all.push_back(who);
    for (auto const who : all)
    {
        auto& its = m.registry().get<Flight>(who);
        if (!its.on)
            continue;
        bring(m, who, its);
        if (passed_ms(m, *its.on) < its.on->move.ms)
            continue;
        if (its.leg + 1 < its.course.legs.size())
        {
            cross(m, who, its);
            continue;
        }
        auto const to = its.nodes.back();
        come_off(m, who);
        put_at(m, who, to);
        refresh_drive(m, who);
    }
}

bool allowed_form(std::uint8_t form) noexcept
{
    constexpr std::array on_a_mount{0, 0x11, 0x12, 0x13, 0x1C, 0x1E}; // the stances of a warrior, the shadow, the stealth
    return std::ranges::contains(on_a_mount, int{form});
}

// Those that a mount ends.
void lose_what_a_mount_ends(MapCopy& m, entt::entity who)
{
    constexpr std::uint32_t mounting = 0x00020000; // Spell::aura_interrupt_flags
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = spell_of(m, aura.spell); aura.origin == Aura::Origin::cast && spell != nullptr && (spell->aura_interrupt_flags & mounting) != 0)
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

std::uint64_t price_of(FlightCourse const& course) noexcept
{
    std::uint64_t out = 0;
    for (auto const& stage : course.stages)
        out += gamedata::flight_price(stage.price, 0);
    return out;
}

// --- When it comes back ---

Destination home_of(Character const& who)
{
    auto const& sheet = *who.rows.character_sheet;
    auto const& last = who.place;
    if (!sheet.home_map_id)
        return {.map = static_cast<std::uint32_t>(last.map_id), .place = {static_cast<float>(last.pos_x), static_cast<float>(last.pos_y), static_cast<float>(last.pos_z), 0}};
    return {.map = static_cast<std::uint32_t>(*sheet.home_map_id),
        .place = {static_cast<float>(sheet.home_x.value_or(0)), static_cast<float>(sheet.home_y.value_or(0)), static_cast<float>(sheet.home_z.value_or(0)), 0}};
}

// The path it was on, from where it was, to its end.
std::optional<Flight> what_is_left(MapCopy const& m, entt::entity who, std::uint32_t from, std::uint32_t to, std::int16_t step)
{
    auto const& flights = flights_of(m);
    auto const* const path = flights.path(from, to);
    auto const& junctions = game_of(m).junctions;
    Flight out{.nodes = {from, to}, .first_step = step, .course = {}};
    auto course = flights.course(out.nodes, junctions);
    if (path == nullptr || !course || flights.node(to) == nullptr)
        return std::nullopt;
    std::size_t before = 0; // points of the path on the maps before this one
    auto& legs = course->legs;
    while (out.leg < legs.size() && legs[out.leg].map != m.key().map)
        before += legs[out.leg++].points.size();
    if (out.leg == legs.size())
        return std::nullopt;
    // It came from another path: it never went by the first points of this one.
    auto const known = junctions.find(path->id);
    auto const cut = step == 0 ? std::size_t{0} : (known != junctions.end() ? known->second : flights.usual_junction(*path)).from_start;
    auto& points = legs[out.leg].points;
    auto const next = next_point(point(m.place(who)), points, cut > before ? cut - before : 0);
    points.erase(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(next));
    out.course = std::move(*course);
    auto const mount = mount_from(m, who, from);
    out.display = mount.display;
    out.speed = mount.speed;
    return out;
}

void enter(MapCopy& m, entt::entity who)
{
    auto const& character = m.registry().get<Character>(who);
    auto path = character.rows.character_taxi_path;
    if (path.size() < 2)
        return;
    std::ranges::sort(path, {}, &link::msg::gen::CharacterTaxiPathRow::step);
    auto const from = static_cast<std::uint32_t>(path[0].node_id);
    auto const to = static_cast<std::uint32_t>(path[1].node_id);
    if (auto left = what_is_left(m, who, from, to, path[0].step))
    {
        show(m, who, true, left->display);
        m.registry().emplace<Flight>(who, std::move(*left));
        return;
    }
    // It must not fall from there.
    m.shared().log.warning("character {} left the world on a flight from the node {} to {}, that the client's data do not have: it is brought {}", m.ref(who).guid, from, to,
        flights_of(m).node(to) != nullptr ? "there" : "home");
    auto const* const node = flights_of(m).node(to);
    m.registry().emplace<Stranded>(who, Stranded{node != nullptr ? Destination{.map = node->map, .place = {node->at.x, node->at.y, node->at.z, 0}} : home_of(character)});
}

// Its client has its player: from its login, or from the map it flew from.
void arrive(MapCopy& m, entt::entity who)
{
    if (auto const* const stranded = m.registry().try_get<Stranded>(who))
    {
        auto const to = stranded->to;
        m.registry().remove<Stranded>(who);
        send_to(m, who, to);
        return;
    }
    auto* const its = m.registry().try_get<Flight>(who);
    if (its == nullptr)
        return;
    its->crossing = false;
    if (is_held(m, who) || life_of(m, who) != Life::alive)
        land_at_the_next_node(m, who);
    else
        fly_the_leg(m, who, *its, false);
}

// Its place is where it is in the air (Moves.cpp); but where its way is not kept, there where it would land first: else it would fall.
void save(MapCopy const& m, entt::entity who, Character& rows)
{
    auto& path = rows.rows.character_taxi_path;
    auto const* const its = m.registry().try_get<Flight>(who);
    if (!m.shared().rules.flights_kept)
    {
        path.clear();
        if (auto const* const next = its == nullptr ? nullptr : flights_of(m).node(its->nodes.at(its->stage + 1)))
        {
            rows.place.map_id = static_cast<std::int32_t>(next->map);
            rows.place.pos_x = next->at.x;
            rows.place.pos_y = next->at.y;
            rows.place.pos_z = next->at.z;
        }
        return;
    }
    if (its == nullptr)
    {
        if (!m.registry().all_of<Stranded>(who))
            path.clear();
        return;
    }
    path.clear();
    for (auto i = its->stage; i < its->nodes.size(); ++i)
        path.push_back({.step = static_cast<std::int16_t>(its->first_step + static_cast<std::int16_t>(i)), .node_id = static_cast<std::int32_t>(its->nodes[i])});
}

} // namespace

std::size_t next_point(Point const& at, std::span<Point const> points, std::size_t first)
{
    if (points.empty())
        return 0;
    auto const last = points.size() - 1;
    auto out = std::min(first + 1, last);
    double nearest = std::numeric_limits<double>::max();
    for (auto i = std::min(first, last); i < last; ++i)
    {
        auto const& a = points[i];
        auto const& b = points[i + 1];
        double const x = double{b.x} - a.x;
        double const y = double{b.y} - a.y;
        double const z = double{b.z} - a.z;
        double const square = (x * x) + (y * y) + (z * z);
        double const along = ((double{at.x} - a.x) * x) + ((double{at.y} - a.y) * y) + ((double{at.z} - a.z) * z);
        double const share = square <= 0 ? 1.0 : std::clamp(along / square, 0.0, 1.0);
        Point const there{static_cast<float>(a.x + (share * x)), static_cast<float>(a.y + (share * y)), static_cast<float>(a.z + (share * z))};
        if (auto const away = movement::distance(at, there); away < nearest)
        {
            nearest = away;
            out = i + 1;
        }
    }
    return out;
}

TaxiReply flight_refusal(MapCopy const& m, entt::entity who, FlightRequest const& request)
{
    using gamedata::Places;
    auto const& r = m.registry();
    if (is_leaving(m, who) || in_combat(m, who) || is_in_a_duel(m, who) || is_flying(m, who) || is_driven(m, who) || is_held(m, who) || life_of(m, who) != Life::alive)
        return TaxiReply::busy;
    if (m.get(who, Field::UNIT_FIELD_MOUNTDISPLAYID) != 0)
        return TaxiReply::mounted;
    if (!allowed_form(r.get<Auras>(who).form))
        return TaxiReply::shapeshifted;
    if (is_casting(m, who))
        return TaxiReply::busy;
    auto const& nodes = request.nodes;
    auto const& character = r.get<Character>(who);
    if (request.visited && std::ranges::any_of(nodes, [&](std::uint32_t node) {
            return std::ranges::none_of(character.rows.character_taxi_node, [&](auto const& row) { return static_cast<std::uint32_t>(row.node_id) == node; });
        }))
        return TaxiReply::not_visited;
    if (nodes.size() == 2 && nodes[0] == nodes[1])
        return TaxiReply::same_node;
    auto const course = flights_of(m).course(nodes, game_of(m).junctions);
    auto const& places = m.shared().tables->places(m.shared().version);
    if (!course || flights_of(m).node(nodes.back()) == nullptr || course->legs.front().map != m.key().map ||
        std::ranges::any_of(course->legs, [&](auto const& leg) { return places.map(leg.map).kind != Places::Kind::world; }))
        return TaxiReply::no_path;
    if (price_of(*course) > static_cast<std::uint64_t>(std::max<std::int64_t>(character.progress.money, 0)))
        return TaxiReply::not_enough_money;
    return TaxiReply::leaves;
}

TaxiReply take_off(MapCopy& m, entt::entity who, FlightRequest const& request)
{
    auto const why = flight_refusal(m, who, request);
    // In the order of the official answers: the money comes after the distance.
    if (why == TaxiReply::leaves || why == TaxiReply::not_enough_money)
        if (auto const* const from = flights_of(m).node(request.nodes.front());
            from == nullptr || from->map != m.key().map || movement::distance(from->at, point(m.place(who))) > by_a_master)
            return TaxiReply::too_far;
    if (why != TaxiReply::leaves)
        return why;
    lose_what_a_mount_ends(m, who);
    auto const mount = mount_from(m, who, request.nodes.front());
    auto& its = m.registry().emplace<Flight>(who, Flight{.nodes = {request.nodes.begin(), request.nodes.end()}, .course = *flights_of(m).course(request.nodes, game_of(m).junctions),
        .display = mount.display, .speed = mount.speed});
    stand(m, who, 0);
    m.set(who, Field::UNIT_NPC_EMOTESTATE, 0, m.by(who));
    fly_the_leg(m, who, its, true);
    show(m, who, true, mount.display);
    pay(m, who, its.course.stages.front().price);
    return TaxiReply::leaves;
}

bool is_flying(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Flight>(who);
}

void break_off_flight(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Flight>(who);
    if (its == nullptr || its->crossing)
        return;
    if (its->on)
        bring(m, who, *its);
    come_off(m, who);
}

bool land_at_the_next_node(MapCopy& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Flight>(who);
    if (its == nullptr || its->crossing)
        return false;
    auto const to = its->nodes.at(its->stage + 1);
    break_off_flight(m, who);
    put_at(m, who, to);
    return true;
}

std::optional<client::UnitPath> flight_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Flight>(who);
    if (its == nullptr || !its->on)
        return std::nullopt;
    return client::under_way(its->on->move, its->on->facing, std::min(passed_ms(m, *its->on), its->on->move.ms));
}

std::optional<FlightFacts> flight_facts(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Flight>(who);
    if (its == nullptr)
        return std::nullopt;
    return FlightFacts{.price = static_cast<std::uint32_t>(price_of(its->course)), .ms = its->on ? its->on->move.ms : 0, .paths = its->course.stages.size()};
}

void flights(Subjects& to)
{
    to.enters(&enter);
    to.arrived(&arrive);
    to.carries<Flight>();
    to.step(Step::act, &fly_on);
    to.saves(&save);
}

} // namespace cm::map::world
