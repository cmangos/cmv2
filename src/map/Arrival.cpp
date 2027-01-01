// SPDX-License-Identifier: MIT
#include "map/Arrival.h"

#include "game/client/Languages.h"
#include "game/client/packets/AccountData.h"
#include "game/client/packets/Auras.h"
#include "game/client/packets/People.h"
#include "game/client/packets/Spells.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "game/talents/Rules.h"

#include <algorithm>
#include <array>
#include <bit>
#include <utility>

namespace cm::map
{

namespace
{

using client::Field;
using client::Opcode;
using link::Expansion;

constexpr std::uint32_t object_unit_player = 0x01 | 0x08 | 0x10; // OBJECT_FIELD_TYPE
constexpr std::uint32_t controlled_by_a_player = 0x08;           // UNIT_FIELD_FLAGS
constexpr std::uint32_t power_comes_back = 0x800;                // UNIT_FIELD_FLAGS_2
constexpr std::uint32_t debuffs_of_a_player = 0x2800;            // UNIT_FIELD_BYTES_2 in 2.4.3: 40
constexpr std::uint32_t language_skill = 300;                    // all of it: else its lines are garbled
constexpr std::uint32_t no_faction = 0xFFFFFFFF;
constexpr std::uint32_t not_rested = 2; // without a state it knows, the bar of the experience of 1.12.1's client is an error
constexpr std::uint8_t death_knight = 6;

// A language a race is born with.
struct Speaks
{
    std::uint32_t races = 0; // a bit each: 1 << race
    std::uint16_t skill = 0;
    std::uint32_t spell = 0;
};
constexpr std::uint32_t of(std::initializer_list<unsigned> races)
{
    std::uint32_t out = 0;
    for (auto const race : races)
        out |= 1U << race;
    return out;
}
constexpr std::array spoken{
    Speaks{of({1, 3, 4, 7, 11}), 98, 668},   // Common
    Speaks{of({2, 5, 6, 8, 10}), 109, 669},  // Orcish
    Speaks{of({3}), 111, 672},               // Dwarven
    Speaks{of({4}), 113, 671},               // Darnassian
    Speaks{of({6}), 115, 670},               // Taurahe
    Speaks{of({5}), 673, 17737},             // Gutterspeak
    Speaks{of({7}), 313, 7340},              // Gnomish
    Speaks{of({8}), 315, 7341},              // Troll
    Speaks{of({10}), 137, 813},              // Thalassian
    Speaks{of({11}), 759, 29932},            // Draenei
};

template <class F>
void each_language(std::uint8_t race, F const& f)
{
    for (auto const& one : spoken)
        if (race < 32 && (one.races >> race & 1U) != 0)
            f(one);
}

enum class Power : std::uint8_t
{
    mana = 0,
    rage = 1,
    energy = 3,
    runic = 6,
};

Power power_of(std::uint8_t class_id) noexcept
{
    switch (class_id)
    {
    case 1: return Power::rage;   // warrior
    case 4: return Power::energy; // rogue
    case death_knight: return Power::runic;
    default: return Power::mana;
    }
}

std::uint32_t clamped(std::int64_t value)
{
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, 0x7FFFFFFF));
}

std::uint32_t last_level()
{
    return client::since(Expansion::wotlk) ? 80 : client::since(Expansion::tbc) ? 70 : 60;
}

} // namespace

// --- Fields ---

bool Fields::set(Field field, std::uint32_t value, std::uint16_t offset)
{
    auto const slot = client::slot(field);
    if (!slot || offset >= std::max<std::uint16_t>(slot->size, 1))
        return false;
    auto const at = static_cast<std::uint16_t>(slot->position + offset);
    auto& one = m_values.try_emplace(at, Value{0, client::shown(field)}).first->second;
    if (std::exchange(one.value, value) == value)
        return false;
    m_changed.insert(at);
    return true;
}

void Fields::take(std::span<const client::IndexedValue> values)
{
    for (auto const& one : values)
    {
        m_values.insert_or_assign(one.index, Value{one.value, true});
        m_changed.insert(one.index);
    }
}

void Fields::set_float(Field field, float value)
{
    set(field, std::bit_cast<std::uint32_t>(value));
}

void Fields::set_guid(Field field, std::uint64_t guid, std::uint16_t offset)
{
    set(field, static_cast<std::uint32_t>(guid), offset);
    set(field, static_cast<std::uint32_t>(guid >> 32U), static_cast<std::uint16_t>(offset + 1));
}

