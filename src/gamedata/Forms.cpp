// SPDX-License-Identifier: MIT
#include "gamedata/Forms.h"

#include "gamedata/TextTable.h"

#include <format>
#include <istream>
#include <optional>
#include <sstream>

namespace cm::gamedata
{

namespace
{

using All = std::array<Forms, link::expansion_count>;

constexpr std::uint32_t last_form = 255;
constexpr std::uint32_t last_race = 255;
constexpr std::uint32_t last_colour = 255;

// read(words, the forms of a game) for each line of the text and each of its games; false: the line is wrong. The error, or nothing.
template <class Read>
std::string each_line(std::string_view name, std::string_view text, std::string_view expected, All& out, Read const& read)
{
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string games;
        if (!(words >> games))
            continue;
        auto const of = text::set_of(games, true);
        std::string rest;
        std::getline(words, rest);
        for (std::size_t version = 0; version < out.size(); ++version)
        {
            std::istringstream own{rest};
            own.imbue(std::locale::classic());
            if (!of || ((*of >> version & 1U) != 0 && !read(own, out.at(version))))
                return std::format("{}, line {}: expected \"{}\", once for each", name, number, expected);
        }
    }
    return {};
}

// The numbers up to the end of the line; nothing: there is none, or something else.
std::optional<std::vector<std::uint32_t>> numbers(std::istream& words)
{
    std::vector<std::uint32_t> out;
    for (std::uint32_t one = 0; words >> one;)
        out.push_back(one);
    return words.eof() && !out.empty() ? std::optional{std::move(out)} : std::nullopt;
}

std::uint8_t small(std::uint32_t number)
{
    return static_cast<std::uint8_t>(number);
}

bool read_look(std::istream& words, Forms& out)
{
    std::uint32_t form = 0;
    std::uint32_t race = 0;
    FormLook one;
    if (!(words >> form >> race >> one.display) || form == 0 || form > last_form || race > last_race || one.display == 0)
        return false;
    if (std::string word; words >> word)
    {
        if (word != "hair" && word != "skin")
            return false;
        one.colour_of = word == "hair" ? FormLook::ColourOf::hair : FormLook::ColourOf::skin;
        if (words >> word)
            return false;
    }
    return out.looks.try_emplace({small(form), small(race)}, one).second;
}

bool read_colours(std::istream& words, Forms& out)
{
    std::string forms;
    std::uint32_t race = 0;
    std::string gender;
    std::uint32_t display = 0;
    words >> forms >> race >> gender >> display;
    auto const those = text::set_of(forms, false);
    bool const both = gender == "both";
    if (!words || !those || race == 0 || race > last_race || display == 0 || (!both && gender != "men" && gender != "women"))
        return false;
    auto const colours = numbers(words);
    if (!colours)
        return false;
    for (std::uint8_t form = 1; form < 32; ++form)
        for (std::uint8_t of = 0; of < 2; ++of)
            if ((*those >> form & 1U) != 0 && (both || (gender == "women") == (of == 1)))
                for (auto const colour : *colours)
                    if (colour > last_colour || !out.colours.try_emplace({form, small(race), of, small(colour)}, display).second)
                        return false;
    return true;
}

bool read_spells(std::istream& words, Forms& out)
{
    std::uint32_t form = 0;
    if (!(words >> form) || form == 0 || form > last_form)
        return false;
    auto spells = numbers(words);
    return spells && out.spells.try_emplace(small(form), std::move(*spells)).second;
}

} // namespace

std::uint32_t Forms::display(std::uint8_t form, Wearer const& who, ShapeshiftForm const* row) const
{
    auto at = looks.find({form, who.race});
    if (at == looks.end())
        at = looks.find({form, every_race});
    if (at != looks.end())
    {
        using ColourOf = FormLook::ColourOf;
        auto const& its = at->second;
        if (its.colour_of != ColourOf::nothing)
            if (auto const other = colours.find({form, who.race, who.gender, its.colour_of == ColourOf::hair ? who.hair_colour : who.skin}); other != colours.end())
                return other->second;
        return its.display;
    }
    if (row == nullptr)
        return 0;
    return who.of_the_horde && row->displays[1] != 0 ? row->displays[1] : row->displays[0];
}

cm::expected<All, std::string> read_forms(FormTexts const& texts)
{
    All out;
    auto wrong = each_line("form_looks", texts.looks, "games form race display [hair|skin]", out, read_look);
    if (wrong.empty())
        wrong = each_line("form_colours", texts.colours, "games forms race men|women|both display colour...", out, read_colours);
    if (wrong.empty())
        wrong = each_line("form_spells", texts.spells, "games form spell...", out, read_spells);
    if (!wrong.empty())
        return cm::unexpected(std::move(wrong));
    return out;
}

} // namespace cm::gamedata
