// SPDX-License-Identifier: MIT
#include "social/core/Names.h"

#include <cm/link/Text.h>

namespace cm::social
{

std::string name_key(std::string_view name)
{
    return link::fold_case(name);
}

std::string normalise_name(std::string_view name)
{
    auto points = link::code_points(name);
    if (!points || points->empty())
        return std::string{name};
    (*points)[0] = link::upper_letter((*points)[0]);
    for (std::size_t i = 1; i < points->size(); ++i)
        (*points)[i] = link::lower_letter((*points)[i]);
    return link::from_code_points(*points);
}

std::string clip_characters(std::string_view text, std::size_t characters)
{
    std::size_t at = 0;
    std::size_t count = 0;
    while (at < text.size() && count < characters)
    {
        auto const length = link::detail::utf8_sequence(text, at);
        at += length == 0 ? 1 : length;
        ++count;
    }
    return std::string{text.substr(0, at)};
}

} // namespace cm::social
