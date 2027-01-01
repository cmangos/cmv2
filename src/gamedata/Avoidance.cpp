// SPDX-License-Identifier: MIT
#include "gamedata/Avoidance.h"

#include "gamedata/TextTable.h"

#include <istream>

namespace cm::gamedata
{

cm::expected<std::array<ClassAvoidance, link::expansion_count>, std::string> read_class_avoidance(std::string_view text)
{
    return text::read_lines<ClassAvoidance>(text, "games class dodge_most parry_most missed_most slope", [](std::istream& words, Avoidance& one) {
        words >> one.dodge_most >> one.parry_most >> one.missed_most >> one.slope;
        return true;
    });
}

Avoidance avoidance_of(ClassAvoidance const& all, std::uint8_t class_id)
{
    auto const at = all.find(class_id);
    return at == all.end() ? Avoidance{} : at->second;
}

} // namespace cm::gamedata
