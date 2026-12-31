// SPDX-License-Identifier: MIT
// What a spell says by a number, and the client keeps in small tables beside it: how long it takes and lasts, how far and
// how wide it goes, its category, the runes it takes, the forms, its other difficulties, the professions that teach it.
// SpellData has them all, read once; nothing in it changes afterwards: any number of threads read it without a lock.
//
// What it all comes to for someone who casts: game/spells.
#pragma once

#include "gamedata/ClientData.h"
#include "gamedata/Spells.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::gamedata
{

// Milliseconds. The slowest casts get quicker with the level: `per_level` is negative, `minimum` where it stops.
struct SpellCastTime
{
    std::uint32_t id = 0;
    std::int32_t base = 0; // far below 0: a shot without the time to aim
    std::int32_t per_level = 0;
    std::int32_t minimum = 0;

    static constexpr auto table()
    {
        return describe("dbc_spell_cast_times", column<&SpellCastTime::base>("Base"), column<&SpellCastTime::per_level>("PerLevel"),
                        column<&SpellCastTime::minimum>("Minimum"));
    }
};

// Milliseconds. -1: no end. When `most` is more than `base`, combo points or levels make the difference.
struct SpellDuration
{
    std::uint32_t id = 0;
    std::int32_t base = 0;
    std::int32_t per_level = 0;
    std::int32_t most = 0;

    static constexpr auto table()
    {
        return describe("dbc_spell_duration", column<&SpellDuration::base>("Duration"),
                        column<&SpellDuration::per_level>("DurationPerLevel"), column<&SpellDuration::most>("MaxDuration"));
    }
};

// Yards.
struct SpellRadius
{
    std::uint32_t id = 0;
    float base = 0;
    float per_level = 0;
    float most = 0;

    static constexpr auto table()
    {
        return describe("dbc_spell_radius", column<&SpellRadius::base>("Radius"), column<&SpellRadius::per_level>("RadiusPerLevel"),
                        column<&SpellRadius::most>("RadiusMax"));
    }
};

// Yards, of two columns. 3.3.5a: on an enemy, on a friend; before it: one for both.
struct SpellRange
{
    static constexpr std::uint32_t melee = 1;  // of flags: the arm's length, whatever the numbers say
    static constexpr std::uint32_t ranged = 2; // a weapon that cannot shoot who stands too near

    std::uint32_t id = 0;
    float least = 0;
    float least_friend = 0;
    float most = 0;
    float most_friend = 0;
    std::uint32_t flags = 0;

    static constexpr auto table()
    {
        return describe("dbc_spell_range", column<&SpellRange::least>("RangeMin_0"),
                        column<&SpellRange::least_friend>("RangeMin_1").nullable(), column<&SpellRange::most>("RangeMax_0"),
                        column<&SpellRange::most_friend>("RangeMax_1").nullable(), column<&SpellRange::flags>("Flags"));
    }
};

struct SpellCategory
{
    static constexpr std::uint32_t by_weapon_speed = 1; // of flags: its recovery is for each second of the weapon's delay
    static constexpr std::uint32_t every_spell = 2;     // its recovery holds every spell back
    static constexpr std::uint32_t after_combat = 4;    // 3.3.5a, the potions: its recovery begins when the fight is over

    std::uint32_t id = 0;
    std::uint32_t flags = 0;

    static constexpr auto table() { return describe("dbc_spell_category", column<&SpellCategory::flags>("Flags")); }
};

// 3.3.5a only: the spell to cast instead, by difficulty; 0 or below: none of its own.
struct SpellDifficulty
{
    std::uint32_t id = 0;
    std::array<std::int32_t, 4> spells{};

    static constexpr auto table() { return describe("dbc_spell_difficulty", column<&SpellDifficulty::spells>("DifficultySpellID")); }
};

// 3.3.5a only, the death knights'.
struct SpellRuneCost
{
    std::uint32_t id = 0;
    std::uint32_t blood = 0;
    std::uint32_t unholy = 0;
    std::uint32_t frost = 0;
    std::uint32_t runic_power = 0; // won, in tenths of a point

    static constexpr auto table()
    {
        return describe("dbc_spell_rune_cost", column<&SpellRuneCost::blood>("Blood"), column<&SpellRuneCost::unholy>("Unholy"),
                        column<&SpellRuneCost::frost>("Frost"), column<&SpellRuneCost::runic_power>("RunicPower"));
    }
};

// A stance, a shape of druid, stealth, a shadow form. Its id is the number of UNIT_FIELD_BYTES_2's last byte.
struct ShapeshiftForm
{
    static constexpr std::uint32_t is_stance = 1; // of flags: it still casts as itself

    std::uint32_t id = 0;
    std::uint32_t bonus_action_bar = 0;
    std::uint32_t flags = 0;
    std::int32_t creature_type = 0;         // -1: its race's
    std::uint32_t combat_round_time = 0;    // ms between two blows; 0: its weapon's
    std::array<std::uint32_t, 4> displays{};
    std::array<std::uint32_t, 8> spells{}; // it has them while it lasts

    static constexpr auto table()
    {
        return describe("dbc_spell_shapeshift_form", column<&ShapeshiftForm::bonus_action_bar>("BonusActionBar"),
                        column<&ShapeshiftForm::flags>("Flags"), column<&ShapeshiftForm::creature_type>("CreatureType"),
                        column<&ShapeshiftForm::combat_round_time>("CombatRoundTime").nullable(),
                        column<&ShapeshiftForm::displays>("CreatureDisplayID").nullable(),
                        column<&ShapeshiftForm::spells>("PresetSpellID").nullable());
    }
};

// A kind of tool, since 2.4.3: an item is one for a spell when they are of the same type and it has the spell's bits.
struct TotemCategory
{
    std::uint32_t id = 0;
    std::uint32_t type = 0;
    std::uint32_t mask = 0;

    static constexpr auto table()
    {
        return describe("dbc_totem_category", column<&TotemCategory::type>("TotemCategoryType"),
                        column<&TotemCategory::mask>("TotemCategoryMask"));
    }
};

// A spell a skill gives: a class's, a race's, a language, a profession and its recipes.
struct SkillLineAbility
{
    std::uint32_t id = 0;
    std::uint32_t skill = 0;
    std::uint32_t spell = 0;
    std::uint32_t races = 0;   // a bit each; 0: all
    std::uint32_t classes = 0; // likewise
    std::uint32_t skill_needed = 0;
    std::uint32_t next_rank = 0; // the spell that takes its place
    std::uint32_t acquired = 0;  // 1: with the skill's value; 2: with the skill
    std::uint32_t grey_at = 0;   // the skill where it teaches nothing more
    std::uint32_t yellow_at = 0; // and where it no longer always does

    static constexpr auto table()
    {
        return describe("dbc_skill_line_ability", column<&SkillLineAbility::skill>("SkillLine"),
                        column<&SkillLineAbility::spell>("Spell"), column<&SkillLineAbility::races>("RaceMask"),
                        column<&SkillLineAbility::classes>("ClassMask"), column<&SkillLineAbility::skill_needed>("MinSkillLineRank"),
                        column<&SkillLineAbility::next_rank>("SupercededBySpell"),
                        column<&SkillLineAbility::acquired>("AcquireMethod"),
                        column<&SkillLineAbility::grey_at>("TrivialSkillLineRankHigh"),
                        column<&SkillLineAbility::yellow_at>("TrivialSkillLineRankLow"));
    }
};

struct SpellData
{
    link::Expansion version = link::Expansion::classic;
    Table<Spell> client; // as the client has them, always
    // Those the server changes, whole, over the client's: a layer apart, so that both can be compared, and the layer changed
    // without the client's data. correct() gives none yet; whoever plays the spells may add some: game/spells/Charges.h.
    Table<Spell> corrected;
    Table<SpellCastTime> cast_times;
    Table<SpellDuration> durations;
    Table<SpellRadius> radii;
    Table<SpellRange> ranges;
    Table<SpellCategory> categories;
    Table<SpellDifficulty> difficulties; // empty before 3.3.5a
    Table<SpellRuneCost> rune_costs;     // empty before 3.3.5a
    Table<ShapeshiftForm> forms;
    Table<TotemCategory> totem_categories; // empty in 1.12.1
    Table<SkillLineAbility> abilities;
    std::vector<std::uint32_t> abilities_by_spell; // the rows of `abilities`, by spell then by id

    [[nodiscard]] static cm::expected<SpellData, std::string> read(ClientData& client);

    // The spell as the server plays it, or null.
    [[nodiscard]] Spell const* find(std::uint32_t id) const noexcept
    {
        if (auto const* const ours = corrected.find(id))
            return ours;
        return client.find(id);
    }

    // Every skill that gives this spell.
    [[nodiscard]] std::vector<SkillLineAbility const*> abilities_of(std::uint32_t spell) const;
    // The spell to cast in this difficulty (0 to 3) instead of this one, or itself.
    [[nodiscard]] std::uint32_t in_difficulty(Spell const& spell, std::size_t difficulty) const noexcept;
    [[nodiscard]] std::size_t memory() const noexcept; // in bytes

    // To be called once the tables that find the rows by spell are to be made again: after a test changed `abilities`.
    void index();
};

// The corrections of the server, put over the client's spells when they are read. None yet: it gives nothing back. What it
// will do: read them from the server's own data, take for each a copy of the client's spell, change what is wrong in it.
// A text it keeps must live as long as the client's table: it is the client's own, or a literal.
[[nodiscard]] cm::expected<std::vector<Spell>, std::string> correct(link::Expansion version, Table<Spell> const& client);

} // namespace cm::gamedata
