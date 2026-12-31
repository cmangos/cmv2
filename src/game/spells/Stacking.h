// SPDX-License-Identifier: MIT
// Of the auras someone has and one that comes: which stay, which leave, which are there but do nothing, and whether the one that comes is let in.
// Numbers in, an answer out: nothing is changed here.
//
//   a line       the ranks of one spell, and its form for a whole group: a prayer of fortitude is a rank of the word of fortitude. The stronger
//                takes the place of the weaker, the last come of two that are equal; a weaker one is refused. From the client's tables: the ranks it
//                chains, the talents, and the spells of one name in one class
//   a family     one at a time: on someone whoever cast it (a mage's armours, food), or of one caster (a paladin's blessings, a hunter's stings)
//   a group      effects that do not add up: a scroll of strength, a horn of winter, a totem. One acts, the strongest. Of two that are equal, the last
//                come; but when one is of an area, that of the lowest slot. An aura of an area whose effects are beaten stays, put out, and acts
//                again when the other leaves. Another leaves once all its effects are beaten, and is refused if they are when it comes
//   an area      two auras of an area, of one line and two casters, are a group too, by themselves: two paladins' devotion auras
//   one spell    of the same caster begins again. Of two casters: each keeps its own (what hurts or heals in time, what stuns, an area, a channel);
//                or both feed one pile (sunder armour), which stays its first caster's; or the last takes the place
//
// 3.3.5a weighs a group effect by effect: an aura may act by one and not by the other. Before it, an aura acts whole, or not at all.
//
// The lines come from the client. What it does not say, families and groups, is in data/exclusive_auras.txt; without that text, only the lines, the
// areas, the forms and the mounts are known. A line of it for some games (classic, tbc, wotlk, between commas, * for all); # begins a remark:
//
//     *      line 1243 21562                   these, and the ranks of each, are one line
//     *      family seal caster 20154 20162    one at a time: "caster" of each caster, "target" in all
//     wotlk  group strength 8076:0 57330:0     these effects, counted from 0, do not add up
//     wotlk  own 53651                         each caster keeps its own, whatever the client's data let think
//
// A spell its game has not is passed over.
#pragma once

#include "gamedata/SpellTables.h"
#include "gamedata/Table.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::spells
{

// All that counts of a spell, settled when the server starts: only whole numbers are compared afterwards.
struct Kinship
{
    static constexpr std::uint8_t passive = 1;   // no other takes its place, nor it another's; one of an area may be put out
    static constexpr std::uint8_t of_area = 2;
    static constexpr std::uint8_t own = 4;       // each caster keeps its own
    static constexpr std::uint8_t piles_up = 8;
    static constexpr std::uint8_t on_ground = 16; // of an area too: two ranks of it are two pools

    std::uint32_t id = 0;
    std::uint32_t line = 0;              // the lowest id of it; alone: its own
    std::uint64_t one_on_target = 0;     // families, a bit each
    std::uint64_t one_of_caster = 0;     // likewise
    std::array<std::uint32_t, 3> kinds{}; // by effect, what it changes: only the same are compared; 0: nothing to compare
    std::array<std::uint16_t, 3> groups{}; // by effect; 0: none
    std::uint8_t auras = 0;              // its effects that are auras, a bit each
    std::uint8_t counted = 0;            // those that do something of themselves: once all are beaten, it is worth nothing
    std::uint8_t flags = 0;
};

class Stacking
{
public:
    // `talents`: the spells of each talent, by rank. An error names the line of `text`.
    [[nodiscard]] static cm::expected<Stacking, std::string> make(
        gamedata::SpellData const& data, std::span<const std::array<std::uint32_t, 9>> talents, std::string_view text);

    // Null: no spell of the client has this id, or it has no aura.
    [[nodiscard]] Kinship const* find(std::uint32_t spell) const noexcept { return m_all.find(spell); }
    [[nodiscard]] std::span<const Kinship> all() const noexcept { return m_all.rows(); }
    [[nodiscard]] bool by_effect() const noexcept { return m_by_effect; }
    [[nodiscard]] std::size_t groups() const noexcept { return m_groups; } // their numbers go from 1 to this
    [[nodiscard]] std::size_t passed_over() const noexcept { return m_passed_over; }

private:
    gamedata::Table<Kinship> m_all;
    std::size_t m_groups = 0;
    std::size_t m_passed_over = 0;
    bool m_by_effect = false;
};

// The table that comes with the server, in the program.
[[nodiscard]] std::string_view exclusive_auras() noexcept;

struct Laid // an aura on someone
{
    static constexpr std::uint16_t no_slot = 0xFFFF; // not shown

    Kinship const* is = nullptr; // null: a spell that is not known; it stays, and counts for nothing
    std::uint64_t caster = 0;
    std::array<std::int32_t, 3> amounts{}; // by effect, of one of a pile, talents and all
    std::uint16_t slot = no_slot;          // of the one that comes: the slot it would have
};

// The answer, and what working it out takes: kept from one question to the next, it asks for no more memory. One for each thread.
class Weighing
{
public:
    enum class Coming : std::uint8_t
    {
        refused,       // something better is there; the others are as they were, nothing more is said of them
        enters,        // leaves(), acting() say what becomes of the others
        begins_again,  // in the place of the same one: instead_of()
        joins_a_pile,  // likewise: one more there, that keeps its caster
    };
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

    // `there`: in the order they came.
    Coming put(Stacking const& stacking, std::span<const Laid> there, Laid const& coming);
    // Nobody comes: which of their effects act, after one of them left.
    void look(Stacking const& stacking, std::span<const Laid> there);

    [[nodiscard]] std::size_t instead_of() const noexcept { return m_instead_of; }
    [[nodiscard]] bool leaves(std::size_t which) const noexcept { return m_each[which].leaves; }
    // Its effects that act, a bit each; the one it began again as, or joined, has those of the one that comes.
    [[nodiscard]] std::uint8_t acting(std::size_t which) const noexcept { return m_each[which].acting; }
    [[nodiscard]] std::uint8_t acting_of_the_coming() const noexcept { return m_coming.acting; }

private:
    struct Fate
    {
        bool leaves = false;
        std::uint8_t acting = 0;
    };
    struct Best // of a group
    {
        std::int64_t strength = -1;
        std::uint32_t which = 0;
        std::uint16_t slot = 0;
        bool of_area = false;
    };

    void enter(Laid const& aura, std::uint32_t which);
    // What is left of its effects that count: all of them, or none, before 3.3.5a.
    [[nodiscard]] std::uint8_t left_acting(Laid const& aura, std::uint32_t which, bool by_effect) const;
    void begin(Stacking const& stacking, std::size_t count);

    std::vector<Fate> m_each;
    std::vector<Best> m_best;             // by group
    std::vector<std::uint16_t> m_touched; // the groups of m_best to wipe
    std::size_t m_instead_of = none;
    Fate m_coming;
};

} // namespace cm::spells
