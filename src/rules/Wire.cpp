// SPDX-License-Identifier: MIT
#include "rules/Wire.h"

#include <bit>
#include <utility>

namespace cm::rules
{

link::msg::RealmRules to_wire(std::vector<Change> const& changed, std::uint8_t realm)
{
    link::msg::RealmRules out{.realm = realm, .changes = {}};
    for (auto& one : changes_for(changed, realm))
        out.changes.push_back({.table = std::move(one.cell.table), .row = std::move(one.cell.row), .column = std::move(one.cell.column),
            .multiplies = one.how == How::multiplies, .value = std::bit_cast<std::uint64_t>(one.value)});
    return out;
}

std::vector<Change> from_wire(link::msg::RealmRules const& told)
{
    std::vector<Change> out;
    for (auto const& one : told.changes)
    {
        Change change{.cell = {one.table, one.row, one.column}, .realm = every_realm, .how = one.multiplies ? How::multiplies : How::sets,
            .value = std::bit_cast<double>(one.value), .by = {}, .at = 0};
        if (makes_sense(change.cell, change.how, change.value))
            out.push_back(std::move(change));
    }
    return out;
}

} // namespace cm::rules
