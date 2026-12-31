// SPDX-License-Identifier: MIT
#include "game/spells/Charges.h"

#include "game/spells/Attributes.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

namespace cm::spells
{

namespace
{

constexpr std::uint16_t flat_modifier = 107;
constexpr std::uint16_t percent_modifier = 108;

std::int64_t apart(std::uint32_t one, std::uint32_t other)
{
    return std::llabs(std::int64_t{one} - std::int64_t{other});
}

} // namespace

bool spent_by_casts(gamedata::Spell const& aura) noexcept
{
    return aura.proc_charges != 0 && aura.cumulative_aura <= 1 && (has_aura(aura, flat_modifier) || has_aura(aura, percent_modifier));
}

std::vector<std::uint32_t> used_up(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Powers const& powers, Departure const& departure)
{
    std::vector<std::uint32_t> out;
    if (caster.modifiers == nullptr || !caster.modifiers->counts_some())
        return out;
    auto const& all = *caster.modifiers;
    auto plain = caster; // neither talents nor haste
    plain.modifiers = nullptr;
    plain.cast_speed = 1;
    plain.ranged_speed = 1;
    // What an operation begins from. Of the others: something, always.
    auto const before = [&](Op op) -> std::int32_t {
        switch (op)
        {
        case Op::cast_time: return static_cast<std::int32_t>(cast_time(data, spell, plain));
        case Op::cost: {
            if (!departure.paid || (spell.attributes_ex & attribute_ex::all_power) != 0)
                return 0;
            auto const its = cost(data, spell, plain, powers);
            return its.runes != decltype(its.runes){} ? 10'000 : static_cast<std::int32_t>(its.amount);
        }
        case Op::recovery: {
            auto const its = recovery(data, spell, plain);
            return static_cast<std::int32_t>(std::max(its.spell_ms, its.category_ms));
        }
        case Op::global_recovery: return static_cast<std::int32_t>(spell.start_recovery_time);
        default: return 1;
        }
    };
    for (std::uint8_t number = 0; number < modifier_ops(all.version()); ++number)
    {
        auto const op = static_cast<Op>(number);
        auto counted = all.counted(spell, op, before(op));
        if (op == Op::cast_time && departure.cast_ms != 0)
            std::erase_if(counted, [&](std::uint32_t aura) {
                auto const others = all.without(aura);
                auto without = caster;
                without.modifiers = &others;
                return apart(departure.cast_ms, cast_time(data, spell, caster)) > apart(departure.cast_ms, cast_time(data, spell, without));
            });
        for (auto const aura : counted)
            if (!std::ranges::contains(out, aura))
                out.push_back(aura);
    }
    std::ranges::sort(out);
    return out;
}

void give_charges(gamedata::SpellData& data, ProcNotes const& notes)
{
    std::map<std::uint32_t, gamedata::Spell> changed;
    for (auto const& row : data.corrected.rows())
        changed.emplace(row.id, row);
    for (auto const& [of, note] : notes.all())
        if (auto const* const spell = note.charges ? data.find(of.first) : nullptr)
            changed.try_emplace(of.first, *spell).first->second.proc_charges = *note.charges;
    std::vector<gamedata::Spell> rows;
    for (auto& [id, spell] : changed)
        rows.push_back(std::move(spell));
    data.corrected = gamedata::Table<gamedata::Spell>{std::move(rows)};
}

} // namespace cm::spells
