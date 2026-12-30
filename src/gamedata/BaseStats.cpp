// SPDX-License-Identifier: MIT
#include "gamedata/BaseStats.h"

#include "gamedata/StatTables.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <format>
#include <locale>
#include <sstream>
#include <utility>

namespace cm::gamedata
{

namespace
{

constexpr std::uint8_t death_knight = 6;
constexpr std::int64_t death_knight_level = 55; // it begins there: nothing is said of the levels before
constexpr std::int64_t most_attribute = 10'000;
constexpr std::int64_t most_pool = 1'000'000;

// The words of a line, the remark left out.
class Words
{
public:
    explicit Words(std::string const& line) : m_in{line} { m_in.imbue(std::locale::classic()); }

    std::string word()
    {
        std::string out;
        m_in >> out;
        return out;
    }
    // A number between the two, which "~" may precede.
    std::optional<std::int64_t> number(std::int64_t least, std::int64_t most)
    {
        if ((m_in >> std::ws).peek() == '~')
            m_in.get();
        std::int64_t out = 0;
        if (!(m_in >> out) || out < least || out > most)
            return std::nullopt;
        return out;
    }
    bool ended() { return (m_in >> std::ws).eof(); }

private:
    std::istringstream m_in;
};

// Each line that is not empty, to `take`: false when it is wrong.
template <class Take>
cm::expected<void, std::string> lines_of(std::string_view text, std::string_view expected, Take&& take)
{
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        Words words{line};
        if (words.ended())
            continue;
        if (!take(words) || !words.ended())
            return cm::unexpected(std::format("line {}: expected \"{}\", each once", number, expected));
    }
    return {};
}

bool has(std::uint32_t set, std::uint32_t which) noexcept
{
    return ((set >> which) & 1U) != 0;
}

} // namespace

cm::expected<void, std::string> BaseStats::parse_attributes(std::string_view text, link::Expansion version)
{
    return lines_of(text, "race games races 5 numbers\" or \"class games classes level 5 numbers", [&](Words& words) {
        auto const kind = words.word();
        auto const versions = text::set_of(words.word(), true);
        auto const whom = text::set_of(words.word(), false);
        if ((kind != "race" && kind != "class") || !versions || !whom)
            return false;
        bool const of_race = kind == "race";
        auto const level = of_race ? std::optional<std::int64_t>{1} : words.number(1, 255);
        std::array<std::int64_t, 5> values{};
        for (auto& value : values)
        {
            auto const read = words.number(of_race ? -most_attribute : 1, most_attribute);
            if (!read)
                return false;
            value = *read;
        }
        if (!level)
            return false;
        if (!has(*versions, static_cast<std::uint32_t>(version)) || *level > m_last_level)
            return true;
        for (std::size_t id = 1; id < m_races.size(); ++id)
        {
            if (!has(*whom, static_cast<std::uint32_t>(id)))
                continue;
            if (of_race)
            {
                auto& race = m_races[id];
                if (std::exchange(race.known, true))
                    return false;
                for (std::size_t i = 0; i < values.size(); ++i)
                    race.more[i] = static_cast<std::int16_t>(values[i]);
                continue;
            }
            m_classes[id].resize(m_last_level);
            auto& at = m_classes[id][static_cast<std::size_t>(*level) - 1];
            if (std::exchange(at.attributes_known, true))
                return false;
            for (std::size_t i = 0; i < values.size(); ++i)
                at.stat.attributes[i] = static_cast<std::uint16_t>(values[i]);
        }
        return true;
    });
}

cm::expected<void, std::string> BaseStats::parse_pools(std::string_view text, link::Expansion version)
{
    return lines_of(text, "games classes level health mana", [&](Words& words) {
        auto const versions = text::set_of(words.word(), true);
        auto const classes = text::set_of(words.word(), false);
        auto const level = words.number(1, 255);
        auto const health = words.number(1, most_pool);
        auto const mana = words.number(0, most_pool);
        if (!versions || !classes || !level || !health || !mana)
            return false;
        if (!has(*versions, static_cast<std::uint32_t>(version)) || *level > m_last_level)
            return true;
        for (std::size_t id = 1; id < m_classes.size(); ++id)
        {
            if (!has(*classes, static_cast<std::uint32_t>(id)))
                continue;
            m_classes[id].resize(m_last_level);
            auto& at = m_classes[id][static_cast<std::size_t>(*level) - 1];
            if (std::exchange(at.pools_known, true))
                return false;
            at.stat.health = static_cast<std::uint32_t>(*health);
            at.stat.mana = static_cast<std::uint32_t>(*mana);
        }
        return true;
    });
}

