// SPDX-License-Identifier: MIT
// The factions a player has a reputation with: where each is in its client's list, and how a character begins with it, by its race and its
// class. The client computes that too, and is told the difference only: both must agree.
#pragma once

#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

namespace reputation_flag // as the clients read them
{
inline constexpr std::uint8_t listed = 0x01;
inline constexpr std::uint8_t at_war = 0x02;
inline constexpr std::uint8_t hidden = 0x04;       // nothing is said of it
inline constexpr std::uint8_t heads_others = 0x08; // it is a heading of the list; nothing else
inline constexpr std::uint8_t peace_forced = 0x10; // its player may not declare the war
inline constexpr std::uint8_t inactive = 0x20;
inline constexpr std::uint8_t rival = 0x40;
} // namespace reputation_flag

struct Faction
{
    std::uint32_t id = 0;
    std::int32_t index = -1; // in the list of its client; -1: nobody has a reputation with it
    // Four beginnings, each for some races and some classes: a bit each, 1 << (number - 1).
    std::array<std::uint32_t, 4> races{};
    std::array<std::uint32_t, 4> classes{};
    std::array<std::int32_t, 4> bases{};
    std::array<std::uint32_t, 4> flags{};
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_faction", column<&Faction::index>("ReputationIndex"), column<&Faction::races>("ReputationRaceMask"),
                        column<&Faction::classes>("ReputationClassMask"), column<&Faction::bases>("ReputationBase"),
                        column<&Faction::flags>("ReputationFlags"), column<&Faction::name>("Name_lang"));
    }

    struct Start
    {
        std::int32_t base = 0;
        std::uint8_t flags = 0;
    };
    // As its client finds it. A beginning for no race and no class is nobody's: 0, and no flag.
    [[nodiscard]] Start start(std::uint8_t race, std::uint8_t class_id) const noexcept;
};

class Factions
{
public:
    Factions() = default; // none is known
    // `most`: the length of the client's list. It writes past its memory beyond: what does not fit there is no reputation.
    Factions(Table<Faction> all, std::size_t most);
    [[nodiscard]] static cm::expected<Factions, std::string> read(ClientData& client);

    [[nodiscard]] bool empty() const noexcept { return m_by_index.empty(); }
    // Null: none, or nobody has a reputation with it.
    [[nodiscard]] Faction const* find(std::uint32_t id) const noexcept;
    [[nodiscard]] Faction const* at(std::uint32_t index) const noexcept;
    [[nodiscard]] std::size_t most() const noexcept { return m_most; }
    // Those with a reputation alone.
    [[nodiscard]] std::vector<Faction const*> named(std::string_view text) const;

private:
    Table<Faction> m_all;
    std::vector<std::uint32_t> m_by_index; // ids; 0: none
    std::size_t m_most = 0;
};

} // namespace cm::gamedata
