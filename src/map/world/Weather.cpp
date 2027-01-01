// SPDX-License-Identifier: MIT
#include "map/world/Weather.h"

#include "map/world/Chat.h"
#include "map/world/Shared.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <random>
#include <string>
#include <string_view>

namespace cm::map::world
{

using client::Opcode;
using client::WeatherKind;
using rules::Rule;
using namespace std::chrono_literals;

namespace
{

constexpr std::array<std::uint32_t, 4> rain{2, 3, 4, 5};
constexpr std::array<std::uint32_t, 3> snow{6, 7, 8};
constexpr std::array<std::uint32_t, 3> sand{41, 42, 22};
constexpr std::array<std::uint32_t, 3> flakes{61, 83, 84};
constexpr std::array<std::uint32_t, 2> dust{85, 84};
constexpr std::array<std::uint32_t, 2> northrend{83, 97};

constexpr auto look_every = 1s;
constexpr auto at_once_for = 5s; // after it came: its client may say its zone a little later

struct Under // the sky, of a player on a map
{
    client::Weather told{}; // to its client
    Area at{};
    std::uint32_t said_zone = 0; // by its client; 0: not yet, on this map
    std::optional<Place> looked_from{};
    bool sent_elsewhere = false; // its client is not there yet
    Clock::time_point came{};
};

double roll(Weathers& weathers)
{
    if (!weathers.roll)
        weathers.roll = [engine = std::mt19937{std::random_device{}()}]() mutable { // NOLINT(bugprone-random-generator-seed)
            return static_cast<double>(engine()) / (static_cast<double>(std::mt19937::max()) + 1);
        };
    return weathers.roll();
}

rules::Climate const* climate_of(Shared const& shared, std::uint32_t area)
{
    if (!shared.own)
        return nullptr;
    auto const at = shared.own->climates.find(area);
    return at == shared.own->climates.end() ? nullptr : &at->second;
}

rules::Season season_now(Shared const& shared)
{
    return shared.weathers.season ? shared.weathers.season() : season_of(std::chrono::system_clock::now());
}

bool is_always_so(Shared const& shared, rules::Climate const& climate)
{
    return climate.chances.at(static_cast<std::size_t>(season_now(shared))) >= 100;
}

// How much of the time it is not fine, from 0 to 1.
double share_of(Shared const& shared, rules::Climate const& climate)
{
    if (is_always_so(shared, climate))
        return 1;
    return std::clamp(climate.chances.at(static_cast<std::size_t>(season_now(shared))) / 100 * shared.game.of(Rule::weather_rate), 0.0, 1.0);
}

// Up to now, for the time nobody looked too.
std::size_t degree_of(Shared& shared, std::uint32_t area, double share, std::size_t degrees)
{
    constexpr int soon = 200; // beyond so many changes, what it was says nothing of what it is
    auto& weathers = shared.weathers;
    auto const every = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>{shared.game.of(Rule::weather_interval)});
    auto const turns = turns_of(shared.game);
    auto const [at, is_new] = weathers.skies.try_emplace(area);
    auto& sky = at->second;
    if (is_new || shared.now - sky.since >= soon * every)
    {
        sky.degree = any_degree(share, degrees, roll(weathers), turns);
        sky.since = shared.now - std::chrono::duration_cast<Clock::duration>(every * roll(weathers));
    }
    for (; shared.now - sky.since >= every; sky.since += every)
        sky.degree = next_degree(sky.degree, share, degrees, roll(weathers), turns);
    sky.degree = std::min(sky.degree, degrees); // the table changed
    return sky.degree;
}

Area area_of(MapCopy const& m, entt::entity who, std::uint32_t said_zone)
{
    auto const& shared = m.shared();
    auto const& place = m.place(who);
    if (auto const* const terrain = shared.tables->terrain(shared.version))
        if (auto const at = terrain->at(m.key().map, place.x, place.y, place.z); at.area != 0)
            return {.zone = at.zone != 0 ? at.zone : at.area, .area = at.area};
    return {.zone = said_zone, .area = said_zone};
}

void find_its_area(MapCopy const& m, entt::entity who, Under& under)
{
    under.at = area_of(m, who, under.said_zone);
    under.looked_from = m.place(who);
}

void look(MapCopy& m, entt::entity who)
{
    auto& under = m.registry().get<Under>(who);
    if (is_landing(m, who))
        return;
    if (under.sent_elsewhere)
    {
        under.sent_elsewhere = false;
        under.came = m.now();
    }
    if (!under.looked_from || !within(*under.looked_from, m.place(who), m.shared().rules.look_again))
        find_its_area(m, who, under);
    auto const now = weather_of(m.shared(), under.at);
    if (now == under.told)
        return;
    under.told = now;
    m.send(who, Opcode::SMSG_WEATHER, client::write_weather(now, m.now() - under.came <= at_once_for));
}

void keep_looking(MapCopy& m, entt::entity who, Deadline const& /*its own*/)
{
    look(m, who);
    m.later(m.now() + look_every, who, &keep_looking);
}

void land(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto const* const player = r.try_get<Player>(who);
    if (player == nullptr)
        return;
    // From another map, its zone is the old one until its client says; but on a map that is all in one.
    bool const from_another = r.all_of<Under>(who);
    r.emplace_or_replace<Under>(who, Under{.said_zone = from_another ? m.shared().tables->places(m.shared().version).map(m.key().map).zone : player->zone, .came = m.now()});
    if (!is_on_the_road(m, who))
        m.later(m.now() + look_every, who, &keep_looking);
}

// --- .weather ---

std::string words_of(client::Weather const& weather)
{
    auto const kind = client::weather_kind(weather.state);
    if (kind == WeatherKind::fine)
        return "fine";
    return std::format("{} ({}, {:.2f})", kind == WeatherKind::rain ? "rain" : kind == WeatherKind::snow ? "snow" : "sand", weather.state, weather.grade);
}

// The state of that kind that is the nearest.
std::uint32_t state_of(WeatherKind kind, float grade)
{
    auto const nearest = [grade](std::span<const std::uint32_t> of) {
        return *std::ranges::min_element(of, {}, [grade](std::uint32_t state) { return std::fabs(grade_of(state) - grade); });
    };
    constexpr std::array<std::uint32_t, 4> snows{83, 6, 7, 8};
    constexpr std::array<std::uint32_t, 4> sands{84, 41, 42, 22};
    return kind == WeatherKind::rain ? nearest(rain) : kind == WeatherKind::snow ? nearest(snows) : nearest(sands);
}

void tell_the_zone(Shared& shared, std::uint32_t zone)
{
    for (auto const& [guid, m] : shared.players)
        if (auto const who = m->find(guid); !is_on_the_road(*m, who) && m->registry().get<Under>(who).at.zone == zone)
            look(*m, who);
}

void say_the_weather(MapCopy& m, entt::entity who, Area const& at)
{
    constexpr std::array<std::string_view, rules::season_count> seasons{"spring", "summer", "autumn", "winter"};
    auto& shared = m.shared();
    system_line(m, who, std::format("Zone {}, area {}: {}.", at.zone, at.area, words_of(weather_of(shared, at))));
    if (auto const wanted = shared.weathers.wanted.find(at.zone); wanted != shared.weathers.wanted.end())
        return system_line(m, who, std::format("As a game master wants it, {} minutes more. By itself again: .weather auto",
                                       std::chrono::ceil<std::chrono::minutes>(wanted->second.until - m.now()).count()));
    if (shared.game.of(Rule::weather_enabled) == 0)
        return system_line(m, who, "The rule weather.enabled is 0: it is fine everywhere.");
    auto const* const own = climate_of(shared, at.area);
    auto const* const climate = own != nullptr ? own : climate_of(shared, at.zone);
    if (climate == nullptr)
        return system_line(m, who, "By itself, it is always fine here.");
    system_line(m, who, std::format("By itself, in {}: {} for {:.0f} % of the time.", seasons.at(static_cast<std::size_t>(season_now(shared))),
                            words_of({climate->state, grade_of(climate->state)}), share_of(shared, *climate) * 100));
}

// .weather; .weather rain 0.75 30; .weather clear 30; .weather auto. The first letters of a word are enough.
void weather_command(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::uint32_t most_minutes = 7 * 24 * 60;
    constexpr std::array<std::string_view, 5> known{"rain", "snow", "sand", "clear", "auto"};
    auto const usage = [&] {
        system_line(m, who, ".weather");
        system_line(m, who, ".weather rain|snow|sand [0-1] [minutes]");
        system_line(m, who, ".weather clear [minutes]");
        system_line(m, who, ".weather auto");
    };
    auto& shared = m.shared();
    auto const& under = m.registry().get<Under>(who);
    auto const at = area_of(m, who, under.said_zone);
    auto const typed = words.word();
    if (typed.empty())
        return say_the_weather(m, who, at);
    auto const is_it = [typed](std::string_view one) { return one.starts_with(typed); };
    auto const which = std::ranges::find_if(known, is_it);
    if (std::ranges::count_if(known, is_it) != 1)
        return usage();
    if (at.zone == 0)
        return system_line(m, who, "Your zone is not known yet.");
    if (*which == "auto")
    {
        if (!words.rest().empty())
            return usage();
        shared.weathers.wanted.erase(at.zone);
    }
    else
    {
        float grade = 0.5F;
        std::uint32_t minutes = 60;
        bool const clear = *which == "clear";
        if (!clear && !words.rest().empty())
        {
            auto const given = words.number<float>();
            if (!given || *given < 0 || *given > 1)
                return usage();
            grade = *given;
        }
        if (!words.rest().empty())
        {
            auto const given = words.number<std::uint32_t>();
            if (!given || *given == 0 || *given > most_minutes || !words.rest().empty())
                return usage();
            minutes = *given;
        }
        client::Weather wanted;
        if (!clear && grade > 0)
            wanted = {.state = state_of(*which == "rain" ? WeatherKind::rain : *which == "snow" ? WeatherKind::snow : WeatherKind::sand, grade), .grade = grade};
        shared.weathers.wanted.insert_or_assign(at.zone, Weathers::Wanted{.weather = wanted, .until = m.now() + std::chrono::minutes{minutes}});
    }
    tell_the_zone(shared, at.zone);
    say_the_weather(m, who, at);
}

} // namespace

