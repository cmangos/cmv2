// SPDX-License-Identifier: MIT
// 3.3.5a: how far a class goes in dodging, parrying and being missed, by what it has beyond its own.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace cm::gamedata
{

// x percents make 1 / (1 / most + slope / x). A most of 0: no such limit.
struct Avoidance
{
    double dodge_most = 0;
    double parry_most = 0;
    double missed_most = 0;
    double slope = 0;

    friend bool operator==(Avoidance const&, Avoidance const&) = default;
};

using ClassAvoidance = std::map<std::uint32_t, Avoidance>; // by class
// A text of ours (data/class_avoidance.txt), for each version.
[[nodiscard]] cm::expected<std::array<ClassAvoidance, link::expansion_count>, std::string> read_class_avoidance(std::string_view text);
// One without a row has no limit.
[[nodiscard]] Avoidance avoidance_of(ClassAvoidance const& all, std::uint8_t class_id);

} // namespace cm::gamedata
