// SPDX-License-Identifier: MIT
#include "game/talents/Tree.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace cm::talents
{

std::uint8_t Talent::ranks() const noexcept
{
    std::uint8_t out = 0;
    while (out < spells.size() && spells[out] != 0)
        ++out;
    return out;
}

cm::expected<Data, std::string> Data::read(gamedata::ClientData& client)
{
    Data out;
    out.version = client.version();
    std::string error;
    auto const take = [&]<class Row>(gamedata::Table<Row>& into) {
        if (!error.empty())
            return;
        if (auto table = client.read<Row>())
            into = std::move(*table);
        else
            error = std::move(table.error());
    };
    take(out.talents);
    take(out.trees);
    take(out.glyphs);
    take(out.glyph_sockets);
    if (!error.empty())
        return cm::unexpected(std::move(error));
    out.index();
    return out;
}

void Data::index()
{
    m_by_spell.clear();
    for (auto const& talent : talents.rows())
        for (std::uint8_t rank = 0; rank < talent.ranks(); ++rank)
            m_by_spell.push_back({talent.spells[rank], {talent.id, rank}});
    std::ranges::stable_sort(m_by_spell, {}, &Place::spell);
}

bool Data::is_for(Talent const& talent, std::uint8_t class_id) const noexcept
{
    auto const* const tree = trees.find(talent.tree);
    return tree != nullptr && class_id >= 1 && class_id <= 32 && (tree->classes >> (class_id - 1U) & 1U) != 0;
}

std::optional<Rank> Data::rank_of(std::uint32_t spell, std::uint8_t class_id) const noexcept
{
    for (auto const& place : std::ranges::equal_range(m_by_spell, spell, {}, &Place::spell)) // several pets' may be one spell
        if (auto const* const talent = talents.find(place.rank.talent); talent != nullptr && is_for(*talent, class_id))
            return place.rank;
    return std::nullopt;
}

std::uint32_t Data::spell_of(Rank const& rank) const noexcept
{
    auto const* const talent = talents.find(rank.talent);
    return talent == nullptr || rank.rank >= talent->ranks() ? 0 : talent->spells[rank.rank];
}

std::vector<std::uint8_t> Data::told_to_who_inspects(std::uint8_t class_id, std::span<const Rank> learned) const
{
    std::vector<Talent const*> all;
    for (auto const& talent : talents.rows())
        if (is_for(talent, class_id))
            all.push_back(&talent);
    std::ranges::sort(all, {}, [&](Talent const* one) { return std::tuple{trees.find(one->tree)->order, one->tree, one->tier, one->column, one->id}; });
    constexpr std::size_t in_a_byte = 7;
    std::vector<std::uint8_t> out;
    std::size_t bit = 0;
    for (auto const* const talent : all)
    {
        auto const ranks = talent->ranks();
        out.resize((bit + ranks + in_a_byte - 1) / in_a_byte);
        for (auto const& one : learned)
            if (one.talent == talent->id && one.rank < ranks)
                out[(bit + one.rank) / in_a_byte] |= static_cast<std::uint8_t>(1U << ((bit + one.rank) % in_a_byte));
        bit += ranks;
    }
    return out;
}

Socket const* Data::socket(std::size_t place) const noexcept
{
    auto const at = std::ranges::find(glyph_sockets.rows(), place + 1, &Socket::place);
    return at == glyph_sockets.rows().end() ? nullptr : &*at;
}

} // namespace cm::talents
