// SPDX-License-Identifier: MIT
#include "game/spells/Stacking.h"

#include "game/spells/Attributes.h"
#include "gamedata/TextTable.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace cm::spells
{

namespace text // made by the build
{
extern const std::string_view exclusive_auras;
}

std::string_view exclusive_auras() noexcept
{
    return text::exclusive_auras;
}

namespace
{

using gamedata::Spell;
using link::Expansion;

constexpr std::uint16_t dummy = 4; // an aura that is only a mark: a script reads it
constexpr std::uint16_t heals = 8;
constexpr std::uint16_t form = 36;
constexpr std::uint16_t mounted = 78;
constexpr std::uint32_t each_its_own = 0x80; // of attributes_ex_c

// Two casters' both stay. In time: damage, a part of it, taken from life, triggered. Held: confused, charmed, feared, provoked, stunned, rooted, pacified,
// disarmed, on a vehicle.
constexpr std::array<std::uint16_t, 16> two_casters_both{3, 53, 89, 226, 5, 6, 7, 11, 12, 25, 26, 60, 67, 236, 20, 96};
// Of an area, and two of them act at once: neither adds to the other anyway, or both do. Damage in time, a grounding totem, walking on water.
constexpr std::array<std::uint16_t, 3> areas_together{3, 96, 104};
constexpr std::uint16_t shorter_mechanic = 234; // likewise, in 3.3.5a

constexpr std::uint8_t all_effects = 0b111;
constexpr std::uint8_t on_unit = 6;
constexpr std::uint8_t on_ground = 27;

bool is_of_area(std::uint8_t effect) noexcept // on the ground; a group, a raid, one's pet, friends, enemies, an owner
{
    return effect == on_ground || effect == 35 || effect == 65 || effect == 119 || effect == 128 || effect == 129 || effect == 143;
}
bool several_may_give(std::uint8_t effect) noexcept // not: to a pet, to an owner, there is one
{
    return effect == 35 || effect == 65 || effect == 128 || effect == 129;
}

std::int64_t strength(std::int32_t amount) noexcept
{
    return amount < 0 ? -std::int64_t{amount} : std::int64_t{amount};
}

class Lines // what is joined to what
{
public:
    std::uint32_t of(std::uint32_t spell)
    {
        auto root = spell;
        for (auto at = m_to.find(root); at != m_to.end(); at = m_to.find(root))
            root = at->second;
        while (spell != root)
            spell = std::exchange(m_to[spell], root);
        return root;
    }
    void join(std::uint32_t a, std::uint32_t b)
    {
        a = of(a);
        b = of(b);
        if (a != b)
            m_to[std::max(a, b)] = std::min(a, b);
    }

private:
    std::unordered_map<std::uint32_t, std::uint32_t> m_to; // a lower one; none: it is the lowest
};

struct Family
{
    std::uint64_t bit = 0;
    bool on_target = false;
};

template <class Number>
std::optional<Number> number(std::string_view word)
{
    Number out{};
    auto const [end, error] = std::from_chars(word.data(), word.data() + word.size(), out);
    return error == std::errc{} && end == word.data() + word.size() ? std::optional{out} : std::nullopt;
}

// The text, for one game.
struct Written
{
    std::map<std::uint32_t, std::uint64_t> on_target;
    std::map<std::uint32_t, std::uint64_t> of_caster;
    std::map<std::pair<std::uint32_t, std::uint8_t>, std::uint16_t> groups; // of a spell's effect
    std::vector<std::uint32_t> own;
    std::uint16_t count = 0; // of the groups
    std::size_t passed_over = 0;
};

constexpr std::uint8_t no_effect = 3;
constexpr unsigned form_bit = 63;
constexpr unsigned mount_bit = 62;

class Reader
{
public:
    Reader(gamedata::SpellData const& data, Lines& lines, Written& out) : m_data{data}, m_lines{lines}, m_out{out} {}

    cm::expected<void, std::string> read(std::string_view text)
    {
        std::istringstream lines{std::string{text}};
        std::size_t count = 0;
        for (std::string line; std::getline(lines, line);)
        {
            ++count;
            line.resize(std::min(line.find('#'), line.size()));
            std::istringstream words{line};
            words.imbue(std::locale::classic());
            std::string games;
            if (!(words >> games))
                continue;
            if (auto const wrong = one(games, words); !wrong.empty())
                return cm::unexpected(std::format("line {}: {}", count, wrong));
        }
        return {};
    }

private:
    [[nodiscard]] bool known(std::uint32_t spell)
    {
        if (m_data.find(spell) != nullptr)
            return true;
        ++m_out.passed_over;
        return false;
    }

    // What is wrong with it; empty: nothing.
    std::string one(std::string const& games, std::istringstream& words)
    {
        auto const of = gamedata::text::set_of(games, true);
        if (!of)
            return std::format("no such game: \"{}\"", games);
        bool const ours = ((*of >> static_cast<unsigned>(m_data.version)) & 1U) != 0;
        std::string what;
        std::string name;
        std::string whose;
        words >> what;
        if ((what == "family" || what == "group") && !(words >> name))
            return "a name is missing";
        if (what == "family" && !(words >> whose && (whose == "caster" || whose == "target")))
            return "expected \"caster\" or \"target\"";
        if (what != "line" && what != "family" && what != "group" && what != "own")
            return std::format("expected line, family, group or own, not \"{}\"", what);
        Family family;
        std::uint16_t group = 0;
        if (what == "family")
        {
            auto const bit = std::uint64_t{1} << std::min<std::size_t>(m_families.size(), mount_bit);
            auto const [at, fresh] = m_families.try_emplace(name, Family{bit, whose == "target"});
            if (fresh && m_families.size() > mount_bit)
                return "too many families";
            if (at->second.on_target != (whose == "target"))
                return std::format("the family \"{}\" was said otherwise before", name);
            family = at->second;
        }
        if (what == "group" && ours)
            group = m_groups.try_emplace(name, static_cast<std::uint16_t>(m_groups.size() + 1)).first->second;
        m_out.count = static_cast<std::uint16_t>(m_groups.size());

        std::uint32_t first = 0;
        std::size_t read = 0;
        for (std::string word; words >> word; ++read)
        {
            auto const colon = what == "group" ? word.find(':') : std::string::npos;
            auto const spell = number<std::uint32_t>(std::string_view{word}.substr(0, colon));
            auto const effect = colon == std::string::npos ? no_effect : number<std::uint8_t>(std::string_view{word}.substr(colon + 1)).value_or(no_effect);
            if (!spell || (what == "group" && effect >= no_effect))
                return std::format("not {}: \"{}\"", what == "group" ? "a spell and its effect" : "a spell", word);
            if (!ours || !known(*spell))
                continue;
            if (what == "line")
            {
                first = first == 0 ? *spell : first;
                m_lines.join(first, *spell);
            }
            else if (what == "own")
                m_out.own.push_back(*spell);
            else if (what == "family")
                (family.on_target ? m_out.on_target : m_out.of_caster)[*spell] |= family.bit;
            else if (auto const [at, fresh] = m_out.groups.try_emplace({*spell, effect}, group); !fresh && at->second != group)
                return std::format("{} is in two groups", word);
        }
        return read == 0 ? "no spell" : "";
    }

    gamedata::SpellData const& m_data;
    Lines& m_lines;
    Written& m_out;
    std::map<std::string, Family> m_families;
    std::map<std::string, std::uint16_t> m_groups;
};

bool both_stay(Spell const& spell, Expansion version) // two casters' of it
{
    if ((spell.attributes_ex_c & each_its_own) != 0 || (spell.attributes_ex & (attribute_ex::channelled | attribute_ex::self_channelled)) != 0)
        return true;
    return std::ranges::any_of(spell.effect_aura, [&](std::uint16_t aura) {
        // Two casters' healing in time adds up since the 2.0.
        return std::ranges::contains(two_casters_both, aura) || (aura == heals && version >= Expansion::tbc);
    });
}

// The client chains only the ranks its book hides: those that cost no mana. The others have one name in one class, do the same first, and have a rank to
// their name; or are what an area gives, that no book has.
void join_by_name(gamedata::SpellData const& data, Lines& lines)
{
    std::map<std::tuple<std::string_view, std::uint8_t, std::uint16_t>, std::uint32_t> first;
    auto const join = [&](Spell const& spell) {
        auto const aura = std::ranges::find_if(spell.effect_aura, [](std::uint16_t kind) { return kind != 0; });
        if (spell.spell_class_set != 0 && !spell.name.empty() && aura != spell.effect_aura.end())
            lines.join(first.try_emplace({spell.name, spell.spell_class_set, *aura}, spell.id).first->second, spell.id);
    };
    for (auto const& ability : data.abilities.rows())
        if (auto const* const spell = data.find(ability.spell); spell != nullptr && !spell->rank.empty())
            join(*spell);
    for (auto const& client : data.client.rows())
        if (std::ranges::any_of(client.effect, several_may_give))
            join(*data.find(client.id));
}

} // namespace

cm::expected<Stacking, std::string> Stacking::make(
    gamedata::SpellData const& data, std::span<const std::array<std::uint32_t, 9>> talents, std::string_view text)
{
    Lines lines;
    for (auto const& ability : data.abilities.rows())
        if (ability.next_rank != 0 && data.find(ability.spell) != nullptr && data.find(ability.next_rank) != nullptr)
            lines.join(ability.spell, ability.next_rank);
    for (auto const& ranks : talents)
        for (std::size_t i = 1; i < ranks.size(); ++i)
            if (data.find(ranks.at(i - 1)) != nullptr && data.find(ranks.at(i)) != nullptr)
                lines.join(ranks.at(i - 1), ranks.at(i));
    join_by_name(data, lines);
    Written written;
    if (auto const read = Reader{data, lines, written}.read(text); !read)
        return cm::unexpected(read.error());

    Stacking out;
    out.m_by_effect = data.version >= Expansion::wotlk;
    out.m_passed_over = written.passed_over;
    std::map<std::tuple<std::uint32_t, std::uint32_t>, std::uint16_t> of_areas; // of a line, a kind
    std::size_t groups = written.count;
    std::vector<Kinship> all;
    for (auto const& client : data.client.rows())
    {
        auto const& spell = *data.find(client.id);
        Kinship is{.id = spell.id, .line = lines.of(spell.id)};
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto const effect = spell.effect.at(i);
            auto const aura = spell.effect_aura.at(i);
            if (aura == 0 || (effect != on_unit && !is_of_area(effect)))
                continue;
            is.auras |= static_cast<std::uint8_t>(1U << i);
            if (is_of_area(effect))
                is.flags |= effect == on_ground ? static_cast<std::uint8_t>(Kinship::of_area | Kinship::on_ground) : Kinship::of_area;
            is.one_on_target |= aura == form ? std::uint64_t{1} << form_bit : aura == mounted ? std::uint64_t{1} << mount_bit : 0;
            if (aura == dummy)
                continue;
            is.counted |= static_cast<std::uint8_t>(1U << i);
            is.kinds.at(i) = aura | static_cast<std::uint32_t>(spell.effect_misc_value.at(i)) << 9U;
        }
        if (is.auras == 0)
            continue;
        if ((spell.attributes & attribute::passive) != 0)
            is.flags |= Kinship::passive;
        if (both_stay(spell, data.version) || (is.flags & Kinship::of_area) != 0 || std::ranges::contains(written.own, spell.id))
            is.flags |= Kinship::own;
        if (spell.cumulative_aura > 1)
            is.flags |= Kinship::piles_up;
        if (auto const at = written.on_target.find(spell.id); at != written.on_target.end())
            is.one_on_target |= at->second;
        if (auto const at = written.of_caster.find(spell.id); at != written.of_caster.end())
            is.one_of_caster = at->second;
        if ((is.flags & (Kinship::passive | Kinship::of_area)) == Kinship::passive)
        {
            all.push_back(is); // it has no rival
            continue;
        }
        for (std::size_t i = 0; i < 3; ++i)
            if (auto const at = written.groups.find({spell.id, static_cast<std::uint8_t>(i)}); at != written.groups.end() && ((is.counted >> i) & 1U) != 0)
                is.groups.at(i) = at->second;
        // An aura that acts whole is weighed once: by its group, or by its first effect.
        bool const whole = !out.m_by_effect;
        for (std::size_t i = 0; i < 3 && !(whole && is.groups != std::array<std::uint16_t, 3>{}); ++i)
        {
            auto const aura = spell.effect_aura.at(i);
            if (((is.counted >> i) & 1U) == 0 || is.groups.at(i) != 0 || !several_may_give(spell.effect.at(i)) || std::ranges::contains(areas_together, aura) ||
                (aura == shorter_mechanic && out.m_by_effect))
                continue;
            auto const [at, fresh] = of_areas.try_emplace({is.line, is.kinds.at(i)}, static_cast<std::uint16_t>(groups + 1));
            groups += fresh ? 1U : 0U;
            is.groups.at(i) = at->second;
        }
        if (groups >= std::numeric_limits<std::uint16_t>::max())
            return cm::unexpected(std::string{"too many groups of effects"});
        if (whole && std::ranges::count(is.groups, 0) < 2)
            return cm::unexpected(std::format("the spell {} is in two groups, and acts whole in this game", spell.id));
        all.push_back(is);
    }
    out.m_groups = groups;
    out.m_all = gamedata::Table<Kinship>{std::move(all)};
    return out;
}