std::uint32_t Fields::get(Field field, std::uint16_t offset) const
{
    auto const slot = client::slot(field);
    if (!slot)
        return 0;
    auto const at = m_values.find(static_cast<std::uint16_t>(slot->position + offset));
    return at == m_values.end() ? 0 : at->second.value;
}

bool Fields::changed_for_others() const
{
    return std::ranges::any_of(m_changed, [this](auto const at) { return m_values.at(at).shown; });
}

std::vector<client::IndexedValue> Fields::all(bool mine) const
{
    std::vector<client::IndexedValue> out;
    for (auto const& [at, one] : m_values)
        if (one.value != 0 && (mine || one.shown))
            out.push_back({at, one.value});
    return out;
}

std::vector<client::IndexedValue> Fields::changes(bool mine) const
{
    std::vector<client::IndexedValue> out;
    for (auto const at : m_changed)
        if (auto const& one = m_values.at(at); mine || one.shown)
            out.push_back({at, one.value});
    return out;
}

// --- A player ---

namespace
{

void set_skill(Fields& fields, std::uint16_t place, link::msg::gen::CharacterSkillRow const& row)
{
    auto const at = static_cast<std::uint16_t>(3 * place);
    fields.set(Field::PLAYER_SKILL_INFO_1_1, static_cast<std::uint32_t>(row.skill_id), at);
    fields.set(Field::PLAYER_SKILL_INFO_1_1,
        std::min(clamped(row.skill_value), 0xFFFFU) | std::min(clamped(row.skill_max), 0xFFFFU) << 16U, static_cast<std::uint16_t>(at + 1));
}

} // namespace

std::vector<client::ActionButton> bar_of(link::msg::gen::CharacterRows const& rows)
{
    std::vector<client::ActionButton> out;
    auto const spec = rows.character_sheet ? rows.character_sheet->active_spec : std::int16_t{0};
    for (auto const& row : rows.character_action)
        if (row.spec == spec && row.button >= 0 && static_cast<std::size_t>(row.button) < client::action_bar_size())
            out.push_back({.button = static_cast<std::uint8_t>(row.button), .action = static_cast<std::uint32_t>(row.action_id),
                .type = static_cast<std::uint8_t>(row.action_type)});
    return out;
}

std::vector<std::uint32_t> spells_aside(link::msg::gen::CharacterRows const& rows)
{
    std::vector<std::uint32_t> out;
    for (auto const& row : rows.character_spell)
        if (row.disabled && row.spell_id > 0)
            out.push_back(static_cast<std::uint32_t>(row.spell_id));
    return out;
}

cm::expected<Bytes, std::string> talents_told(Character const& character)
{
    auto const& rows = character.rows;
    // Its client has room for two, and does not look: one more is written over the talents of its pet.
    auto const count = rows.character_sheet ? std::clamp<std::int16_t>(rows.character_sheet->spec_count, 1, talents::most_specs) : std::int16_t{1};
    auto const active = rows.character_sheet ? std::clamp<std::int16_t>(rows.character_sheet->active_spec, 0, static_cast<std::int16_t>(count - 1)) : std::int16_t{0};
    std::vector<client::TalentSpec> specs(static_cast<std::size_t>(count));
    std::uint32_t spent = 0;
    for (auto const& row : rows.character_talent)
    {
        constexpr std::size_t most = 255;
        if (row.spec < 0 || row.spec >= count || row.talent_id <= 0 || row.talent_rank < 0 || specs.at(static_cast<std::size_t>(row.spec)).talents.size() >= most)
            continue;
        specs.at(static_cast<std::size_t>(row.spec)).talents.push_back({static_cast<std::uint32_t>(row.talent_id), static_cast<std::uint8_t>(row.talent_rank)});
        if (row.spec == active)
            spent += static_cast<std::uint32_t>(row.talent_rank) + 1U;
    }
    for (auto const& row : rows.character_glyph)
        if (row.spec >= 0 && row.spec < count && row.glyph_slot >= 0 && static_cast<std::size_t>(row.glyph_slot) < talents::sockets)
            specs.at(static_cast<std::size_t>(row.spec)).glyphs.at(static_cast<std::size_t>(row.glyph_slot)) = static_cast<std::uint16_t>(row.glyph_id);
    auto const points = talents::points_at(static_cast<std::uint8_t>(std::clamp<std::int64_t>(character.progress.level, 1, 255)));
    return client::write_talents(points - std::min(points, spent), static_cast<std::uint8_t>(active), specs);
}

std::uint32_t languages_of(std::uint8_t race)
{
    std::uint32_t out = 0;
    each_language(race, [&](Speaks const& one) { out |= client::languages_of_skill(client::detail::process_expansion(), one.skill); });
    return out;
}