std::span<const std::uint32_t> degrees_of(std::uint32_t const& state) noexcept
{
    switch (state)
    {
    case 0:
    case client::fine_weather: return {};
    case 2: return rain;
    case 6: return snow;
    case 41: return sand;
    case 83: return flakes;
    case 85: return dust;
    case 97: return northrend;
    default: return {&state, 1};
    }
}

float grade_of(std::uint32_t state) noexcept
{
    switch (state)
    {
    case 0:
    case client::fine_weather: return 0;
    case 61: return 0.2F;
    case 85: return 0.22F;
    case 81: return 0.23F;
    case 2: return 0.25F;
    case 83:
    case 98: return 0.28F;
    case 84:
    case 87: return 0.3F;
    case 4:
    case 7:
    case 42:
    case 99: return 0.75F;
    case 5:
    case 8:
    case 21:
    case 22:
    case 100: return 1;
    default: return 0.5F;
    }
}

namespace
{

// How long it is not fine, for the time it is at its lightest.
double all_degrees(std::size_t degrees, Turns const& turns) noexcept
{
    auto const heavier = turns.worse / turns.better; // how much of the time it is at a degree, for the time it is at the one below
    double out = 0;
    double part = 1;
    for (std::size_t i = 0; i < degrees; ++i, part *= heavier)
        out += part;
    return out;
}

} // namespace

