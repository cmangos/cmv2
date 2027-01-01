// SPDX-License-Identifier: MIT
#include "gamedata/Bodies.h"

#include "gamedata/Characters.h"
#include "gamedata/ClientData.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <istream>

namespace cm::gamedata
{

namespace
{

struct DisplayRow
{
    std::uint32_t id = 0;
    std::uint32_t model = 0;
    std::uint32_t extra = 0;
    float scale = 1;

    static constexpr auto table()
    {
        return describe("dbc_creature_display_info", column<&DisplayRow::model>("ModelID"), column<&DisplayRow::extra>("ExtendedDisplayInfoID"),
            column<&DisplayRow::scale>("CreatureModelScale"));
    }
};
struct ExtraRow // one that looks like a playable race
{
    std::uint32_t id = 0;
    std::uint32_t race = 0;
    std::uint32_t gender = 0;

    static constexpr auto table() { return describe("dbc_creature_display_info_extra", column<&ExtraRow::race>("DisplayRaceID"), column<&ExtraRow::gender>("DisplaySexID")); }
};
struct ModelRow
{
    std::uint32_t id = 0;
    float scale = 1;

    static constexpr auto table() { return describe("dbc_creature_model_data", column<&ModelRow::scale>("ModelScale")); }
};

} // namespace

cm::expected<std::array<Bodies, link::expansion_count>, std::string> read_bodies(std::string_view text)
{
    return text::read_lines<Bodies>(text, "games model radius reach", [](std::istream& words, Body& one) {
        words >> one.radius >> one.reach;
        return true;
    });
}

cm::expected<Shapes, std::string> Shapes::read(ClientData& client)
{
    auto const displays = client.read<DisplayRow>();
    auto const models = client.read<ModelRow>();
    auto const extras = client.read<ExtraRow>();
    auto const races = client.read<ChrRace>();
    if (!displays || !models || !extras || !races)
        return cm::unexpected(!displays ? displays.error() : !models ? models.error() : !extras ? extras.error() : races.error());
    constexpr auto known = [](float scale) { return scale > 0 ? scale : 1.0F; };
    // Of the race it looks like: that of the display of its players.
    auto const of_its_race = [&](std::uint32_t number) {
        auto const* const extra = extras->find(number);
        auto const* const race = extra == nullptr ? nullptr : races->find(extra->race);
        auto const* const its = race == nullptr ? nullptr : displays->find(extra->gender == 1 ? race->female_display : race->male_display);
        return its == nullptr ? 1.0F : known(its->scale);
    };
    constexpr float least = 0.1F; // nothing smaller was ever told
    Shapes out;
    for (auto const& one : displays->rows())
    {
        auto const* const model = models->find(one.model);
        auto const scale = known(one.scale) * (model == nullptr ? 1.0F : known(model->scale)) * of_its_race(one.extra);
        out.m_shapes.emplace(one.id, Shape{.model = one.model, .size = std::max(scale, least), .display = known(one.scale)});
    }
    return out;
}

Shape Shapes::of(std::uint32_t display) const
{
    auto const at = m_shapes.find(display);
    return at == m_shapes.end() ? Shape{} : at->second;
}

} // namespace cm::gamedata