Fields make_fields(Character const& character, Race const& race, std::optional<gamedata::StartStat> const& stats, rules::Rules const& game)
{
    auto const& who = character.identity;
    auto const& progress = character.progress;
    Fields f;
    f.set_guid(Field::OBJECT_FIELD_GUID, who.guid);
    f.set(Field::OBJECT_FIELD_TYPE, object_unit_player);
    f.set_float(Field::OBJECT_FIELD_SCALE_X, 1.0F);

    auto const known = stats.value_or(gamedata::StartStat{.health = 100, .mana = 100});
    auto const power = power_of(who.class_id);
    f.set(Field::UNIT_FIELD_HEALTH, known.health);
    f.set(Field::UNIT_FIELD_MAXHEALTH, known.health);
    f.set(Field::UNIT_FIELD_BASE_HEALTH, known.health);
    switch (power)
    {
    case Power::mana:
        f.set(Field::UNIT_FIELD_POWER1, known.mana);
        f.set(Field::UNIT_FIELD_MAXPOWER1, known.mana);
        f.set(Field::UNIT_FIELD_BASE_MANA, known.mana);
        break;
    case Power::rage: f.set(Field::UNIT_FIELD_MAXPOWER2, 1000); break; // by tenths
    case Power::energy:
        f.set(Field::UNIT_FIELD_POWER4, 100);
        f.set(Field::UNIT_FIELD_MAXPOWER4, 100);
        break;
    case Power::runic: f.set(Field::UNIT_FIELD_MAXPOWER7, 1000); break; // by tenths too
    }
    f.set(Field::UNIT_FIELD_LEVEL, static_cast<std::uint32_t>(progress.level));
    f.set(Field::UNIT_FIELD_FACTIONTEMPLATE, race.faction);
    f.set(Field::UNIT_FIELD_BYTES_0, std::uint32_t{who.race} | std::uint32_t{who.class_id} << 8U | std::uint32_t{who.gender} << 16U |
                                         std::uint32_t{static_cast<std::uint8_t>(power)} << 24U);
    f.set(Field::UNIT_FIELD_FLAGS, controlled_by_a_player);
    if (client::since(Expansion::tbc) && client::before(Expansion::wotlk))
        f.set(Field::UNIT_FIELD_BYTES_2, debuffs_of_a_player);
    if (client::since(Expansion::wotlk))
    {
        f.set(Field::UNIT_FIELD_FLAGS_2, power_comes_back);
        f.set_float(Field::UNIT_FIELD_HOVERHEIGHT, 1.0F);
        for (std::uint16_t kind = 0; kind < 4; ++kind) // whatever its class, as the official servers
            f.set(Field::PLAYER_RUNE_REGEN_1, std::bit_cast<std::uint32_t>(static_cast<float>(1 / game.of(rules::Rule::power_rune_time))), kind);
    }
    auto const swing_ms = static_cast<std::uint32_t>(std::llround(game.of(rules::Rule::combat_fist_speed) * 1000)); // bare hands
    f.set(Field::UNIT_FIELD_BASEATTACKTIME, swing_ms);
    f.set(Field::UNIT_FIELD_BASEATTACKTIME, swing_ms, 1);
    f.set(Field::UNIT_FIELD_RANGEDATTACKTIME, swing_ms);
    f.set_float(Field::UNIT_FIELD_BOUNDINGRADIUS, 0.389F);
    f.set_float(Field::UNIT_FIELD_COMBATREACH, 1.5F);
    auto const display = race.display.at(who.gender == 0 ? 0 : 1);
    f.set(Field::UNIT_FIELD_DISPLAYID, display);
    f.set(Field::UNIT_FIELD_NATIVEDISPLAYID, display);
    f.set_float(Field::UNIT_MOD_CAST_SPEED, 1.0F);

    auto const& looks = who.appearance;
    f.set(Field::PLAYER_BYTES, std::uint32_t{looks.skin} | std::uint32_t{looks.face} << 8U | std::uint32_t{looks.hair_style} << 16U |
                                   std::uint32_t{looks.hair_colour} << 24U);
    f.set(Field::PLAYER_BYTES_2, looks.facial_hair | not_rested << 24U);
    f.set(Field::PLAYER_BYTES_3, who.gender);
    f.set(Field::PLAYER_XP, clamped(progress.xp));
    f.set(Field::PLAYER_NEXT_LEVEL_XP, known.next_level);
    f.set(Field::PLAYER_FIELD_COINAGE, clamped(progress.money));
    f.set(Field::PLAYER_FIELD_WATCHED_FACTION_INDEX, no_faction);
    f.set(Field::PLAYER_FIELD_MAX_LEVEL, last_level());
    // Without the client's data, its languages alone.
    each_shown_skill(character.rows, [&](std::uint16_t at, link::msg::gen::CharacterSkillRow const& row) { set_skill(f, at, row); });
    if (!character.rows.character_skill.empty())
        return f;
    std::uint16_t place = 0;
    each_language(who.race, [&](Speaks const& one) {
        f.set(Field::PLAYER_SKILL_INFO_1_1, one.skill, place);
        f.set(Field::PLAYER_SKILL_INFO_1_1, language_skill | language_skill << 16U, static_cast<std::uint16_t>(place + 1));
        place += 3;
    });
    return f;
}

