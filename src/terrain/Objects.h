// SPDX-License-Identifier: MIT
// What stops a body of the game's own objects (doors, chests, ships, bridges): <client data>/<version>/objects/objects.cmm, written by
// cm_extract (ObjectsFile.h), apart from the scenery (Models.h), that never changes. An object is known by its display, a number of the
// client's GameObjectDisplayInfo; where it stands, and whether it counts now (a door that is open, a chest that is gone), a server knows.
//
//   header    that of Models.h, but for its magic and its format; its last u32: how many displays
//   index     for each model, u64 where it starts, u64 its size in bytes; a multiple of 8
//   displays  by their number, each once: u32 its number; u32 what is known of it (Solid); u32 its model, 0xFFFFFFFF: none; 6 x f32 its box,
//             zeros without a model
//   models    as in Models.h, each once, however many displays have it
//
// Of a building (WMO), a model has the building's groups, then one more for each object it is furnished with that stops a body (the masts, the
// crates of a ship), of no flags: its triangles are those of an object.
//
// The bit 15 of a triangle (one can see through it) is, as in the scenery, that of all the triangles of an object (M2): it says what it is
// made of, not that a closed door lets one see. Which objects hide is for a server to say; of one that does, hides() tells where.
#pragma once

#include "terrain/Scenery.h"

namespace cm::terrain
{

inline constexpr std::uint32_t objects_magic = 0x314F4D43; // "CMO1"
inline constexpr std::uint32_t objects_format = 1;
inline constexpr std::string_view objects_file = "objects.cmm";
inline constexpr std::size_t display_size = 36;

enum class Solid : std::uint32_t
{
    stops = 1,    // it has triangles that stop a body
    passes = 2,   // its file was read: it has none, one passes through it
    lacks = 3,    // the client names a file it does not have: nothing is drawn, nothing stops
    damaged = 4,  // its file could not be read: nothing is known
    nameless = 5, // the client names no file for it
};

struct Display
{
    std::uint32_t number = 0;
    Solid solid = Solid::passes;
    std::uint32_t model = unknown;
    Box box; // of an object (M2), what its file says, that the triangles may leave; of a building, that of its triangles

    // The client lets everybody through an object (M2) whose box, once it stands there, is flat on an axis of the world, whatever its triangles
    // are. Not so of a building, nor of what the client moves as a part of the world (elevators).
    [[nodiscard]] bool flat_at(Placement const& there) const noexcept;
};

class Objects
{
public:
    // As Models::open() and parse().
    static cm::expected<Objects, std::string> open(std::filesystem::path const& path, link::Expansion expansion);
    static cm::expected<Objects, std::string> parse(std::vector<std::uint8_t> bytes, link::Expansion expansion);
    // That of a version, where cm_extract wrote it. Data made before there was one do not have it: the error says what to type.
    static cm::expected<Objects, std::string> of(std::filesystem::path const& root, link::Expansion expansion);

    // None: the client has no such display.
    [[nodiscard]] std::optional<Display> display(std::uint32_t number) const noexcept;
    // None too when nothing of it stops a body.
    [[nodiscard]] std::optional<Model> model_of(std::uint32_t display) const noexcept;

    // It is between them, as it stands there: a building by its walls, as those of the scenery; an object (M2) by all it is made of.
    [[nodiscard]] bool hides(Display const& what, Placement const& there, Vec const& from, Vec const& to) const noexcept;

    [[nodiscard]] std::uint32_t models() const noexcept { return load<std::uint32_t>(m_bytes.data() + 24); }
    [[nodiscard]] std::uint32_t displays() const noexcept { return load<std::uint32_t>(m_bytes.data() + 28); }
    [[nodiscard]] Display display_at(std::uint32_t which) const noexcept; // by their order
    [[nodiscard]] Model model(std::uint32_t which) const noexcept
    {
        return Model{m_bytes.data() + load<std::uint64_t>(m_bytes.data() + models_header + std::size_t{which} * 16)};
    }
    [[nodiscard]] std::size_t size() const noexcept { return m_bytes.size(); }

private:
    Objects() = default;
    [[nodiscard]] cm::expected<void, std::string> check(link::Expansion expansion) const;
    [[nodiscard]] std::uint8_t const* displays_at() const noexcept { return m_bytes.data() + models_header + std::size_t{models()} * 16; }

    Mapping m_file;
    std::vector<std::uint8_t> m_memory; // of parse()
    std::span<const std::uint8_t> m_bytes;
};

} // namespace cm::terrain
