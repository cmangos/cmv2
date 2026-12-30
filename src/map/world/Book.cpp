// SPDX-License-Identifier: MIT
#include "map/world/Book.h"

#include "game/client/packets/Auras.h"
#include "game/client/packets/Spells.h"
#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <format>

namespace cm::map::world
{

namespace gen = link::msg::gen;
using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint8_t proficiency = 60; // an effect: it may use these weapons, these armours
constexpr std::uint32_t professions = 2; // the most it may have

gen::CharacterRows& rows_of(MapCopy& m, entt::entity who)
{
    return m.registry().get<Character>(who).rows;
}
gen::CharacterRows const& rows_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Character>(who).rows;
}

auto find_spell(gen::CharacterRows& rows, std::uint32_t spell)
{
    return std::ranges::find(rows.character_spell, static_cast<std::int32_t>(spell), &gen::CharacterSpellRow::spell_id);
}

template <class F>
void each_known(gen::CharacterRows const& rows, F const& f)
{
    for (auto const& row : rows.character_spell)
        if (row.active && !row.disabled)
            f(static_cast<std::uint32_t>(row.spell_id));
}

std::uint8_t level_of(Character const& who)
{
    return static_cast<std::uint8_t>(std::clamp<std::int64_t>(who.progress.level, 1, 255));
}

gen::CharacterSkillRow row_of(gamedata::StartSkill const& skill)
{
    return {.skill_id = static_cast<std::int32_t>(skill.skill), .skill_value = static_cast<std::int32_t>(skill.value),
        .skill_max = static_cast<std::int32_t>(skill.most)};
}

void show_skills(MapCopy& m, entt::entity who)
{
    auto const& rows = rows_of(m, who);
    each_shown_skill(rows, [&](std::uint16_t place, gen::CharacterSkillRow const& row) {
        auto const at = static_cast<std::uint16_t>(3 * place);
        auto const half = [](std::int32_t value) { return static_cast<std::uint32_t>(std::clamp(value, 0, 0xFFFF)); };
        m.set(who, Field::PLAYER_SKILL_INFO_1_1, static_cast<std::uint32_t>(row.skill_id), m.by(who), at);
        m.set(who, Field::PLAYER_SKILL_INFO_1_1, half(row.skill_value) | half(row.skill_max) << 16U, m.by(who), static_cast<std::uint16_t>(at + 1));
    });
    auto const* const known = magic(m);
    if (known == nullptr)
        return;
    auto const has = static_cast<std::uint32_t>(std::ranges::count_if(
        rows.character_skill, [&](auto const& row) { return known->skills.is_profession(static_cast<std::uint32_t>(row.skill_id)); }));
    m.set(who, Field::PLAYER_CHARACTER_POINTS2, professions - std::min(has, professions), m.by(who));
}

// The weapons and the armours it may use, from its spells. True: they changed.
bool count_proficiencies(MapCopy const& m, Character& who)
{
    std::uint32_t weapons = 0;
    std::uint32_t armours = 0;
    each_known(who.rows, [&](std::uint32_t id) {
        auto const* const spell = spell_of(m, id);
        if (spell == nullptr || !spells::has_effect(*spell, proficiency))
            return;
        if (spell->equipped_item_class == client::proficiency_weapons)
            weapons |= static_cast<std::uint32_t>(spell->equipped_item_subclass);
        else if (spell->equipped_item_class == client::proficiency_armours)
            armours |= static_cast<std::uint32_t>(spell->equipped_item_subclass);
    });
    bool const other = weapons != who.weapons || armours != who.armours;
    who.weapons = weapons;
    who.armours = armours;
    return other;
}

