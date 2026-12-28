// SPDX-License-Identifier: MIT
#include "vault/db/Names.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

namespace cm::vault
{

namespace
{

namespace msg = cm::link::msg;
using msg::NameProblem;

bool in(char32_t c, char32_t first, char32_t last)
{
    return c >= first && c <= last;
}

// --- Alphabets --------------------------------------------------------------------------------------------------

bool basic_latin(char32_t c)
{
    return in(c, U'a', U'z') || in(c, U'A', U'Z');
}

bool extended_latin(char32_t c)
{
    return basic_latin(c) || in(c, 0xC0, 0xD6) || in(c, 0xD8, 0xF6) || in(c, 0xF8, 0xFE) || in(c, 0x0100, 0x012F) ||
           c == 0x1E9E;
}

bool cyrillic(char32_t c)
{
    return in(c, 0x0410, 0x044F) || c == 0x0401 || c == 0x0451;
}

bool east_asian(char32_t c)
{
    return in(c, 0x1100, 0x11F9)     // Hangul Jamo
           || in(c, 0x3041, 0x30FF)  // Hiragana, Katakana
           || in(c, 0x3131, 0x318E)  // Hangul compatibility Jamo
           || in(c, 0x31F0, 0x31FF)  // Katakana phonetic extensions
           || in(c, 0x3400, 0x4DB5)  // CJK ideographs, extension A
           || in(c, 0x4E00, 0x9FC3)  // CJK unified ideographs
           || in(c, 0xAC00, 0xD7A3)  // Hangul syllables
           || in(c, 0xFF01, 0xFFEE); // half-width and full-width forms
}

struct Alphabet
{
    std::uint8_t bit;
    bool (*contains)(char32_t);
};

constexpr std::array<Alphabet, 4> alphabets{{
    {msg::alphabet::basic_latin, &basic_latin},
    {msg::alphabet::extended_latin, &extended_latin},
    {msg::alphabet::cyrillic, &cyrillic},
    {msg::alphabet::east_asian, &east_asian},
}};

bool written_in(std::u32string const& name, Alphabet const& alphabet)
{
    for (auto const c : name)
    {
        if (!alphabet.contains(c))
            return false;
    }
    return true;
}

} // namespace

NameCheck check_name(std::string_view input, msg::NamingRules const& rules)
{
    NameCheck out;
    // Valid UTF-8 without NUL (the link's rule), else no letter of any alphabet.
    auto points = cm::link::code_points(input);
    if (!points)
    {
        out.problem = NameProblem::invalid_character;
        return out;
    }
    if (points->empty())
    {
        out.problem = NameProblem::empty;
        return out;
    }
    auto const max_length = std::min<std::size_t>(rules.max_length == 0 ? msg::max_name_characters : rules.max_length,
        msg::max_name_characters);
    if (points->size() > max_length)
    {
        out.problem = NameProblem::too_long;
        return out;
    }
    if (points->size() < std::max<std::size_t>(rules.min_length, 1))
    {
        out.problem = NameProblem::too_short;
        return out;
    }
    (*points)[0] = cm::link::upper_letter((*points)[0]);
    for (std::size_t i = 1; i < points->size(); ++i)
        (*points)[i] = cm::link::lower_letter((*points)[i]);

    bool written = false;
    bool every_letter_allowed = true; // each letter belongs to some allowed alphabet
    for (auto const& alphabet : alphabets)
    {
        if ((rules.alphabets & alphabet.bit) != 0 && written_in(*points, alphabet))
            written = true;
    }
    if (!written)
    {
        for (auto const c : *points)
        {
            bool known = false;
            for (auto const& alphabet : alphabets)
                known = known || ((rules.alphabets & alphabet.bit) != 0 && alphabet.contains(c));
            every_letter_allowed = every_letter_allowed && known;
        }
        out.problem = every_letter_allowed ? NameProblem::mixed_alphabets : NameProblem::invalid_character;
        return out;
    }
    out.name = cm::link::from_code_points(*points);
    out.key = name_key(out.name);
    return out;
}

std::string name_key(std::string_view name)
{
    return cm::link::fold_case(name);
}

} // namespace cm::vault