// --- What its client is told ---

void tell_zone(std::uint32_t map, std::uint32_t zone, Tell const& tell)
{
    tell(Opcode::SMSG_INIT_WORLD_STATES, client::write_init_world_states(map, zone, zone));
}

namespace
{

// What cannot be written is a mistake in here: said once by the tests, not to the player.
void tell_if(Tell const& tell, Opcode opcode, cm::expected<Bytes, std::string> const& body)
{
    if (body)
        tell(opcode, *body);
}

void tell_talents(Character const& character, Tell const& tell)
{
    tell_if(tell, Opcode::SMSG_TALENT_UPDATE, talents_told(character));
}

void tell_home(Character const& character, Tell const& tell)
{
    if (auto const& sheet = character.rows.character_sheet; sheet && sheet->home_map_id && sheet->home_x && sheet->home_y && sheet->home_z)
        return tell(Opcode::SMSG_BINDPOINTUPDATE,
            client::write_bind_point(static_cast<float>(*sheet->home_x), static_cast<float>(*sheet->home_y), static_cast<float>(*sheet->home_z),
                static_cast<std::uint32_t>(*sheet->home_map_id), static_cast<std::uint32_t>(sheet->home_zone_id.value_or(0))));
    auto const& at = character.place; // where its race begins is not known here
    tell(Opcode::SMSG_BINDPOINTUPDATE, client::write_bind_point(static_cast<float>(at.pos_x), static_cast<float>(at.pos_y), static_cast<float>(at.pos_z),
                                           static_cast<std::uint32_t>(at.map_id), static_cast<std::uint32_t>(at.zone_id)));
}

void tell_difficulty(Tell const& tell)
{
    tell(Opcode::SMSG_INSTANCE_DIFFICULTY, client::write_instance_difficulty(0));
}

void tell_book(Character const& character, Tell const& tell)
{
    auto const& rows = character.rows;
    for (auto const& [kind, mask] : {std::pair{client::proficiency_weapons, character.weapons}, std::pair{client::proficiency_armours, character.armours}})
        if (mask != 0)
            tell(Opcode::SMSG_SET_PROFICIENCY, client::write_set_proficiency(kind, mask));
    bool const wotlk = client::since(Expansion::wotlk);
    std::vector<std::uint32_t> spells;
    for (auto const& row : rows.character_spell)
        if (row.active && !row.disabled && row.spell_id > 0 && (wotlk || row.spell_id <= 0xFFFF)) // one too many, and the whole book is lost
            spells.push_back(static_cast<std::uint32_t>(row.spell_id));
    if (rows.character_spell.empty()) // without the client's data, nobody has any
        each_language(character.identity.race, [&](Speaks const& one) { spells.push_back(one.spell); });
    std::vector<client::CooldownLeft> cooldowns;
    auto const ms = [](std::int64_t left) { return static_cast<std::uint32_t>(std::clamp<std::int64_t>(left, 0, 0x7FFFFFFF)); };
    for (auto const& row : rows.character_spell_cooldown)
        if ((row.remaining_ms != 0 || row.category_remaining_ms != 0) && row.spell_id > 0 && (wotlk || row.spell_id <= 0xFFFF))
            cooldowns.push_back({.spell = static_cast<std::uint32_t>(row.spell_id), .item = static_cast<std::uint16_t>(row.item_entry),
                .category = static_cast<std::uint16_t>(row.category_id), .ms = ms(row.remaining_ms), .category_ms = ms(row.category_remaining_ms),
                .held = row.remaining_ms < 0});
    tell_if(tell, Opcode::SMSG_INITIAL_SPELLS, client::write_spell_book(spells, cooldowns));
    if (client::since(Expansion::tbc))
        tell_if(tell, Opcode::SMSG_SEND_UNLEARN_SPELLS, client::write_unlearn_spells(spells_aside(rows)));
    tell_if(tell, Opcode::SMSG_ACTION_BUTTONS, client::write_action_buttons(bar_of(rows)));
}

// What it can do, and the world it is in: the end of all arrivals, in this order.
void tell_spells_and_world(Character const& character, std::uint32_t map, std::uint32_t zone, client::Weather const& weather, std::uint32_t film,
    std::optional<client::Discovery> const& found, std::chrono::system_clock::time_point now, Tell const& tell)
{
    tell_book(character, tell);
    tell(Opcode::SMSG_INITIALIZE_FACTIONS, client::write_initialize_factions(character.factions));
    bool const wotlk = client::since(Expansion::wotlk);
    auto const tell_film = [&] {
        if (film != 0)
            tell(Opcode::SMSG_TRIGGER_CINEMATIC, client::write_trigger_cinematic(film));
    };
    auto const tell_found = [&] {
        if (found)
            tell(Opcode::SMSG_EXPLORATION_EXPERIENCE, client::write_discovery(*found));
    };
    if (wotlk)
        tell_film();
    if (client::since(Expansion::tbc))
        tell_found();
    tell_zone(map, zone, tell);
    if (weather != client::Weather{})
        tell(Opcode::SMSG_WEATHER, client::write_weather(weather, true));
    if (!wotlk)
        tell_film();
    if (client::before(Expansion::tbc))
        tell_found();
    if (wotlk)
        tell_if(tell, Opcode::SMSG_ALL_ACHIEVEMENT_DATA, client::write_no_achievements());
    tell(Opcode::SMSG_LOGIN_SETTIMESPEED, client::write_login_set_time_speed(client::packed_time(now), 1.0F / 60.0F)); // as the time here
}

} // namespace

