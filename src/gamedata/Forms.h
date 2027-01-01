// SPDX-License-Identifier: MIT
// What the client does not say of its forms and stances (ShapeshiftForm, SpellTables.h): what each makes of whom, as it is told to the clients, and the
// spells that go with it. Tables of the rules (rules/Tables.h: form_look, form_colour, form_spell), whose originals are texts of data/.
#pragma once

#include "gamedata/SpellTables.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

struct FormLook
{
    enum class ColourOf : std::uint8_t // as the table has them
    {
        nothing,
        hair,
        skin,
    };
    std::uint32_t display = 0;
    ColourOf colour_of = ColourOf::nothing; // whose colour may make it another: `colours`

    friend bool operator==(FormLook const&, FormLook const&) = default;
};

struct Forms
{
    static constexpr std::uint8_t every_race = 0; // but those that have a line

    struct Wearer
    {
        std::uint8_t race = 0;
        std::uint8_t gender = 0;
        std::uint8_t hair_colour = 0;
        std::uint8_t skin = 0;
        bool of_the_horde = false;
    };
    // `row`: of the client, null when it has none. 0: its own looks.
    [[nodiscard]] std::uint32_t display(std::uint8_t form, Wearer const& who, ShapeshiftForm const* row) const;

    std::map<std::pair<std::uint8_t, std::uint8_t>, FormLook> looks;       // by form and race; else as the client says
    std::map<std::array<std::uint8_t, 4>, std::uint32_t> colours;          // the display, by form, race, gender, colour
    std::map<std::uint8_t, std::vector<std::uint32_t>> spells;             // by form, in their order

    friend bool operator==(Forms const&, Forms const&) = default;
};

struct FormTexts // data/form_looks.txt, data/form_colours.txt, data/form_spells.txt, that say how they are written
{
    std::string_view looks{};
    std::string_view colours{};
    std::string_view spells{};
};
// The error says which text, and which line.
[[nodiscard]] cm::expected<std::array<Forms, link::expansion_count>, std::string> read_forms(FormTexts const& texts);

} // namespace cm::gamedata