Turns turns_of(rules::Rules const& rules) noexcept
{
    auto const better = rules.of(Rule::weather_gets_better) / 100;
    return {.better = better, .worse = std::min(rules.of(Rule::weather_gets_worse) / 100, 1 - better)};
}

Odds odds_of(double share, std::size_t degrees, Turns const& turns) noexcept
{
    if (share <= 0 || degrees == 0)
        return {.begins = 0, .ends = 1};
    if (share >= 1)
        return {.begins = 1, .ends = 0};
    // As often as it begins, it ends: (1 - share) x begins = share / all x ends.
    auto const all = all_degrees(degrees, turns);
    auto const begins = share / all * turns.better / (1 - share);
    if (begins <= 1)
        return {.begins = begins, .ends = turns.better};
    return {.begins = 1, .ends = (1 - share) * all / share};
}

std::size_t next_degree(std::size_t now, double share, std::size_t degrees, double roll, Turns const& turns) noexcept
{
    auto const odds = odds_of(share, degrees, turns);
    if (now == 0)
        return roll < odds.begins ? 1 : 0;
    auto const better = now == 1 ? odds.ends : turns.better;
    if (roll < better)
        return now - 1;
    return roll < better + turns.worse && now < degrees ? now + 1 : now;
}

std::size_t any_degree(double share, std::size_t degrees, double roll, Turns const& turns) noexcept
{
    if (roll >= share || degrees == 0)
        return 0;
    auto left = roll / share * all_degrees(degrees, turns);
    auto const heavier = turns.worse / turns.better;
    double part = 1;
    std::size_t out = 1;
    for (; out < degrees && left >= part; ++out, part *= heavier)
        left -= part;
    return out;
}