cm::expected<void, std::string> BaseStats::parse_experience(std::string_view text, link::Expansion version)
{
    return lines_of(text, "games level experience", [&](Words& words) {
        auto const versions = text::set_of(words.word(), true);
        auto const level = words.number(1, 255);
        auto const experience = words.number(1, 0x7FFF'FFFF);
        if (!versions || !level || !experience)
            return false;
        if (!has(*versions, static_cast<std::uint32_t>(version)) || *level >= m_last_level)
            return true;
        return std::exchange(m_experience[static_cast<std::size_t>(*level) - 1], static_cast<std::uint32_t>(*experience)) == 0;
    });
}

cm::expected<void, std::string> BaseStats::check() const
{
    std::size_t classes = 0;
    for (std::size_t id = 1; id < m_classes.size(); ++id)
    {
        auto const& levels = m_classes[id];
        if (levels.empty())
            continue;
        ++classes;
        for (std::size_t at = id == death_knight ? death_knight_level - 1 : 0; at < levels.size(); ++at)
            if (!levels[at].attributes_known || !levels[at].pools_known)
                return cm::unexpected(
                    std::format("no {} for the class {} at level {}", levels[at].attributes_known ? "health" : "attributes", id, at + 1));
    }
    if (classes == 0 || std::ranges::none_of(m_races, &Race::known))
        return cm::unexpected(std::string{"no race or no class for this version"});
    for (std::size_t at = 0; at + 1 < m_experience.size(); ++at)
        if (m_experience[at] == 0)
            return cm::unexpected(std::format("no experience for the level {}", at + 1));
    return {};
}

cm::expected<BaseStats, std::string> BaseStats::parse(Texts const& texts, link::Expansion version)
{
    BaseStats out;
    out.m_last_level = last_level(version);
    out.m_experience.resize(out.m_last_level);
    auto const named = [](std::string_view name, cm::expected<void, std::string> const& done) {
        return done ? done : cm::unexpected(std::format("{}: {}", name, done.error()));
    };
    if (auto const done = named("base attributes", out.parse_attributes(texts.attributes, version)); !done)
        return cm::unexpected(done.error());
    if (auto const done = named("base health and mana", out.parse_pools(texts.pools, version)); !done)
        return cm::unexpected(done.error());
    if (auto const done = named("experience", out.parse_experience(texts.experience, version)); !done)
        return cm::unexpected(done.error());
    if (auto const done = out.check(); !done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<BaseStats, std::string> BaseStats::read(std::filesystem::path const& folder, link::Expansion version)
{
    auto const attributes = text::content(folder / "base_attributes.txt");
    if (!attributes)
        return cm::unexpected(attributes.error());
    auto const pools = text::content(folder / "base_pools.txt");
    if (!pools)
        return cm::unexpected(pools.error());
    auto const experience = text::content(folder / "experience.txt");
    if (!experience)
        return cm::unexpected(experience.error());
    auto out = parse({.attributes = *attributes, .pools = *pools, .experience = *experience}, version);
    if (!out)
        return cm::unexpected(text::shown(folder) + ", " + out.error());
    return out;
}

cm::expected<BaseStats, std::string> BaseStats::of_rows(Rows const& rows, link::Expansion version)
{
    BaseStats out;
    out.m_last_level = last_level(version);
    out.m_experience.resize(out.m_last_level);
    for (auto const& [level, experience] : rows.experience)
        if (level >= 1 && level < out.m_last_level)
            out.m_experience[level - 1U] = experience;
    for (auto const& [race, more] : rows.races)
        if (race < out.m_races.size())
            out.m_races.at(race) = {.known = true, .more = more};
    for (auto const& one : rows.classes)
        if (one.id < out.m_classes.size() && one.level >= 1 && one.level <= out.m_last_level)
        {
            auto& levels = out.m_classes.at(one.id);
            levels.resize(out.m_last_level);
            levels[one.level - 1U] = {.attributes_known = true, .pools_known = true, .stat = one.stat};
        }
    if (auto const done = out.check(); !done)
        return cm::unexpected(done.error());
    return out;
}

std::optional<BaseStat> BaseStats::of_class(std::uint8_t class_id, std::uint8_t level) const noexcept
{
    if (class_id >= m_classes.size() || level == 0 || level > m_classes[class_id].size())
        return std::nullopt;
    auto const& at = m_classes[class_id][level - 1U];
    return at.attributes_known && at.pools_known ? std::optional{at.stat} : std::nullopt;
}

std::optional<std::array<std::int16_t, 5>> BaseStats::of_race(std::uint8_t race) const noexcept
{
    return race < m_races.size() && m_races[race].known ? std::optional{m_races[race].more} : std::nullopt;
}

std::optional<BaseStat> BaseStats::of(std::uint8_t race, std::uint8_t class_id, std::uint8_t level) const noexcept
{
    if (race >= m_races.size() || class_id >= m_classes.size() || !m_races[race].known || level == 0 || level > m_classes[class_id].size())
        return std::nullopt;
    auto const& at = m_classes[class_id][level - 1U];
    if (!at.attributes_known || !at.pools_known)
        return std::nullopt;
    auto out = at.stat;
    for (std::size_t i = 0; i < out.attributes.size(); ++i)
        out.attributes[i] = static_cast<std::uint16_t>(std::clamp(int{out.attributes[i]} + m_races[race].more[i], 1, 0xFFFF));
    return out;
}

std::uint32_t BaseStats::experience(std::uint8_t level) const noexcept
{
    return level == 0 || level > m_experience.size() ? 0 : m_experience[level - 1U];
}

} // namespace cm::gamedata