void tell_before(Character const& character, client::Weather const& weather, std::uint32_t film,
    std::optional<client::Discovery> const& found, std::chrono::system_clock::time_point now, Tell const& tell)
{
    auto const& at = character.place;
    client::WorldPosition const place{static_cast<std::uint32_t>(at.map_id), static_cast<float>(at.pos_x), static_cast<float>(at.pos_y),
        static_cast<float>(at.pos_z), static_cast<float>(at.orientation)};
    bool const tbc = client::since(Expansion::tbc);
    bool const wotlk = client::since(Expansion::wotlk);
    if (wotlk) // the account's settings, then its own, below
        tell_if(tell, Opcode::SMSG_ACCOUNT_DATA_TIMES,
            client::write_account_data_times(client::AccountDataTimes{
                .now = static_cast<std::uint32_t>(std::chrono::system_clock::to_time_t(now)), .slots = client::account_slots_mask}));
    if (tbc)
        tell(Opcode::MSG_SET_DUNGEON_DIFFICULTY, client::write_set_dungeon_difficulty(0, false));
    tell(Opcode::SMSG_LOGIN_VERIFY_WORLD, client::write_login_verify_world(place));
    tell_if(tell, Opcode::SMSG_ACCOUNT_DATA_TIMES, client::write_account_data_times());
    if (tbc)
    {
        tell(Opcode::SMSG_FEATURE_SYSTEM_STATUS, client::write_feature_system_status());
        tell(Opcode::SMSG_CONTACT_LIST, client::write_contact_list({.lists = client::contact_lists::all, .lines = {}}));
    }
    else
    {
        tell(Opcode::SMSG_FRIEND_LIST, client::write_friend_list({}));
        tell(Opcode::SMSG_IGNORE_LIST, client::write_ignore_list({}));
    }
    if (wotlk)
        tell_talents(character, tell);
    tell(Opcode::SMSG_SET_REST_START, client::write_set_rest_start());
    tell_home(character, tell);
    if (wotlk) // never in 2.4.3
        tell_difficulty(tell);
    tell_spells_and_world(character, place.map, static_cast<std::uint32_t>(at.zone_id), weather, film, found, now, tell);
}

// In the order of the official servers, each version's own. They tell the tutorials again before 3.3.5a: the client kept them.
void tell_before_again(Character const& character, client::WorldPosition const& at, std::uint32_t zone, client::Weather const& weather,
    std::optional<client::Discovery> const& found, std::chrono::system_clock::time_point now, Tell const& tell)
{
    if (client::before(Expansion::wotlk))
        tell(Opcode::SMSG_SET_REST_START, client::write_set_rest_start());
    tell_home(character, tell);
    if (client::since(Expansion::wotlk))
    {
        tell_talents(character, tell);
        tell_difficulty(tell);
    }
    tell_spells_and_world(character, at.map, zone, weather, 0, found, now, tell);
}

} // namespace cm::map