namespace
{

enum class Meeting : std::uint8_t
{
    both_stay,
    it_leaves, // the one that is there
    refused,
    begins_again,
    joins_a_pile,
};

bool weaker(Laid const& coming, Laid const& there) noexcept
{
    for (std::size_t i = 0; i < 3; ++i)
        for (std::size_t j = 0; j < 3; ++j)
            if (coming.is->kinds[i] != 0 && coming.is->kinds[i] == there.is->kinds[j])
            {
                if (strength(there.amounts[j]) > strength(coming.amounts[i]))
                    return true;
                break;
            }
    return false;
}

Meeting meet(Laid const& coming, Laid const& there) noexcept
{
    auto const& a = *coming.is;
    auto const& b = *there.is;
    if (((a.flags | b.flags) & Kinship::passive) != 0)
        return Meeting::both_stay;
    bool const same_caster = coming.caster == there.caster;
    bool const same_spell = a.id == b.id;
    if (same_spell && same_caster)
        return (a.flags & Kinship::piles_up) != 0 ? Meeting::joins_a_pile : Meeting::begins_again;
    bool const one_in_all = (a.one_on_target & b.one_on_target) != 0;
    if (a.line == b.line)
    {
        if (((a.flags & b.flags) & Kinship::on_ground) != 0 && !same_spell)
            return Meeting::both_stay; // two pools

        if (!same_caster && !one_in_all)
        {
            if (((a.flags | b.flags) & Kinship::own) != 0)
                return Meeting::both_stay;
            if (same_spell && (a.flags & Kinship::piles_up) != 0)
                return Meeting::joins_a_pile;
        }
        return weaker(coming, there) ? Meeting::refused : Meeting::it_leaves;
    }
    return one_in_all || (same_caster && (a.one_of_caster & b.one_of_caster) != 0) ? Meeting::it_leaves : Meeting::both_stay;
}

} // namespace

