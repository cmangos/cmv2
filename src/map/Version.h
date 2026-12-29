// SPDX-License-Identifier: MIT
#pragma once

#include <cm/link/Expansion.h>

namespace cm::map
{

// What is written for one version, chosen now: f.template operator()<the version>().
template <class F>
void in_version(link::Expansion version, F const& f)
{
    switch (version)
    {
    case link::Expansion::classic: return f.template operator()<link::Expansion::classic>();
    case link::Expansion::tbc: return f.template operator()<link::Expansion::tbc>();
    case link::Expansion::wotlk: return f.template operator()<link::Expansion::wotlk>();
    }
}

} // namespace cm::map