void give_start(Magic const& known, Character& who)
{
    auto const& identity = who.identity;
    auto const skills = gamedata::start_skills(known.skills, known.spells, identity.race, identity.class_id, level_of(who));
    for (auto const& skill : skills)
        if (!std::ranges::contains(who.rows.character_skill, static_cast<std::int32_t>(skill.skill), &gen::CharacterSkillRow::skill_id))
            who.rows.character_skill.push_back(row_of(skill));
    for (auto const spell : gamedata::start_spells(known.spells, skills, identity.race, identity.class_id))
        if (find_spell(who.rows, spell) == who.rows.character_spell.end())
            who.rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(spell), .active = true, .disabled = false});
    who.rows.character_sheet->spells_given = true;
}

// Where its race begins, until it chooses another.
void give_home(MapCopy const& m, Character& who)
{
    auto& sheet = *who.rows.character_sheet;
    auto const& shared = m.shared();
    auto const home = shared.tables->start_places().of(shared.version, who.identity.race, who.identity.class_id);
    if (sheet.home_map_id || !home)
        return;
    sheet.home_map_id = static_cast<std::int32_t>(home->map);
    sheet.home_zone_id = static_cast<std::int32_t>(home->zone);
    sheet.home_x = home->x;
    sheet.home_y = home->y;
    sheet.home_z = home->z;
}

void enter(MapCopy& m, entt::entity who)
{
    auto& character = m.registry().get<Character>(who);
    auto const* const known = magic(m);
    if (character.rows.character_sheet)
    {
        give_home(m, character);
        if (known != nullptr && !character.rows.character_sheet->spells_given)
            give_start(*known, character);
    }
    if (known == nullptr)
        return;
    if (!character.rows.character_skill.empty())
        show_skills(m, who);
    count_proficiencies(m, character);
}

void tell_proficiencies(MapCopy& m, entt::entity who)
{
    auto& character = m.registry().get<Character>(who);
    if (!count_proficiencies(m, character))
        return;
    m.send(who, Opcode::SMSG_SET_PROFICIENCY, client::write_set_proficiency(client::proficiency_weapons, character.weapons));
    m.send(who, Opcode::SMSG_SET_PROFICIENCY, client::write_set_proficiency(client::proficiency_armours, character.armours));
}

void tell(MapCopy const& m, entt::entity who, Opcode opcode, cm::expected<Bytes, std::string> const& body)
{
    if (body)
        m.send(who, opcode, *body);
}

// The spell whose place this one takes, among those it knows: none, 0.
std::uint32_t rank_before(MapCopy const& m, entt::entity who, std::uint32_t spell)
{
    std::uint32_t out = 0;
    each_known(rows_of(m, who), [&](std::uint32_t id) {
        for (auto const* const row : magic(m)->spells.abilities_of(id))
            if (row->next_rank == spell)
                out = id;
    });
    return out;
}

// .learn 133
void on_learn(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const id = words.number<std::uint32_t>();
    if (!id || !words.rest().empty())
        return system_line(m, who, ".learn the number of a spell");
    if (magic(m) == nullptr)
        return system_line(m, who, "The spells are in the client's data, which are not here: cm extract.");
    switch (learn(m, who, *id))
    {
    case Learnt::yes: return system_line(m, who, std::format("You know {} ({}).", spell_of(m, *id)->name, *id));
    case Learnt::no_such_spell: return system_line(m, who, "There is no such spell.");
    case Learnt::known_already: return system_line(m, who, "You know it already.");
    }
}

// .unlearn 133
void on_unlearn(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const id = words.number<std::uint32_t>();
    if (!id || !words.rest().empty())
        return system_line(m, who, ".unlearn the number of a spell");
    system_line(m, who, unlearn(m, who, *id) ? "You know it no more." : "You did not know it.");
}

} // namespace

Magic const* magic(MapCopy const& m)
{
    return m.shared().tables->magic(m.shared().version);
}

gamedata::Spell const* spell_of(MapCopy const& m, std::uint32_t spell)
{
    auto const* const known = magic(m);
    return known == nullptr ? nullptr : known->spells.find(spell);
}

bool knows(MapCopy const& m, entt::entity who, std::uint32_t spell)
{
    return std::ranges::any_of(rows_of(m, who).character_spell,
        [&](auto const& row) { return row.active && !row.disabled && row.spell_id == static_cast<std::int32_t>(spell); });
}

