// SPDX-License-Identifier: MIT
#include "map/world/SpellModifiers.h"

#include "game/client/packets/Spells.h"
#include "game/spells/Charges.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Procs.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

using client::Opcode;

namespace
{

struct Changing // its spells; goes with it
{
    spells::Modifiers now;
};
struct ModifiersTold // to its client, that is there
{
    std::vector<spells::Modifiers::Total> all;
};

// The family of the spells of a class (SpellClassSet).
std::uint8_t family_of(std::uint8_t class_id)
{
    constexpr std::array<std::uint8_t, 12> families{0, 4, 10, 9, 8, 6, 15, 11, 3, 5, 0, 7};
    return class_id < families.size() ? families.at(class_id) : std::uint8_t{0};
}

void enter(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    r.emplace<Changing>(who, Changing{spells::Modifiers{m.shared().version, family_of(r.get<Character>(who).identity.class_id)}});
}

void tell_modifier(MapCopy const& m, entt::entity who, spells::Modifiers::Total const& total)
{
    if (auto const body = client::write_spell_modifier(total.bit, total.op, total.value))
        m.send(who, total.percent ? Opcode::SMSG_SET_PCT_SPELL_MODIFIER : Opcode::SMSG_SET_FLAT_SPELL_MODIFIER, *body);
}

void arrive(MapCopy& m, entt::entity who)
{
    m.registry().emplace<ModifiersTold>(who);
    tell_modifiers(m, who);
}

} // namespace

spells::Modifiers const* modifiers_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Changing>(who);
    return its == nullptr ? nullptr : &its->now;
}

void refresh_modifiers(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto const version = m.shared().version;
    spells::Modifiers now{version, family_of(r.get<Character>(who).identity.class_id)};
    for (auto const& aura : r.get<Auras>(who).all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !acts(m, who, aura, *spell))
            continue;
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto const kind = spell->effect_aura.at(i);
            if ((aura.effects >> i & 1U) == 0 || (kind != aura_kind::modifies && kind != aura_kind::modifies_a_part) || spell->effect_misc_value.at(i) < 0 ||
                spell->effect_misc_value.at(i) >= spells::modifier_ops(version))
                continue;
            now.add(static_cast<spells::Op>(spell->effect_misc_value.at(i)), kind == aura_kind::modifies_a_part, magic(m)->masks.of(*spell, i),
                aura.amounts.at(i) * aura.stacks, aura.charges != 0 && spells::spent_by_casts(*spell) ? aura.id : 0);
        }
    }
    r.emplace_or_replace<Changing>(who, Changing{std::move(now)});
    its_auras_changed(m, who); // made at the same times
}

void tell_modifiers(MapCopy& m, entt::entity who)
{
    auto& r = m.registry();
    auto* const told = r.try_get<ModifiersTold>(who);
    if (told == nullptr)
        return;
    auto const& changing = r.get<Changing>(who).now;
    std::vector<spells::Modifiers::Total> const all{changing.totals().begin(), changing.totals().end()};
    auto const same = [](spells::Modifiers::Total const& a, spells::Modifiers::Total const& b) {
        return a.bit == b.bit && a.op == b.op && a.percent == b.percent;
    };
    for (auto const& old : told->all)
        if (std::ranges::none_of(all, [&](auto const& one) { return same(one, old); }))
            tell_modifier(m, who, {old.bit, old.op, old.percent, 0});
    for (auto const& one : all)
        if (!std::ranges::contains(told->all, one))
            tell_modifier(m, who, one);
    told->all = all;
}

void spell_modifiers(Subjects& to)
{
    to.carries<Changing>();
    to.enters(&enter);
    to.arrived(&arrive);
}

} // namespace cm::map::world