void Weighing::begin(Stacking const& stacking, std::size_t count)
{
    for (auto const group : m_touched)
        m_best[group] = {};
    m_touched.clear();
    if (m_best.size() <= stacking.groups())
        m_best.resize(stacking.groups() + 1);
    m_each.assign(count, Fate{.leaves = false, .acting = all_effects}); // so stays one that is not known
    m_instead_of = none;
    m_coming = {.leaves = false, .acting = all_effects};
}

void Weighing::enter(Laid const& aura, std::uint32_t which)
{
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const group = aura.is->groups[i];
        if (group == 0)
            continue;
        auto& best = m_best[group];
        auto const its = strength(aura.amounts[i]);
        bool const of_area = (aura.is->flags & Kinship::of_area) != 0;
        if (best.strength < 0)
            m_touched.push_back(group);
        // They are looked at in the order they came: of two that are equal, this one is the last.
        if (its > best.strength || (its == best.strength && (of_area || best.of_area ? aura.slot < best.slot : true)))
            best = {.strength = its, .which = which, .slot = aura.slot, .of_area = of_area};
    }
}

std::uint8_t Weighing::left_acting(Laid const& aura, std::uint32_t which, bool by_effect) const
{
    std::uint8_t beaten = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (auto const group = aura.is->groups[i]; group != 0 && m_best[group].which != which)
            beaten |= static_cast<std::uint8_t>(1U << i);
    if (beaten == 0)
        return aura.is->auras;
    return by_effect && (aura.is->counted & ~beaten) != 0 ? static_cast<std::uint8_t>(aura.is->auras & ~beaten) : std::uint8_t{0};
}

