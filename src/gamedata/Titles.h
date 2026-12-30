// SPDX-License-Identifier: MIT
// The titles a character may bear, since 2.4.3: "Private %s", "%s the Explorer". 1.12.1 has none but the ranks of its honour.
#pragma once

#include "gamedata/Description.h"

#include <cstdint>
#include <string_view>

namespace cm::gamedata
{

struct Title
{
    std::uint32_t id = 0;
    std::uint32_t bit = 0; // among those a character has; what its client calls it by
    std::string_view name{};
    std::string_view name_of_a_woman{};

    static constexpr auto table()
    {
        return describe("dbc_char_titles", column<&Title::bit>("Mask_ID"), column<&Title::name>("Name_lang"),
                        column<&Title::name_of_a_woman>("Name1_lang"));
    }
};

} // namespace cm::gamedata