rules::Season season_of(std::chrono::system_clock::time_point now)
{
    auto const date = client::packed_time(now);
    auto const month = (date >> 20U & 0xFU) + 1;
    auto const day = (date >> 14U & 0x3FU) + 1;
    auto const since = [&](std::uint32_t first_month, std::uint32_t first_day) { return month > first_month || (month == first_month && day >= first_day); };
    return !since(3, 20) || since(12, 21) ? rules::Season::winter : !since(6, 21) ? rules::Season::spring : !since(9, 22) ? rules::Season::summer : rules::Season::autumn;
}

client::Weather weather_of(Shared& shared, Area const& where)
{
    if (auto const wanted = shared.weathers.wanted.find(where.zone); wanted != shared.weathers.wanted.end())
    {
        if (shared.now < wanted->second.until)
            return wanted->second.weather;
        shared.weathers.wanted.erase(wanted);
    }
    if (shared.game.of(Rule::weather_enabled) == 0)
        return {};
    auto const* climate = climate_of(shared, where.area);
    auto area = where.area;
    if (climate == nullptr)
        climate = climate_of(shared, area = where.zone);
    if (climate == nullptr)
        return {};
    auto const degrees = degrees_of(climate->state);
    auto const share = share_of(shared, *climate);
    if (degrees.empty() || share <= 0)
        return {};
    auto state = climate->state;
    if (!is_always_so(shared, *climate))
    {
        auto const degree = degree_of(shared, area, share, degrees.size());
        if (degree == 0)
            return {};
        state = degrees[degree - 1];
    }
    return client::has_weather(state) ? client::Weather{.state = state, .grade = grade_of(state)} : client::Weather{};
}

client::Weather weather_at_arrival(MapCopy& m, entt::entity who)
{
    auto& under = m.registry().get<Under>(who);
    find_its_area(m, who, under);
    under.told = weather_of(m.shared(), under.at);
    return under.told;
}

void look_at_the_sky(MapCopy& m, entt::entity who)
{
    auto& under = m.registry().get<Under>(who);
    under.said_zone = m.registry().get<Player>(who).zone;
    under.looked_from.reset();
    look(m, who);
}

void sky_of_elsewhere(MapCopy& m, entt::entity who)
{
    auto& under = m.registry().get<Under>(who);
    under.sent_elsewhere = true;
    under.looked_from.reset();
}

void weather(Subjects& to)
{
    to.lands(&land);
    to.carries<Under>(); // that it has one says it comes from another map
    to.command({"weather", &weather_command});
}

} // namespace cm::map::world
