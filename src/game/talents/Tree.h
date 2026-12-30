// SPDX-License-Identifier: MIT
// The talents of the classes and, in 3.3.5a, the glyphs, as the client has them: Data has them all, read once; nothing in it changes afterwards.
//
//   a talent     a place in a tree of its class, one spell for each of its ranks (five at most); the one before it that it asks, if any
//   a glyph      a spell too, that goes in a socket of its kind: three major, three minor
//
// What may be learned, for how many points: Rules.h.
#pragma once

#include "gamedata/ClientData.h"
#include "gamedata/Table.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::talents
{

struct Talent
{
    static constexpr std::uint32_t is_a_spell = 1; // of flags: it is cast, and shown in the book

    std::uint32_t id = 0;
    std::uint32_t tree = 0;
    std::uint32_t tier = 0; // from 0: each asks five points more in the tiers above it
    std::uint32_t column = 0;
    std::array<std::uint32_t, 9> spells{};        // by rank; 0: no such rank
    std::array<std::uint32_t, 3> needs{};         // other talents; 0: none
    std::array<std::uint32_t, 3> needs_rank{};    // from 0
    std::uint32_t flags = 0;
    std::uint32_t needs_spell = 0;

    [[nodiscard]] std::uint8_t ranks() const noexcept;

    static constexpr auto table()
    {
        using gamedata::column;
        return gamedata::describe("dbc_talent", column<&Talent::tree>("TabID"), column<&Talent::tier>("TierID"), column<&Talent::column>("ColumnIndex"),
            column<&Talent::spells>("SpellRank"), column<&Talent::needs>("PrereqTalent"), column<&Talent::needs_rank>("PrereqRank"),
            column<&Talent::flags>("Flags"), column<&Talent::needs_spell>("RequiredSpellID"));
    }
};

struct Tree
{
    std::uint32_t id = 0;
    std::uint32_t classes = 0; // a bit each; 0: of a hunter's pets
    std::uint32_t order = 0;

    static constexpr auto table()
    {
        using gamedata::column;
        return gamedata::describe("dbc_talent_tab", column<&Tree::classes>("ClassMask"), column<&Tree::order>("OrderIndex"));
    }
};

struct Glyph
{
    std::uint32_t id = 0;
    std::uint32_t spell = 0;
    std::uint32_t kind = 0; // of the sockets it goes in: 0 major, 1 minor

    static constexpr auto table()
    {
        using gamedata::column;
        return gamedata::describe("dbc_glyph_properties", column<&Glyph::spell>("SpellID"), column<&Glyph::kind>("GlyphSlotFlags"));
    }
};

struct Socket
{
    std::uint32_t id = 0;
    std::uint32_t kind = 0;
    std::uint32_t place = 0; // from 1

    static constexpr auto table()
    {
        using gamedata::column;
        return gamedata::describe("dbc_glyph_slot", column<&Socket::kind>("Type"), column<&Socket::place>("Tooltip"));
    }
};

struct Rank // one that somebody has, or wants
{
    std::uint32_t talent = 0;
    std::uint8_t rank = 0; // from 0

    friend bool operator==(Rank const&, Rank const&) = default;
};

inline constexpr std::size_t sockets = 6;

struct Data
{
    link::Expansion version = link::Expansion::classic;
    gamedata::Table<Talent> talents;
    gamedata::Table<Tree> trees;
    gamedata::Table<Glyph> glyphs; // empty before 3.3.5a, and the sockets
    gamedata::Table<Socket> glyph_sockets;

    [[nodiscard]] static cm::expected<Data, std::string> read(gamedata::ClientData& client);

    [[nodiscard]] bool is_for(Talent const& talent, std::uint8_t class_id) const noexcept;
    // The talent of this class one of whose ranks this spell is.
    [[nodiscard]] std::optional<Rank> rank_of(std::uint32_t spell, std::uint8_t class_id) const noexcept;
    // 0: there is no such rank.
    [[nodiscard]] std::uint32_t spell_of(Rank const& rank) const noexcept;
    // As 2.4.3's client is told them of another player: a bit for each rank there is of its class, by tree, tier and column, seven in a byte;
    // set for the rank it has of each talent, not for those before it.
    [[nodiscard]] std::vector<std::uint8_t> told_to_who_inspects(std::uint8_t class_id, std::span<const Rank> learned) const;
    [[nodiscard]] Socket const* socket(std::size_t place) const noexcept; // from 0

    // To be called once the tables changed.
    void index();

private:
    struct Place
    {
        std::uint32_t spell = 0;
        Rank rank;
    };
    std::vector<Place> m_by_spell;
};

} // namespace cm::talents