std::optional<std::uint32_t> skill_value(MapCopy const& m, entt::entity who, std::uint32_t skill)
{
    auto const& skills = rows_of(m, who).character_skill;
    auto const at = std::ranges::find(skills, static_cast<std::int32_t>(skill), &gen::CharacterSkillRow::skill_id);
    return at == skills.end() ? std::nullopt : std::optional{static_cast<std::uint32_t>(std::max(at->skill_value, 0))};
}

Learnt learn(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const what = spell_of(m, spell);
    // The clients before 3.3.5a are told of a spell by 16 bits.
    constexpr std::size_t most = gen::character_spell_domain.max_rows; // that are kept
    if (what == nullptr || !client::write_learned_spell(spell) || rows_of(m, who).character_spell.size() >= most)
        return Learnt::no_such_spell;
    auto& character = m.registry().get<Character>(who);
    auto& rows = character.rows;
    if (find_spell(rows, spell) != rows.character_spell.end())
        return Learnt::known_already;
    auto const before = rank_before(m, who, spell);
    if (before != 0)
    {
        find_spell(rows, before)->active = false;
        forget_passive(m, who, before);
    }
    rows.character_spell.push_back({.spell_id = static_cast<std::int32_t>(spell), .active = true, .disabled = false});
    auto const& known = *magic(m);
    if (auto const skill = gamedata::skill_with(known.skills, known.spells, spell, character.identity.race, character.identity.class_id, level_of(character));
        skill && !skill_value(m, who, skill->skill))
    {
        rows.character_skill.push_back(row_of(*skill));
        show_skills(m, who);
    }
    tell_proficiencies(m, who);
    if (before != 0)
        tell(m, who, Opcode::SMSG_SUPERCEDED_SPELL, client::write_superceded_spell(before, spell));
    else
        tell(m, who, Opcode::SMSG_LEARNED_SPELL, client::write_learned_spell(spell));
    if (spells::is_passive(*what))
        put_passive(m, who, *what);
    settle(m, who);
    return Learnt::yes;
}

bool unlearn(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto& rows = rows_of(m, who);
    auto const at = find_spell(rows, spell);
    if (at == rows.character_spell.end())
        return false;
    bool const active = at->active;
    rows.character_spell.erase(at);
    forget_passive(m, who, spell);
    if (active)
        tell(m, who, Opcode::SMSG_REMOVED_SPELL, client::write_removed_spell(spell));
    // The rank it had taken the place of comes back.
    if (auto const* const known = magic(m); active && known != nullptr)
        for (auto& row : rows.character_spell)
            for (auto const* const line : known->spells.abilities_of(static_cast<std::uint32_t>(row.spell_id)))
                if (!row.active && line->next_rank == spell)
                {
                    row.active = true;
                    tell(m, who, Opcode::SMSG_LEARNED_SPELL, client::write_learned_spell(line->spell));
                    if (auto const* const older = spell_of(m, line->spell); older != nullptr && spells::is_passive(*older))
                        put_passive(m, who, *older);
                }
    tell_proficiencies(m, who);
    settle(m, who);
    return true;
}

void skills_at_level(MapCopy& m, entt::entity who)
{
    auto const* const known = magic(m);
    auto& character = m.registry().get<Character>(who);
    if (known == nullptr)
        return;
    for (auto& row : character.rows.character_skill)
        if (auto const now = gamedata::at_level(known->skills,
                {.skill = static_cast<std::uint32_t>(row.skill_id), .value = static_cast<std::uint32_t>(std::max(row.skill_value, 0)),
                    .most = static_cast<std::uint32_t>(std::max(row.skill_max, 0))},
                character.identity.race, character.identity.class_id, level_of(character)))
            row = row_of(*now);
    show_skills(m, who);
}

void book(Subjects& to)
{
    to.enters(&enter);
    to.command({"learn", &on_learn});
    to.command({"unlearn", &on_unlearn});
}

} // namespace cm::map::world