Weighing::Coming Weighing::put(Stacking const& stacking, std::span<const Laid> there, Laid const& coming)
{
    begin(stacking, there.size());
    if (coming.is == nullptr)
    {
        look(stacking, there);
        return Coming::enters;
    }
    auto out = Coming::enters;
    auto its = coming;
    for (std::uint32_t i = 0; i < there.size(); ++i)
    {
        if (there[i].is == nullptr)
            continue;
        switch (meet(coming, there[i]))
        {
        case Meeting::refused: return Coming::refused;
        case Meeting::it_leaves: m_each[i] = {.leaves = true, .acting = 0}; break;
        case Meeting::begins_again:
        case Meeting::joins_a_pile:
            out = coming.caster == there[i].caster && (coming.is->flags & Kinship::piles_up) == 0 ? Coming::begins_again : Coming::joins_a_pile;
            m_instead_of = i;
            its.slot = there[i].slot;
            break;
        case Meeting::both_stay: enter(there[i], i); break;
        }
    }
    auto const last = static_cast<std::uint32_t>(there.size());
    enter(its, last);
    bool const by_effect = stacking.by_effect();
    m_coming.acting = left_acting(its, last, by_effect);
    if (m_coming.acting == 0 && (its.is->flags & Kinship::of_area) == 0)
        return Coming::refused;
    for (std::uint32_t i = 0; i < there.size(); ++i)
    {
        auto& fate = m_each[i];
        if (there[i].is == nullptr || fate.leaves)
            continue;
        fate.acting = i == m_instead_of ? m_coming.acting : left_acting(there[i], i, by_effect);
        fate.leaves = fate.acting == 0 && (there[i].is->flags & Kinship::of_area) == 0;
    }
    return out;
}

void Weighing::look(Stacking const& stacking, std::span<const Laid> there)
{
    begin(stacking, there.size());
    for (std::uint32_t i = 0; i < there.size(); ++i)
        if (there[i].is != nullptr)
            enter(there[i], i);
    for (std::uint32_t i = 0; i < there.size(); ++i)
        if (there[i].is != nullptr)
            m_each[i].acting = left_acting(there[i], i, stacking.by_effect());
}

} // namespace cm::spells
