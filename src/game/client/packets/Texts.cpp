// SPDX-License-Identifier: MIT
#include "game/client/packets/Texts.h"

#include "game/client/Version.h"

namespace cm::client
{

std::size_t max_name_text() noexcept
{
    return since(Expansion::tbc) ? 1023 : 255;
}

std::size_t max_item_name() noexcept
{
    return since(Expansion::tbc) ? 399 : 255;
}

std::size_t max_page_text() noexcept
{
    return since(Expansion::tbc) ? 3999 : 1023;
}

} // namespace cm::client
