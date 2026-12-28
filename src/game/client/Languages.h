// SPDX-License-Identifier: MIT
// The languages a character may speak, by the client's number (Languages.dbc: the same numbers in the three versions),
// each with the skill line that teaches it (SkillLine, category 10; 0: anyone may speak it), and the version that
// brought it. The client scrambles a line said in a language its player does not know;
// the server only checks that the speaker knows the language it says.
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cm::client
{

struct LanguageInfo
{
    std::uint32_t id = 0;
    std::uint16_t skill = 0; // 0: no skill needed
    link::Expansion since = link::Expansion::classic;
    std::string_view name;
};

inline constexpr std::uint32_t language_universal = 0;
inline constexpr std::uint32_t language_orcish = 1;
inline constexpr std::uint32_t language_common = 7;
inline constexpr std::uint32_t language_addon = 0xFFFFFFFF; // an add-on's message (2.4.3 and later), not a language

inline constexpr std::array languages{
    LanguageInfo{language_addon, 0, link::Expansion::classic, "addon"},
    LanguageInfo{language_universal, 0, link::Expansion::classic, "universal"},
    LanguageInfo{language_orcish, 109, link::Expansion::classic, "orcish"},
    LanguageInfo{2, 113, link::Expansion::classic, "darnassian"},
    LanguageInfo{3, 115, link::Expansion::classic, "taurahe"},
    LanguageInfo{6, 111, link::Expansion::classic, "dwarvish"},
    LanguageInfo{language_common, 98, link::Expansion::classic, "common"},
    LanguageInfo{8, 139, link::Expansion::classic, "demonic"},
    LanguageInfo{9, 140, link::Expansion::classic, "titan"},
    LanguageInfo{10, 137, link::Expansion::classic, "thalassian"},
    LanguageInfo{11, 138, link::Expansion::classic, "draconic"},
    LanguageInfo{12, 141, link::Expansion::classic, "kalimag"},
    LanguageInfo{13, 313, link::Expansion::classic, "gnomish"},
    LanguageInfo{14, 315, link::Expansion::classic, "troll"},
    LanguageInfo{33, 673, link::Expansion::classic, "gutterspeak"},
    LanguageInfo{35, 759, link::Expansion::tbc, "draenei"},
    LanguageInfo{36, 0, link::Expansion::tbc, "zombie"},
    LanguageInfo{37, 0, link::Expansion::tbc, "gnomish binary"},
    LanguageInfo{38, 0, link::Expansion::tbc, "goblin binary"},
};

// A set of languages: bit n for languages[n].
static_assert(languages.size() <= 32, "a set of languages is a u32");

// The place in `languages` of a language `expansion` has; languages.size() for another number.
[[nodiscard]] constexpr std::size_t language_index(link::Expansion expansion, std::uint32_t id) noexcept
{
    for (std::size_t i = 0; i < languages.size(); ++i)
        if (languages[i].id == id)
            return languages[i].since <= expansion ? i : languages.size();
    return languages.size();
}

// The languages `expansion` has that the skill line `skill` teaches (a set of bits; none: 0).
[[nodiscard]] constexpr std::uint32_t languages_of_skill(link::Expansion expansion, std::uint32_t skill) noexcept
{
    std::uint32_t set = 0;
    for (std::size_t i = 0; i < languages.size(); ++i)
        if (skill != 0 && languages[i].skill == skill && languages[i].since <= expansion)
            set |= std::uint32_t{1} << i;
    return set;
}

} // namespace cm::client
