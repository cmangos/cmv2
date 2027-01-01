// SPDX-License-Identifier: MIT
// What a unit has for a body, by what it looks like: how far around it goes, how far it strikes, how big its model is.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

namespace cm::gamedata
{

class ClientData;

struct Body // of a model, at its size 1
{
    double radius = 0.389; // one that nobody knows has that of the smallest things, and the arm of a man
    double reach = 1.5;

    friend bool operator==(Body const&, Body const&) = default;
};
using Bodies = std::map<std::uint32_t, Body>; // by model

// A text of ours (data/bodies.txt), for each version.
[[nodiscard]] cm::expected<std::array<Bodies, link::expansion_count>, std::string> read_bodies(std::string_view text);

// What the client makes of a display.
struct Shape
{
    std::uint32_t model = 0;
    float size = 1;    // of all that makes it: the display, its model, and its race for one that looks like a playable one
    float display = 1; // of the display alone: a corpse is told no more than this
};
class Shapes
{
public:
    [[nodiscard]] static cm::expected<Shapes, std::string> read(ClientData& client);

    [[nodiscard]] Shape of(std::uint32_t display) const; // one that it does not have: of size 1
    void set(std::uint32_t display, Shape const& shape) { m_shapes[display] = shape; }

private:
    std::unordered_map<std::uint32_t, Shape> m_shapes;
};

} // namespace cm::gamedata
