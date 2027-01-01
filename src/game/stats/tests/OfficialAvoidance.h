// SPDX-License-Identifier: MIT
// How far a class goes in dodging and parrying, as the original game has it: data/class_avoidance.txt.
#pragma once

#include "gamedata/Avoidance.h"
#include "gamedata/TextTable.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace cm::stats::test
{

inline gamedata::Avoidance official_avoidance(link::Expansion version, std::uint8_t class_id)
{
    static auto const all = gamedata::read_class_avoidance(gamedata::text::content(std::filesystem::path{CM_TABLES} / "class_avoidance.txt").value()).value();
    return gamedata::avoidance_of(all.at(static_cast<std::size_t>(version)), class_id);
}

} // namespace cm::stats::test
